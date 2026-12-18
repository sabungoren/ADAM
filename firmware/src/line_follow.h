#ifndef SRC_LINE_FOLLOW_H
#define SRC_LINE_FOLLOW_H

#include "sensors.h"
#include <stdbool.h>
#include <stdint.h>

// Konstanta PID line follower yang dipakai bersama oleh executor dan demo.
// Konvensi tanda: error positif = garis di sebelah kanan robot, steer positif =
// koreksi ke kanan (roda kiri lebih cepat).
// Kecepatan dasar default kedua roda saat mengikuti garis. Nilai aktif dapat
// diubah runtime lewat 'cal base' (mis. saat body berbeban lebih berat). Harus
// cukup di atas min duty agar roda yang diperlambat PID tetap berputar; dengan
// batas atas 255, selisih kemudi maksimum didapat saat base dan min berjarak
// cukup: base 235 - min 190 -> steer maks 45. Kp 45, Kd 18, loop 100 Hz.
// Catatan: di atas |steer| 20 roda luar sudah mentok 255, jadi diferensial
// tumbuh setengah laju untuk error besar (kompresi, bukan hilang).
#define LINE_PID_BASE_SPEED 235
#define LINE_PID_KP 45.0f
#define LINE_PID_KD 18.0f
#define LINE_PID_LOOP_MS 10

// Batas waktu garis hilang saat MOVING (ms).
#define LINE_LOST_MS 500

// Bit sensor tengah pada pola garis. Hanya sensor tengah yang menjadi acuan
// "garis masih di bawah robot"; sensor samping memberi arah koreksi, tetapi
// saat berbelok di node keduanya bisa menyapu garis cabang (noise) sehingga
// tidak boleh dipakai untuk menyimpulkan garis masih ada.
#define LINE_PATTERN_CENTER 0b010

// Timeout sensor tengah: garis masih dianggap ada sampai sensor tengah tidak
// melihat garis selama selang ini. Nilai ini juga yang memberi kelonggaran di
// ujung garis, sehingga robot masih sempat menunggu penanda node dan
// menjalankan approach sebelum LINE_LOST (total toleransi
// LINE_CENTER_LOST_MS + LINE_LOST_MS).
#define LINE_CENTER_LOST_MS 200

// Jendela buta setelah berputar di node (ms). Putaran sudah closed-loop dan
// berhenti tepat saat sensor tengah melihat garis, jadi jendela ini hanya perlu
// menutup satu-dua sampel peralihan; jangan menahan kemudi lurus terlalu lama.
#define LINE_TURN_GRACE_MS 100

// Duty pivot saat garis hanya terlihat sensor samping. Diferensial PID dibatasi
// LINE_PID_BASE_SPEED - MOTOR_MIN_DUTY (hanya +/-45), tidak cukup untuk
// mengoreksi sudut besar sebelum garis keluar dari pandangan. Pivot di tempat
// (satu roda mundur) mengoreksi arah jauh lebih cepat.
#define LINE_PIVOT_DUTY 225

// State line follower: error PID sebelumnya, waktu garis mulai hilang, waktu
// sensor tengah mulai tidak melihat garis, dan akhir jendela buta setelah belok.
typedef struct {
    float last_error;
    int64_t lost_since_ms;
    int64_t center_blank_since_ms;
    int64_t blind_until_ms;
    int last_pattern; // pola terakhir yang sudah dicatat, untuk jejak diagnosis.
} line_follower_t;

// Reset state sebelum lintasan baru dimulai.
void line_follower_reset(line_follower_t* follower);

// Buka jendela buta selama LINE_TURN_GRACE_MS sejak `now`, dipanggil sesudah
// robot selesai berputar di node.
void line_follower_arm_blind(line_follower_t* follower, int64_t now);

// True bila masih di dalam jendela buta setelah belok.
bool line_follower_is_blind(const line_follower_t* follower, int64_t now);

// Ubah tuning duty line follower saat runtime (mis. body lebih berat).
// base = duty kedua roda saat lurus, min = batas bawah roda yang diperlambat PID.
// Selisih base - min adalah batas kemudi; jaga jaraknya cukup agar koreksi tidak
// habis hanya untuk mengalahkan gesekan.
// @return false bila base di luar 1..MOTOR_SPEED_MAX atau min >= base.
bool line_follower_set_tuning(int base_duty, int min_duty);

// Salin tuning duty aktif. Parameter boleh NULL bila tidak diperlukan.
void line_follower_get_tuning(int* base_duty, int* min_duty);

// Kembalikan tuning duty ke LINE_PID_BASE_SPEED dan MOTOR_MIN_DUTY.
void line_follower_reset_tuning(void);

// Ringkasan pola dari sensors_read_line().
// @return mask 3-bit: bit0 = L (kiri), bit1 = C (tengah), bit2 = R (kanan),
//         dicetak di log sebagai 0bLCR.
int line_pattern(const int line[SENSORS_LINE_COUNT]);

// Perbarui status "garis masih ada" berbasis sensor tengah + timeout.
// Harus dipanggil tepat satu kali per siklus kontrol.
// @param pattern mask 3-bit hasil sensors_read_line().
// @return true bila garis masih dianggap ada.
bool line_follower_line_present(line_follower_t* follower, int pattern, int64_t now);

// Kemudi dinonaktifkan: kedua roda duty dasar dan error terakhir dinolkan.
// Dipakai selama approach node, ketika sensor samping melihat garis cabang dan
// tidak boleh mengoreksi arah.
void line_follower_hold(line_follower_t* follower, int* left_duty, int* right_duty);

// Satu langkah kontrol PID diferensial.
// @param left_duty diisi duty roda kiri.
// @param right_duty diisi duty roda kanan.
void line_follower_step(line_follower_t* follower, const int line[SENSORS_LINE_COUNT], int* left_duty, int* right_duty);

// Perbarui pelacak garis hilang.
// @param line_present hasil line_follower_line_present() siklus ini.
// @return true jika garis sudah hilang melewati limit_ms.
bool line_follower_line_lost(line_follower_t* follower, bool line_present, int64_t now, int64_t limit_ms);

// Batas LINE_LOST efektif. Jendela approach menambah kelonggaran agar approach
// tidak berubah menjadi error garis hilang.
static inline int64_t line_lost_limit_ms(bool approaching, int approach_ms) {
    return LINE_LOST_MS + (approaching ? approach_ms : 0);
}

#endif
