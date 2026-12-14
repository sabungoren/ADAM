#ifndef SRC_SENSORS_H
#define SRC_SENSORS_H

#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

// Sensor garis IR BFD-1000; hanya 3 kanal tengah yang digunakan.
#define SENSORS_PIN_LF_LEFT 35
#define SENSORS_PIN_LF_MIDDLE 34
#define SENSORS_PIN_LF_RIGHT 39
#define SENSORS_LINE_COUNT 3

// Output digital garis BFD-1000 bersifat active-low: LOW saat sensor melihat
// garis hitam, HIGH pada latar putih. Atur ke 0 untuk modul yang mengeluarkan
// HIGH pada warna hitam.
#define SENSORS_LINE_ACTIVE_LOW 1

// Sensor IR tangan FC-51 di bukaan tempat sampah (LOW = tangan/objek terdeteksi).
// Digunakan oleh loop dwell untuk memperpanjang timer saat pengguna membuang sampah.
#define SENSORS_PIN_HAND_IR 13

// Sensor warna TCS3200 (deteksi penanda warna node).
#define SENSORS_PIN_TCS_S0 19
#define SENSORS_PIN_TCS_S1 18
#define SENSORS_PIN_TCS_S2 5
#define SENSORS_PIN_TCS_S3 17
#define SENSORS_PIN_TCS_OUT 16

// Deteksi marker hijau: kanal hijau harus terang DAN mendominasi merah/biru.
// Hijau di bawah LED putih memantulkan G jauh lebih kuat daripada R/B, sehingga
// pulsa G pendek sedangkan R dan B panjang. Lantai putih membuat ketiganya
// pendek (tidak dominan); garis hitam membuat ketiganya panjang.
// Pengukuran lapangan: hijau R=773 G=558 B=779 us, putih R=484 G=490 B=430 us.
// Rasio 1.2 memberi margin aman di kedua sisi (hijau 1.39, putih <=1.00).
#define SENSORS_TCS_GREEN_MAX_US 900
#define SENSORS_TCS_GREEN_RATIO 1.2f
// Batas ukur per kanal (us): nilai ini berarti tidak ada pulsa yang selesai.
#define SENSORS_TCS_PULSE_TIMEOUT_US 2000
// Batas ukur khusus deteksi penanda (us). Garis hitam (>=1480 us) sudah pasti
// bukan penanda, jadi begitu pulsa melewati 1000 us pengukuran dihentikan dan
// kanal berikutnya dicoba. Akibatnya satu sampel penanda maksimum
// 3 x (500 us settle + 1000 us) = 4,5 ms, dan hanya 0,8 ms saat penanda terang.
#define SENSORS_TCS_MARKER_TIMEOUT_US 1000

// Sensor ultrasonik HC-SR04 (kapasitas sampah di dalam tempat sampah).
#define SENSORS_PIN_US_TRIG 4
#define SENSORS_PIN_US_ECHO 15

// Kalibrasi dua jarak ini pada tempat sampah nyata. Sensor dipasang di bagian atas tetap
// tempat sampah dan menghadap ke permukaan sampah:
// EMPTY_CM: jarak ke dasar saat tempat sampah kosong
// FULL_CM: jarak ke permukaan saat tempat sampah dianggap penuh
#define SENSORS_TRASH_EMPTY_CM 30.0f
#define SENSORS_TRASH_FULL_CM 5.0f

// Level (0..100) saat tempat sampah dianggap penuh: request bergerak ditolak
// sampai level turun di bawahnya lagi. Disetel sedikit di bawah 100 agar derau ultrasonik
// di tepi ambang tidak membalik keputusan.
#define SENSORS_TRASH_FULL_PERCENT 95

// Indikator buzzer + ADC pembagi tegangan baterai
#define SENSORS_PIN_BUZZER 2
#define SENSORS_PIN_BATTERY_ADC 36 // GPIO36 = ADC1_CH0; kanal dikonfigurasi di sensors.c.

// Menginisialisasi GPIO sensor, kanal ADC battery, dan skala output TCS3200
// (build mock menjalankan tugas mock sensor sebagai gantinya).
// @return ESP_OK jika berhasil.
esp_err_t sensors_init(void);

// Membaca 3 kanal BFD-1000 (kiri, tengah, kanan): 1 = garis terdeteksi.
// @param line array untuk menulis data sensor.
void sensors_read_line(int line[SENSORS_LINE_COUNT]);

// Satu sampel TCS3200 untuk diagnosa dan pengukuran transit marker.
typedef struct {
    uint32_t r_us; // pulsa mentah (us); SENSORS_TCS_PULSE_TIMEOUT_US = tak terukur
    uint32_t g_us;
    uint32_t b_us;
    bool green; // hasil klasifikasi green-dominance
} sensors_marker_sample_t;

// Mendeteksi marker hijau di bawah robot (= node).
// Mengukur kanal G lebih dulu dan berhenti cepat bila tidak terang, lalu
// memastikan R dan B mendominasi. Lantai putih dan garis hitam tidak lolos.
// @return false pada garis hitam, lantai putih, atau permukaan kosong.
bool sensors_is_color_marker_present(void);

// Baca ketiga kanal warna mentah sekaligus (diagnosa, memblokir lebih lama).
// @param out diisi pulsa R/G/B dan hasil klasifikasi green.
// @return false bila pemilihan kanal warna gagal.
bool sensors_read_marker(sensors_marker_sample_t* out);

// @return jarak ultrasonik dalam cm (timeout mengembalikan jangkauan maksimum sensor).
float sensors_get_ultrasonic_distance_cm(void);

// @return kapasitas sampah 0..100% dari jarak HC-SR04 (100 = penuh).
uint8_t sensors_get_trash_level_percent(void);

// @return true saat sensor IR tangan di bukaan tempat sampah mendeteksi tangan (LOW).
bool sensors_is_hand_detected(void);

// Level baterai dari ADC pembagi tegangan.
// @return level baterai 0..100.
uint8_t sensors_get_battery_percent(void);

// Bunyi bip buzzer yang memblokir.
// @param ms durasi bunyi bip dalam milidetik.
void sensors_beep(int ms);

#endif
