#include "dwell.h"
#include "esp_err.h"
#include "esp_event.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "executor.h"
#include "freertos/projdefs.h"
#include "graph_fetch.h"
#include "motor.h"
#include "mqtt.h"
#include "nvs_flash.h"
#include "path_resolver.h"
#include "sensors.h"
#include "wifi.h"
#include <inttypes.h>

static const char* TAG = "main";

#ifndef ADAM_MOTOR_DEMO
// Mode normal: aplikasi penuh (MQTT, Dijkstra, sensor, dwell)

// Titik masuk aplikasi normal
void app_main(void) {
    ESP_LOGI(TAG, "Startup...");
    ESP_LOGI(TAG, "Free memory: %" PRIu32 " bytes", esp_get_free_heap_size());
    ESP_LOGI(TAG, "IDF version: %s", esp_get_idf_version());

    // Inisialisasi NVS
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // Inisialisasi stack jaringan global
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    // Saat boot, robot berada di node 'A' menghadap utara dengan status IDLE: motor
    // dimulai menghadap utara, Route Finder dimulai di node 0, dan executor dimulai IDLE.
    // Lapisan perangkat keras diinisialisasi terlebih dahulu (motor, sensor, servo), lalu Task Executor.
    ESP_ERROR_CHECK(motor_init());
    ESP_ERROR_CHECK(sensors_init());
    ESP_ERROR_CHECK(dwell_init());

    ESP_ERROR_CHECK_WITHOUT_ABORT(wifi_init_sta());

    // graf diunduh dari server (GET /graph.bin, https). Task Fetch dimulai di sini;
    // MQTT menunggu hingga selesai di mqtt_app_start().
    ESP_ERROR_CHECK(graph_fetch_init());

    // Konsumen diinisialisasi sebelum produsen: handler koneksi MQTT mempublikasikan
    // snapshot telemetri sebelum online = 1, sehingga executor harus siap sebelum klien
    // dapat terhubung. Route Finder menunggu kotak surat siap.
    ESP_ERROR_CHECK(path_resolver_init());
    ESP_ERROR_CHECK(executor_init());

    ESP_ERROR_CHECK(mqtt_app_start());
}

#else
// Mode demo motor: hanya L298N, tanpa WiFi/MQTT/sensor/navigasi
// Urutan: maju -> meluncur -> mundur -> meluncur -> kiri -> kanan -> berhenti
#    include "freertos/FreeRTOS.h"
#    include "freertos/task.h"

void app_main(void) {
    ESP_LOGI(TAG, "=== ADAM MOTOR DEMO ===");
    motor_init();

    const int speed = 160; // Duty PWM dasar untuk mengikuti garis (basis PID).
    for (;;) {
        ESP_LOGI(TAG, "[1] FORWARD %d (2000 ms)", speed);
        motor_set_speed(speed, speed);
        vTaskDelay(pdMS_TO_TICKS(2000));

        ESP_LOGI(TAG, "[2] COAST 1000 ms");
        motor_set_speed(0, 0);
        vTaskDelay(pdMS_TO_TICKS(1000));

        ESP_LOGI(TAG, "[3] BACKWARD %d (1500 ms)", speed);
        motor_set_speed(-speed, -speed);
        vTaskDelay(pdMS_TO_TICKS(1500));

        ESP_LOGI(TAG, "[4] COAST 1000 ms");
        motor_set_speed(0, 0);
        vTaskDelay(pdMS_TO_TICKS(1000));

        ESP_LOGI(TAG, "[5] TURN LEFT (1000 ms)");
        motor_set_speed(-120, 120);
        vTaskDelay(pdMS_TO_TICKS(1000));

        ESP_LOGI(TAG, "[6] COAST 500 ms");
        motor_set_speed(0, 0);
        vTaskDelay(pdMS_TO_TICKS(500));

        ESP_LOGI(TAG, "[7] TURN RIGHT (1000 ms)");
        motor_set_speed(120, -120);
        vTaskDelay(pdMS_TO_TICKS(1000));

        ESP_LOGI(TAG, "[8] STOP 5000 ms");
        motor_halt();
        vTaskDelay(pdMS_TO_TICKS(5000));
    }
}
#endif
