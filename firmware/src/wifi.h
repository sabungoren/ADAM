#ifndef SRC_WIFI_H
#define SRC_WIFI_H

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

// Memulai STA (kredensial berasal dari NVS) dan menunggu percobaan koneksi pertama
// selesai.
// @return ESP_OK saat terhubung, ESP_FAIL setelah semua percobaan gagal,
//         ESP_ERR_INVALID_STATE saat NVS tidak memiliki SSID.
esp_err_t wifi_init_sta(void);

// Menunggu hingga timeout_ms agar STA memperoleh IP.
// @param timeout_ms batas waktu tunggu.
// @return true jika terhubung sebelum timeout, false jika tidak.
bool wifi_wait_connected(uint32_t timeout_ms);

#endif
