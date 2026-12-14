#ifndef SRC_NODE_DETECTOR_H
#define SRC_NODE_DETECTOR_H

#include <stdbool.h>
#include <stdint.h>

// Jadwal sampling penanda warna. Satu pembacaan TCS3200 memblokir loop
// kontrol, jadi sampel diambil berkala. 10 ms = satu siklus LINE_PID_LOOP_MS,
// sehingga debounce NODE_MARKER_RUNS selesai dalam ~20 ms dan jarak tempuh
// setelah deteksi tidak bergantung pada fase jadwal sampling.
#define NODE_MARKER_SAMPLE_MS 10
// Jumlah sampel penanda warna berturut-turut sebelum penanda dianggap ada.
#define NODE_MARKER_RUNS 2
// Jumlah sampel "tidak ada penanda" berturut-turut sebelum penanda dianggap
// hilang. Dibuat sama dengan NODE_MARKER_RUNS agar tepi masuk dan keluar
// tertunda sama besar, sehingga durasi transit (t_exit - t_enter) tidak bias.
#define NODE_MARKER_CLEAR_RUNS 2
// Penanda harus benar-benar hilang selama ini sebelum latch node keberangkatan
// dibuka. Mencegah satu-dua sampel kosong saat pivot membuka latch dan memicu
// kedatangan palsu di node yang sama.
#define NODE_MARKER_CLEAR_HOLD_MS 150

// Detektor kedatangan node: color marker TCS3200 adalah satu-satunya pemicu,
// ditambah latch anti-kedatangan-palsu dan jendela approach sebelum berhenti.
// Pola sensor garis tidak memicu deteksi dan tidak memengaruhi approach.
typedef struct {
    int marker_streak;
    int clear_streak;
    bool marker_present;
    bool wait_clear;
    bool approaching;
    int64_t approach_until_ms;
    int64_t next_marker_sample_ms;
    int64_t t_enter_ms;     // waktu transisi terdeteksi (debounced), -1 = belum.
    int64_t t_exit_ms;      // waktu transisi hilang (debounced), -1 = belum.
    int64_t clear_since_ms; // awal rentetan "tidak ada penanda", -1 = tidak ada.
} node_detector_t;

// Reset penuh: dipakai saat boot, reset admin, atau awal lintasan baru.
// wait_clear aktif sehingga penanda yang masih di bawah robot (node
// keberangkatan) tidak langsung dilaporkan sebagai kedatangan.
void node_detector_reset(node_detector_t* det);

// Batalkan jendela approach tanpa mengubah latch penanda.
void node_detector_cancel_approach(node_detector_t* det);

// True jika sudah waktunya membaca sensor penanda warna.
bool node_detector_marker_due(const node_detector_t* det, int64_t now);

// Catat satu sampel penanda dan jadwalkan sampel berikutnya.
// Sampel "penanda hilang" membuka latch wait_clear: node berikutnya baru boleh
// dilaporkan setelah penanda keberangkatan terlihat meninggalkan sensor.
void node_detector_marker_sample(node_detector_t* det, bool present, int64_t now);

// Durasi transit marker terakhir (t_exit - t_enter) dalam ms; 0 bila belum ada
// pasangan masuk/keluar yang lengkap.
int64_t node_detector_transit_ms(const node_detector_t* det);

// Evaluasi satu loop line follower.
// @param pattern mask 3-bit hasil pembacaan tiga sensor garis. Tidak lagi
//        memengaruhi keputusan (deteksi hanya lewat penanda warna); disediakan
//        untuk pemanggil yang sama dan logika garis lain di masa depan.
// @param now waktu sekarang dalam ms.
// @param approach_ms durasi maju setelah penanda terdeteksi sampai poros roda
//        berada di pusat node (dihitung dari jarak/kecepatan, bukan tetap).
// @return true saat node dianggap tercapai dan robot harus berhenti.
bool node_detector_update(node_detector_t* det, int pattern, int64_t now, int approach_ms);

#endif
