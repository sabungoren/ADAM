#include "dwell.h"

#include "driver/ledc.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "hal/ledc_types.h"
#include "sensors.h"
#include "soc/clk_tree_defs.h"
#include <stdbool.h>
#include <stdint.h>

static const char* TAG = "dwell";

// Servo tutup tempat sampah (kalibrasi: 500-2400 us)
#define DWELL_SERVO_PIN 23
#define DWELL_SERVO_FREQ_HZ 50
#define DWELL_SERVO_RESOLUTION 14
#define DWELL_SERVO_MIN_US 500
#define DWELL_SERVO_MAX_US 2400
#define DWELL_SERVO_RANGE_DEG 180
#define DWELL_SERVO_LEDC_TIMER LEDC_TIMER_1
#define DWELL_SERVO_LEDC_CHANNEL LEDC_CHANNEL_2

// Periode sampling sensor IR tangan selama dwell
#define DWELL_SAMPLE_MS 200

// Waktu monotonik dalam milidetik
static inline int64_t dwell_now_ms(void) {
    return esp_timer_get_time() / 1000;
}

// Mengatur sudut servo tutup, 0 sampai 180 derajat (lebar pulsa 500-2400 us)
static void servo_set_angle(int deg) {
    if (deg < 0) {
        deg = 0;
    }
    if (deg > DWELL_SERVO_RANGE_DEG) {
        deg = DWELL_SERVO_RANGE_DEG;
    }

    uint32_t us =
        DWELL_SERVO_MIN_US + ((uint32_t)((DWELL_SERVO_MAX_US - DWELL_SERVO_MIN_US) * deg) / DWELL_SERVO_RANGE_DEG);
    // 50 Hz berarti periode 20000 us; duty adalah lebar pulsa di dalam periode tersebut.
    uint32_t duty = (uint32_t)(((uint64_t)us * (1U << DWELL_SERVO_RESOLUTION)) / 20000U);

    ledc_set_duty(LEDC_LOW_SPEED_MODE, DWELL_SERVO_LEDC_CHANNEL, duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, DWELL_SERVO_LEDC_CHANNEL);
}

esp_err_t dwell_init(void) {
    // Timer LEDC khusus untuk servo tutup.
    const ledc_timer_config_t timer = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = DWELL_SERVO_LEDC_TIMER,
        .duty_resolution = DWELL_SERVO_RESOLUTION,
        .freq_hz = DWELL_SERVO_FREQ_HZ,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_RETURN_ON_ERROR(ledc_timer_config(&timer), TAG, "servo ledc timer failed");

    const ledc_channel_config_t chan = {
        .gpio_num = DWELL_SERVO_PIN,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = DWELL_SERVO_LEDC_CHANNEL,
        .intr_type = LEDC_INTR_DISABLE,
        .timer_sel = DWELL_SERVO_LEDC_TIMER,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_RETURN_ON_ERROR(ledc_channel_config(&chan), TAG, "servo ledc channel failed");

    servo_set_angle(DWELL_SERVO_CLOSE_DEG);
    ESP_LOGI(TAG, "Lid servo ready (pin %d, %d Hz, %d-%d us)", DWELL_SERVO_PIN, DWELL_SERVO_FREQ_HZ, DWELL_SERVO_MIN_US,
             DWELL_SERVO_MAX_US);
    return ESP_OK;
}

void dwell_close_lid(void) {
    servo_set_angle(DWELL_SERVO_CLOSE_DEG);
}

void dwell_run(void) {
    ESP_LOGI(TAG, "Opening lid");
    servo_set_angle(DWELL_SERVO_OPEN_DEG);

    // Notifikasi kedatangan: 2 bunyi bip pendek.
    sensors_beep(80);
    vTaskDelay(pdMS_TO_TICKS(50));
    sensors_beep(80);

    int64_t dwell_start = dwell_now_ms();
    int64_t total_start = dwell_start;
    bool capped = false;

    // Loop dwell: timer 15 detik, diatur ulang selama sensor IR tangan mendeteksi tangan.
    // DWELL_TOTAL_MAX_MS membatasi seluruh durasi dwell, sehingga tangan yang tidak pernah
    // meninggalkan bukaan tidak dapat menahan node selamanya.
    while (dwell_now_ms() - dwell_start < DWELL_TIME_MS) {
        if (dwell_now_ms() - total_start >= DWELL_TOTAL_MAX_MS) {
            capped = true;
            break;
        }

        if (sensors_is_hand_detected()) {
            dwell_start = dwell_now_ms();
        }

        vTaskDelay(pdMS_TO_TICKS(DWELL_SAMPLE_MS));
    }

    if (capped) {
        ESP_LOGW(TAG, "Dwell cap reached, closing lid");
    } else {
        ESP_LOGI(TAG, "Closing lid");
    }
    servo_set_angle(DWELL_SERVO_CLOSE_DEG);

    // Notifikasi dwell selesai. Pemanggil (Task Executor) mempublikasikan ulang
    // kapasitas sampah tepat setelah fungsi ini kembali, saat tutup sudah tertutup kembali.
    sensors_beep(120);
}
