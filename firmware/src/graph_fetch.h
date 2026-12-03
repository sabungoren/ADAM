#ifndef SRC_GRAPH_FETCH_H
#define SRC_GRAPH_FETCH_H

#include "esp_err.h"
#include <stdbool.h>

// Memulai Task Fetch satu kali saat boot. Fungsi ini kembali setelah tugas dibuat,
// bukan setelah pengambilan selesai; gunakan graph_fetch_success() untuk menunggu hasilnya.
// @return ESP_OK jika berhasil.
esp_err_t graph_fetch_init(void);

// Reset admin: jalankan pengambilan lagi di Task Fetch baru dan
// blokir sampai selesai. Pengambilan membutuhkan ~8 KB untuk handshake TLS, sehingga
// tidak pernah berjalan di stack pemanggil.
// @return true jika graf berhasil dipasang.
bool graph_fetch_rerun(void);

// Blokir sampai pengambilan selesai (berhasil, timeout WiFi, atau 3 percobaan habis),
// sehingga pemanggil tidak boleh menahan lock yang dibutuhkan jalur pengambilan.
// @return true jika pengambilan terakhir memasang graf.
bool graph_fetch_success(void);

#endif
