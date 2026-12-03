#ifndef SRC_DWELL_H
#define SRC_DWELL_H

#include "esp_err.h"

// Durasi dwell pada node tujuan (15 detik).
#define DWELL_TIME_MS 15000
// Batas keras untuk seluruh durasi dwell: sensor IR tangan dapat mengatur ulang timer 15 detik,
// tetapi tidak melewati total ini. Batas ini menjaga durasi dwell tetap wajar (queue FIFO)
// dan memastikan robot tidak terkunci dalam status DWELL selamanya.
#define DWELL_TOTAL_MAX_MS 60000
// Sudut servo tutup tempat sampah
#define DWELL_SERVO_OPEN_DEG 90
#define DWELL_SERVO_CLOSE_DEG 0

// Menginisialisasi timer dan kanal LEDC servo tutup, lalu menutup tutup.
// @return ESP_OK jika berhasil.
esp_err_t dwell_init(void);

// Menutup tutup tempat sampah (tutup harus tertutup saat robot masuk ERROR).
// Dapat dipanggil di luar dwell_run(), misalnya dari penanganan error Task Executor
// atau dari tugas lain.
void dwell_close_lid(void);

// Prosedur dwell pada node tujuan (memblokir):
// 1) buka tutup dengan servo, 2) jalankan timer dwell dan atur ulang
// selama sensor IR tangan di bukaan tempat sampah mendeteksi tangan,
// 3) tutup tutup kembali.
// Dipanggil dari Task Executor saat robot sedang berdiri di node.
void dwell_run(void);

#endif
