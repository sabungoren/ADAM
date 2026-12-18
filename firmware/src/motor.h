#ifndef SRC_MOTOR_H
#define SRC_MOTOR_H

#include "esp_err.h"
#include "graph.h"
#include <stdbool.h>
#include <stdint.h>

// Pin driver motor L298N.
#define MOTOR_PIN_ENA 14 // PWM kecepatan roda kiri
#define MOTOR_PIN_IN1 27 // direction roda kiri 1
#define MOTOR_PIN_IN2 26 // direction roda kiri 2
#define MOTOR_PIN_ENB 32 // PWM kecepatan roda kanan
#define MOTOR_PIN_IN3 25 // direction roda kanan 1
#define MOTOR_PIN_IN4 33 // direction roda kanan 2

#define MOTOR_PWM_FREQ_HZ 1000
#define MOTOR_PWM_RESOLUTION 8 // Resolusi 8-bit (0 - 255).

// Duty PWM maksimum per roda (sesuai resolusi 8-bit).
#define MOTOR_SPEED_MAX 255

// Duty minimum agar roda benar-benar berputar. Di bawah nilai ini motor hanya
// berdengung: torsi tidak cukup melawan gesekan statis gearbox + drop tegangan
// L298N (~1,4-2 V). Diukur di lapangan tanpa beban: robot mulai bergerak
// sekitar duty 170. Body lengkap menambah gesekan statis, jadi ambang dinaikkan
// ke 190 supaya roda yang diperlambat PID tetap menggelinding saat berbeban.
// Nilai ini harus lebih rendah dari LINE_PID_BASE_SPEED, kalau tidak roda yang
// dikoreksi akan berhenti berputar.
#define MOTOR_MIN_DUTY 190

// Durasi rem dinamis sebelum menyatakan robot berhenti (ms). Roda tidak
// langsung berhenti saat PWM dimatikan; tanpa rem ini robot meluncur melewati
// titik berhenti dan berhenti dengan sudut miring setelah putaran.
#define MOTOR_BRAKE_MS 150

// Kalibrasi gerak yang dapat diubah saat runtime (misalnya dari console demo).
typedef struct {
    int turn_speed_90;       // duty PWM putar 90 derajat.
    int turn_speed_uturn;    // duty PWM putar 180 derajat.
    int turn_pre_settle_ms;  // jeda sebelum manuver putar.
    int turn_post_settle_ms; // jeda sesudah manuver putar.

    // Laju putar di tempat pada duty belok, derajat/detik. Dipakai untuk dua
    // hal yang butuh perkiraan sudut tanpa sensor absolut: menghitung masa buta
    // (sudut yang harus dilewati sebelum garis dicari) dan memutar tanpa
    // mencari garis (menghadap arah tetap).
    float turn_rate_deg_s;

    // Geometri node (lihat robot_geometry.h). Approach adalah jarak, bukan
    // durasi: penanda dibaca di posisi sensor warna sedangkan poros roda masih
    // `approach_distance_mm` di belakangnya.
    float approach_distance_mm; // penanda terdeteksi -> poros tepat di node.
    float approach_speed_mm_s;  // kecepatan ground terukur pada duty line follower.
    float approach_brake_mm;    // jarak luncur saat rem dinamis (dikurangi dari approach).
    float marker_len_mm;        // L_eff hijau untuk menghitung kecepatan dari transit.
} motor_calibration_t;

// Menyalin kalibrasi yang sedang aktif ke `out`.
void motor_get_calibration(motor_calibration_t* out);

// Mengganti kalibrasi aktif. @return ESP_OK, atau ESP_ERR_INVALID_ARG jika
// `cal` NULL, duty di luar 0..MOTOR_SPEED_MAX, durasi negatif, atau laju putar
// dan geometri tidak positif.
esp_err_t motor_set_calibration(const motor_calibration_t* cal);

// Mengembalikan kalibrasi aktif ke nilai default di motor.c.
void motor_reset_calibration(void);

// Menghitung durasi approach dari jarak, jarak luncur rem, dan kecepatan ground
// terkalibrasi. @return durasi ms (0 bila kalibrasi belum masuk akal).
int motor_approach_ms(const motor_calibration_t* cal);

// Menginisialisasi pin arah L298N dan kanal PWM, menghentikan kedua roda, dan
// mengatur arah hadap ke utara.
// @return ESP_OK jika berhasil.
esp_err_t motor_init(void);

// Mengatur kecepatan tiap roda.
// @param left kecepatan roda kiri, -255..255 (negatif = mundur).
// @param right kecepatan roda kanan, -255..255 (negatif = mundur).
void motor_set_speed(int left, int right);

// Berhenti segera (semua pin arah low + duty 0). Motor menjadi bebas, jadi
// robot masih meluncur sesaat; untuk berhenti presisi pakai motor_brake().
void motor_halt(void);

// Berhenti dengan rem dinamis: kedua terminal tiap motor dihubungkan sesaat
// (IN1=IN2=1, IN3=IN4=1, duty penuh) sehingga arus balik dari putaran roda
// meredam gerak. Dipakai sebelum berhenti di node dan di akhir putaran supaya
// robot tidak meluncur melewati titik yang dituju. Memblokir MOTOR_BRAKE_MS.
void motor_brake(void);

// @return arah hadap motor saat ini.
dir_t motor_get_heading(void);

// Memutar robot di tempat sampai sensor garis TENGAH melihat garis.
// Sebelum `blind` (sudut minimum) deteksi garis diabaikan supaya garis datang
// dan cabang di dekat node tidak menghentikan putaran terlalu dini. Sensor
// tengah dipakai karena busurnya (radius d_bfd dari poros) baru memotong garis
// keluar saat arah hadap sudah benar; sensor samping memotongnya lebih awal.
// Bila garis tidak ditemukan, robot terus berputar (diperlambat) sampai satu
// putaran penuh dan berhenti menghadap target.
// @return true bila garis ditemukan.
// Pemanggilan ini memblokir dan selalu memperbarui arah hadap internal.
bool motor_turn_to_heading(dir_t target_dir);

// Menghadapkan robot ke arah tujuan tanpa mencari garis, memakai laju putar
// terkalibrasi. Dipakai untuk reset admin dan fallback parkir di Home saat graf
// tidak punya edge utara (tidak ada garis yang bisa ditemukan). Memblokir.
void motor_face_heading(dir_t target_dir);

#endif
