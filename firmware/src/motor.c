#include "motor.h"

#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "graph.h"
#include "hal/gpio_types.h"
#include "hal/ledc_types.h"
#include "robot_geometry.h"
#include "sensors.h"
#include "soc/clk_tree_defs.h"
#include "soc/gpio_num.h"
#include "time_util.h"
#include <stddef.h>
#include <stdint.h>

static const char* TAG = "motor";

// arah hadap internal robot: selalu utara saat boot dan hanya berubah melalui
// fungsi putar di file ini.
static volatile dir_t s_heading = DIR_NORTH;

// Kecepatan putar di tempat. Duty harus jelas di atas MOTOR_MIN_DUTY (190);
// dinaikkan ke batas atas karena body lengkap menambah gesekan skid empat roda
// dan permintaan arusnya membuat baterai sag. 90 derajat 245, putar balik 255
// (putar balik paling berat: arah skid berlawanan dengan gerak sebelumnya).
#define TURN_SPEED_90 245
#define TURN_SPEED_UTURN 255
#define TURN_PRE_SETTLE_MS 150
#define TURN_POST_SETTLE_MS 150
// Laju putar terukur: 90 derajat ~1000 ms, 180 derajat ~1600 ms -> ~100
// derajat/s. Estimasi ulang setelah duty dinaikkan: ~110 derajat/s. Ukur ulang
// dengan 'kiri'/'balik' lalu 'cal rate' karena timing masa buta memakai nilai
// ini.
#define TURN_RATE_DEG_S 110.0f

// Putaran mencari garis. Masa buta = sudut yang harus dilewati sebelum garis
// boleh dianggap "garis keluar", supaya garis datang dan cabang dekat node tidak
// menghentikan putaran prematur. 50 derajat ~500 ms, 100 derajat ~1000 ms.
#define TURN_BLIND_90_DEG 50.0f
#define TURN_BLIND_UTURN_DEG 100.0f
// Sesudah target + margin sudut ini, putaran diperlambat sambil terus mencari.
// Margin harus positif supaya U-turn tidak diperlambat sebelum mencapai 180
// derajat; dengan margin tetap dari akhir masa buta, U-turn kehabisan tenaga
// di sekitar 160 derajat.
#define TURN_SEARCH_SLOW_MARGIN_DEG 20.0f
// Batas pencarian: sudut target + satu putaran penuh. Bila garis tetap tidak
// terlihat, robot berhenti menghadap target (bukan berhenti di sudut acak).
#define TURN_SEARCH_EXTRA_DEG 360.0f
#define TURN_LINE_RUNS 3 // sampel tengah berturut-turut = garis pasti
#define TURN_SAMPLE_MS 10

// Kecepatan ground acuan pada duty line follower (LINE_PID_BASE_SPEED=235).
// Diukur 560 mm/s pada duty 215; karena base naik ~9%, default diskalakan ke
// ~610 mm/s sebagai perkiraan. WAJIB diukur ulang dengan 'maju 500'/'maju 1000'
// lalu 'cal aspeed': kalau terlalu tinggi robot berhenti sebelum node, kalau
// terlalu rendah robot melewati node.
#define APPROACH_SPEED_MM_S 610.0f
// Jarak luncur selama rem dinamis. Motor berhenti dalam MOTOR_BRAKE_MS, dan
// selama itu robot masih bergerak maju; jarak ini dikurangkan dari approach
// supaya poros berhenti di node, bukan setelahnya. Ukur ulang lewat 'cal brake'.
// 610 mm/s yang melambat linier ke 0 dalam 150 ms menempuh ~46 mm; 45 mm dipilih
// mendekati perkiraan itu agar sisa error kecil dan cenderung kurang-putar
// (mudah dikoreksi PID), bukan lebih-putar yang membuat garis keluar sulit
// ditemukan busur sensor tengah.
#define APPROACH_BRAKE_MM 45.0f

// Kalibrasi aktif: defaultnya mengikuti konstanta di atas, tetapi bisa diubah
// saat runtime lewat motor_set_calibration() tanpa mengubah source.
static motor_calibration_t s_cal = {
    .turn_speed_90 = TURN_SPEED_90,
    .turn_speed_uturn = TURN_SPEED_UTURN,
    .turn_pre_settle_ms = TURN_PRE_SETTLE_MS,
    .turn_post_settle_ms = TURN_POST_SETTLE_MS,
    .turn_rate_deg_s = TURN_RATE_DEG_S,
    .approach_distance_mm = APPROACH_FROM_ENTER_MM,
    .approach_speed_mm_s = APPROACH_SPEED_MM_S,
    .approach_brake_mm = APPROACH_BRAKE_MM,
    .marker_len_mm = MARKER_L_EFF_MM,
};

// Kanal LEDC motor (satu timer bersama, 1 kHz, 8-bit).
#define MOTOR_LEDC_TIMER LEDC_TIMER_0
#define MOTOR_LEDC_CH_LEFT LEDC_CHANNEL_0
#define MOTOR_LEDC_CH_RIGHT LEDC_CHANNEL_1

// Menulis level logika pada pin output motor.
static void pin_write(int pin, int level) {
    gpio_set_level((gpio_num_t)pin, level);
}

// Menggerakkan satu roda: atur pin arah dari tanda kecepatan, lalu duty PWM.
static void motor_drive(int in1, int in2, ledc_channel_t channel, int speed) {
    if (speed >= 0) {
        pin_write(in1, 1);
        pin_write(in2, 0);
    } else {
        pin_write(in1, 0);
        pin_write(in2, 1);
        speed = -speed;
    }

    ledc_set_duty(LEDC_LOW_SPEED_MODE, channel, (uint32_t)speed);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, channel);
}

esp_err_t motor_init(void) {
    // Pin arah L298N.
    const gpio_config_t dir_cfg = {
        .pin_bit_mask =
            (1ULL << MOTOR_PIN_IN1) | (1ULL << MOTOR_PIN_IN2) | (1ULL << MOTOR_PIN_IN3) | (1ULL << MOTOR_PIN_IN4),
        .mode = GPIO_MODE_INPUT_OUTPUT, // input ikut aktif agar gpio_get_level() bisa dipakai untuk diagnostik
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_RETURN_ON_ERROR(gpio_config(&dir_cfg), TAG, "Motor GPIO failed");

    // Kanal PWM ENA/ENB dari satu timer (1 kHz, 8-bit).
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = MOTOR_LEDC_TIMER,
        .duty_resolution = MOTOR_PWM_RESOLUTION,
        .freq_hz = MOTOR_PWM_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "LEDC timer failed");

    const ledc_channel_config_t channels[] = {
        {
            .gpio_num = MOTOR_PIN_ENA,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = MOTOR_LEDC_CH_LEFT,
            .intr_type = LEDC_INTR_DISABLE,
            .timer_sel = MOTOR_LEDC_TIMER,
            .duty = 0,
            .hpoint = 0,
        },
        {
            .gpio_num = MOTOR_PIN_ENB,
            .speed_mode = LEDC_LOW_SPEED_MODE,
            .channel = MOTOR_LEDC_CH_RIGHT,
            .intr_type = LEDC_INTR_DISABLE,
            .timer_sel = MOTOR_LEDC_TIMER,
            .duty = 0,
            .hpoint = 0,
        },
    };
    for (size_t i = 0; i < 2; i++) {
        ESP_RETURN_ON_ERROR(ledc_channel_config(&channels[i]), TAG, "LEDC channel %d failed", (int)i);
    }

    motor_halt();
    s_heading = DIR_NORTH;

    ESP_LOGI(TAG, "L298N ready (PWM %d Hz, %d-bit), heading %s", MOTOR_PWM_FREQ_HZ, MOTOR_PWM_RESOLUTION,
             STR_DIR[s_heading]);
    return ESP_OK;
}

void motor_set_speed(int left, int right) {
    // Batasi ke rentang duty 8-bit; tanda menentukan arah.
    if (left > MOTOR_SPEED_MAX) {
        left = MOTOR_SPEED_MAX;
    }
    if (left < -MOTOR_SPEED_MAX) {
        left = -MOTOR_SPEED_MAX;
    }
    if (right > MOTOR_SPEED_MAX) {
        right = MOTOR_SPEED_MAX;
    }
    if (right < -MOTOR_SPEED_MAX) {
        right = -MOTOR_SPEED_MAX;
    }

    motor_drive(MOTOR_PIN_IN1, MOTOR_PIN_IN2, MOTOR_LEDC_CH_LEFT, left);
    motor_drive(MOTOR_PIN_IN3, MOTOR_PIN_IN4, MOTOR_LEDC_CH_RIGHT, right);
}

void motor_halt(void) {
    pin_write(MOTOR_PIN_IN1, 0);
    pin_write(MOTOR_PIN_IN2, 0);
    pin_write(MOTOR_PIN_IN3, 0);
    pin_write(MOTOR_PIN_IN4, 0);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, MOTOR_LEDC_CH_LEFT, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, MOTOR_LEDC_CH_LEFT);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, MOTOR_LEDC_CH_RIGHT, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, MOTOR_LEDC_CH_RIGHT);
}

void motor_brake(void) {
    // L298N: IN1=IN2=1 (dan IN3=IN4=1) membuat kedua output kanal high,
    // sehingga terminal motor terhubung singkat. Putaran yang tersisa
    // menghasilkan arus balik dan torsi pengereman yang mengecil seiring
    // kecepatan, jadi robot berhenti tanpa membalik arah.
    pin_write(MOTOR_PIN_IN1, 1);
    pin_write(MOTOR_PIN_IN2, 1);
    pin_write(MOTOR_PIN_IN3, 1);
    pin_write(MOTOR_PIN_IN4, 1);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, MOTOR_LEDC_CH_LEFT, MOTOR_SPEED_MAX);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, MOTOR_LEDC_CH_LEFT);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, MOTOR_LEDC_CH_RIGHT, MOTOR_SPEED_MAX);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, MOTOR_LEDC_CH_RIGHT);
    vTaskDelay(pdMS_TO_TICKS(MOTOR_BRAKE_MS));
    motor_halt();
}

dir_t motor_get_heading(void) {
    return s_heading;
}

// Selisih arah tujuan terhadap arah sekarang: 1 = kanan, 2 = balik, 3 = kiri.
static int heading_delta(dir_t target_dir) {
    return ((int)(target_dir & 0x03) - (int)s_heading + 4) % 4;
}

// Arah putar untuk delta tertentu: +1 = roda kiri maju (putar kanan), -1 = kiri.
// Putar balik 180 derajat juga diambil searah jarum jam.
static int turn_spin(int delta) {
    return delta == 3 ? -1 : 1;
}

// Besar sudut putar terpendek: kanan 90, balik 180, kiri 90 (bukan 270).
// `delta` adalah (target - sekarang) mod 4, jadi kiri selalu bernilai 3.
static int turn_degrees(int delta) {
    return (delta == 3 ? 1 : delta) * 90;
}

void motor_get_calibration(motor_calibration_t* out) {
    if (out != NULL) {
        *out = s_cal;
    }
}

esp_err_t motor_set_calibration(const motor_calibration_t* cal) {
    if (cal == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (cal->turn_speed_90 < 0 || cal->turn_speed_90 > MOTOR_SPEED_MAX || cal->turn_speed_uturn < 0 ||
        cal->turn_speed_uturn > MOTOR_SPEED_MAX || cal->turn_pre_settle_ms < 0 || cal->turn_post_settle_ms < 0 ||
        cal->turn_rate_deg_s <= 0.0f || cal->approach_distance_mm <= 0.0f || cal->approach_speed_mm_s <= 0.0f ||
        cal->approach_brake_mm < 0.0f || cal->approach_brake_mm >= cal->approach_distance_mm ||
        cal->marker_len_mm <= 0.0f) {
        return ESP_ERR_INVALID_ARG;
    }

    s_cal = *cal;
    return ESP_OK;
}

void motor_reset_calibration(void) {
    const motor_calibration_t defaults = {
        .turn_speed_90 = TURN_SPEED_90,
        .turn_speed_uturn = TURN_SPEED_UTURN,
        .turn_pre_settle_ms = TURN_PRE_SETTLE_MS,
        .turn_post_settle_ms = TURN_POST_SETTLE_MS,
        .turn_rate_deg_s = TURN_RATE_DEG_S,
        .approach_distance_mm = APPROACH_FROM_ENTER_MM,
        .approach_speed_mm_s = APPROACH_SPEED_MM_S,
        .approach_brake_mm = APPROACH_BRAKE_MM,
        .marker_len_mm = MARKER_L_EFF_MM,
    };
    s_cal = defaults;
}

// Durasi approach = (jarak - luncur rem) / kecepatan ground terkalibrasi.
// Rem diterapkan tepat saat durasi habis, jadi jarak yang harus ditempuh roda
// sebelum rem adalah jarak node dikurangi jarak luncur. Tanpa koreksi ini poros
// berhenti ~45 mm melewati node, dan busur sensor tengah tidak lagi memotong
// garis keluar pada sudut yang benar (robot berhenti miring).
int motor_approach_ms(const motor_calibration_t* cal) {
    if (cal == NULL || cal->approach_distance_mm <= 0.0f || cal->approach_speed_mm_s <= 0.0f) {
        return 0;
    }
    float drive_mm = cal->approach_distance_mm - cal->approach_brake_mm;
    if (drive_mm < 0.0f) {
        drive_mm = 0.0f;
    }
    const float ms = drive_mm * 1000.0f / cal->approach_speed_mm_s;
    if (ms <= 0.0f) {
        return 0;
    }
    if (ms > 60000.0f) {
        return 60000; // batas aman: jangan sampai approach menggantung
    }
    return (int)(ms + 0.5f);
}

void motor_face_heading(dir_t target_dir) {
    const dir_t target = (dir_t)(target_dir & 0x03);
    const int delta = heading_delta(target);
    if (delta == 0) {
        return;
    }

    const int spin = turn_spin(delta);
    const int duty = (delta == 2) ? s_cal.turn_speed_uturn : s_cal.turn_speed_90;
    const int duration_ms = (int)(((float)turn_degrees(delta) * 1000.0f / s_cal.turn_rate_deg_s) + 0.5f);

    motor_halt();
    vTaskDelay(pdMS_TO_TICKS(s_cal.turn_pre_settle_ms));
    motor_set_speed(spin * duty, -spin * duty);
    vTaskDelay(pdMS_TO_TICKS(duration_ms));
    motor_brake();
    vTaskDelay(pdMS_TO_TICKS(s_cal.turn_post_settle_ms));
    s_heading = target;
}

bool motor_turn_to_heading(dir_t target_dir) {
    const dir_t target = (dir_t)(target_dir & 0x03);
    const int delta = heading_delta(target);
    if (delta == 0) {
        return true;
    }

    const bool uturn = (delta == 2);
    const int spin = turn_spin(delta);
    const int fast = uturn ? s_cal.turn_speed_uturn : s_cal.turn_speed_90;
    const int turn_ms = (int)(((float)turn_degrees(delta) * 1000.0f / s_cal.turn_rate_deg_s) + 0.5f);
    const float blind_deg = uturn ? TURN_BLIND_UTURN_DEG : TURN_BLIND_90_DEG;
    const int blind_ms = (int)((blind_deg * 1000.0f / s_cal.turn_rate_deg_s) + 0.5f);
    const int slow_margin_ms = (int)((TURN_SEARCH_SLOW_MARGIN_DEG * 1000.0f / s_cal.turn_rate_deg_s) + 0.5f);
    const int slow_at_ms = turn_ms + slow_margin_ms;
    const int hard_ms =
        (int)((((float)turn_degrees(delta) + TURN_SEARCH_EXTRA_DEG) * 1000.0f / s_cal.turn_rate_deg_s) + 0.5f);

    motor_halt();
    vTaskDelay(pdMS_TO_TICKS(s_cal.turn_pre_settle_ms));
    motor_set_speed(spin * fast, -spin * fast);
    ESP_LOGI(TAG, "Putar %d derajat ke %s: buta %d ms, cari garis lewat sensor tengah", delta == 2 ? 180 : 90,
             spin > 0 ? "kanan" : "kiri", blind_ms);

    const int64_t start = now_ms();
    int64_t elapsed = 0;
    int line_streak = 0;
    bool slowed = false;

    for (;;) {
        int line[SENSORS_LINE_COUNT];
        sensors_read_line(line);
        elapsed = now_ms() - start;

        if (elapsed >= blind_ms) {
            line_streak = line[1] ? line_streak + 1 : 0;
            if (line_streak >= TURN_LINE_RUNS) {
                break;
            }
        } else {
            line_streak = 0;
        }

        if (elapsed >= hard_ms) {
            break;
        }
        if (!slowed && elapsed >= slow_at_ms) {
            slowed = true;
            // Perlambatan ikut duty putar aktif, bukan angka tetap, supaya tetap
            // bertenaga saat body berbeban. Minimum 20 di atas ambang gesek.
            int slow = (fast * 9) / 10;
            if (slow < MOTOR_MIN_DUTY + 20) {
                slow = MOTOR_MIN_DUTY + 20;
            }
            motor_set_speed(spin * slow, -spin * slow);
            ESP_LOGW(TAG, "Garis belum terlihat setelah %d ms, memperlambat pencarian ke duty %d", (int)elapsed, slow);
        }
        vTaskDelay(pdMS_TO_TICKS(TURN_SAMPLE_MS));
    }

    motor_brake();
    vTaskDelay(pdMS_TO_TICKS(s_cal.turn_post_settle_ms));
    s_heading = target;

    const bool found = line_streak >= TURN_LINE_RUNS;
    if (found) {
        ESP_LOGI(TAG, "Garis ditemukan setelah %lld ms", (long long)elapsed);
    } else {
        ESP_LOGW(TAG, "Garis tidak ditemukan dalam %lld ms; berhenti menghadap target", (long long)elapsed);
    }
    return found;
}
