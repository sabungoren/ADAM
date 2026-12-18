#include "line_follow.h"

#include "esp_log.h"
#include "motor.h"
#include "sensors.h"
#include <stddef.h>
#include <stdint.h>

static const char* TAG = "linef";

// Tuning duty aktif; default dari konstanta compile-time, dapat diubah runtime
// lewat console ('cal base'/'cal min') untuk body yang lebih berat.
static int s_base_duty = LINE_PID_BASE_SPEED;
static int s_min_duty = MOTOR_MIN_DUTY;

// Error garis berbobot dari posisi sensor aktif.
// @return error -1..1 (posisi sensor -2..+2, dinormalisasi dengan 2).
static float line_error(const int line[SENSORS_LINE_COUNT], float fallback) {
    static const int weight[SENSORS_LINE_COUNT] = {-2, 0, 2};
    int sum = 0;
    int count = 0;

    for (int i = 0; i < SENSORS_LINE_COUNT; i++) {
        if (line[i]) {
            sum += weight[i];
            count++;
        }
    }
    if (count == 0) {
        return fallback;
    }
    return ((float)sum / (float)count) / 2.0f;
}

// Output kemudi PID diferensial.
// steer positif = koreksi ke kanan (roda kiri lebih cepat).
static int line_steer(float error, float previous_error) {
    const int limit = s_base_duty - s_min_duty;
    int steer = (int)(LINE_PID_KP * error + LINE_PID_KD * (error - previous_error));

    // Jangan pernah menurunkan roda yang lebih lambat sampai di bawah duty
    // minimum: di bawah ambang itu roda berhenti berputar (gesekan statis),
    // bukan melambat, sehingga koreksi berubah dari "membelok" menjadi "pivot".
    if (steer > limit) {
        steer = limit;
    }
    if (steer < -limit) {
        steer = -limit;
    }
    return steer;
}

void line_follower_reset(line_follower_t* follower) {
    follower->last_error = 0.0f;
    follower->lost_since_ms = -1;
    follower->center_blank_since_ms = -1;
    follower->blind_until_ms = 0;
    follower->last_pattern = -1;
}

bool line_follower_set_tuning(int base_duty, int min_duty) {
    if (base_duty <= 0 || base_duty > MOTOR_SPEED_MAX || min_duty < 0 || min_duty >= base_duty) {
        return false;
    }
    s_base_duty = base_duty;
    s_min_duty = min_duty;
    return true;
}

void line_follower_get_tuning(int* base_duty, int* min_duty) {
    if (base_duty != NULL) {
        *base_duty = s_base_duty;
    }
    if (min_duty != NULL) {
        *min_duty = s_min_duty;
    }
}

void line_follower_reset_tuning(void) {
    s_base_duty = LINE_PID_BASE_SPEED;
    s_min_duty = MOTOR_MIN_DUTY;
}

void line_follower_arm_blind(line_follower_t* follower, int64_t now) {
    follower->blind_until_ms = now + LINE_TURN_GRACE_MS;
    ESP_LOGI(TAG, "jendela buta %d ms: kemudi lurus, LINE_LOST ditahan", LINE_TURN_GRACE_MS);
}

bool line_follower_is_blind(const line_follower_t* follower, int64_t now) {
    return now < follower->blind_until_ms;
}

int line_pattern(const int line[SENSORS_LINE_COUNT]) {
    int pattern = 0;
    for (int i = 0; i < SENSORS_LINE_COUNT; i++) {
        pattern |= (line[i] & 1) << i;
    }
    return pattern;
}

bool line_follower_line_present(line_follower_t* follower, int pattern, int64_t now) {
    if (pattern & LINE_PATTERN_CENTER) {
        follower->center_blank_since_ms = -1;
        return true;
    }

    // Sensor tengah tidak melihat garis: jangan langsung menyimpulkan garis
    // hilang. Sisa cabang, patch marker, sambungan selotip, atau derau satu
    // sampel masih tertoleransi sampai LINE_CENTER_LOST_MS.
    if (follower->center_blank_since_ms < 0) {
        follower->center_blank_since_ms = now;
    }
    return now - follower->center_blank_since_ms <= LINE_CENTER_LOST_MS;
}

void line_follower_hold(line_follower_t* follower, int* left_duty, int* right_duty) {
    *left_duty = s_base_duty;
    *right_duty = s_base_duty;
    follower->last_error = 0.0f;
}

void line_follower_step(line_follower_t* follower, const int line[SENSORS_LINE_COUNT], int* left_duty,
                        int* right_duty) {
    const bool seen_left = line[0] != 0;
    const bool seen_center = line[1] != 0;
    const bool seen_right = line[2] != 0;
    const int pattern = line_pattern(line);

    // Garis hanya terlihat sensor samping: robot berada di samping garis atau
    // menyeberanginya dengan sudut besar. Diferensial PID terbatas
    // (base 235 - ambang gesek 190 = +/-45) tidak cukup mengoreksi sudut besar
    // sebelum garis keluar dari pandangan, jadi putar di tempat ke arah garis
    // sampai sensor tengah menemukannya kembali.
    if (!seen_center && (seen_left != seen_right)) {
        if (seen_left) {
            *left_duty = -LINE_PIVOT_DUTY;
            *right_duty = LINE_PIVOT_DUTY;
        } else {
            *left_duty = LINE_PIVOT_DUTY;
            *right_duty = -LINE_PIVOT_DUTY;
        }
        follower->last_error = 0.0f;
        if (pattern != follower->last_pattern) {
            ESP_LOGI(TAG, "pola %d%d%d: pivot %s duty %d/%d", seen_left ? 1 : 0, seen_center ? 1 : 0,
                     seen_right ? 1 : 0, seen_left ? "kiri" : "kanan", *left_duty, *right_duty);
            follower->last_pattern = pattern;
        }
        return;
    }

    const float error = line_error(line, follower->last_error);
    const int steer = line_steer(error, follower->last_error);
    follower->last_error = error;

    // steer positif = koreksi ke kanan, jadi roda kiri harus lebih cepat dan
    // roda kanan lebih lambat. Tanda ini menentukan arah umpan balik: bila
    // dibalik, garis di kiri justru membuat robot menjauh.
    *left_duty = s_base_duty + steer;
    *right_duty = s_base_duty - steer;

    // Jejak perubahan pola: satu-satunya cara memastikan sensor samping ikut
    // membaca saat robot melenceng. Kalau pola tidak pernah berubah dari 010,
    // kemudi memang tidak punya error untuk dikoreksi.
    if (pattern != follower->last_pattern) {
        ESP_LOGI(TAG, "pola %d%d%d: error %+.2f steer %+d duty %d/%d", seen_left ? 1 : 0, seen_center ? 1 : 0,
                 seen_right ? 1 : 0, error, steer, *left_duty, *right_duty);
        follower->last_pattern = pattern;
    }
}

bool line_follower_line_lost(line_follower_t* follower, bool line_present, int64_t now, int64_t limit_ms) {
    if (line_present) {
        follower->lost_since_ms = -1;
        return false;
    }
    if (follower->lost_since_ms < 0) {
        follower->lost_since_ms = now;
        return false;
    }
    return now - follower->lost_since_ms > limit_ms;
}
