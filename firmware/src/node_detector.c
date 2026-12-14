#include "node_detector.h"

#include "esp_log.h"
#include <stdint.h>

static const char* TAG = "node";

void node_detector_reset(node_detector_t* det) {
    det->marker_streak = 0;
    det->clear_streak = 0;
    det->marker_present = false;
    det->wait_clear = true;
    det->approaching = false;
    det->approach_until_ms = 0;
    det->next_marker_sample_ms = 0;
    det->t_enter_ms = -1;
    det->t_exit_ms = -1;
    det->clear_since_ms = -1;
}

void node_detector_cancel_approach(node_detector_t* det) {
    det->approaching = false;
    det->approach_until_ms = 0;
}

bool node_detector_marker_due(const node_detector_t* det, int64_t now) {
    return now >= det->next_marker_sample_ms;
}

void node_detector_marker_sample(node_detector_t* det, bool present, int64_t now) {
    det->next_marker_sample_ms = now + NODE_MARKER_SAMPLE_MS;

    if (present) {
        det->clear_streak = 0;
        det->clear_since_ms = -1;
        if (det->marker_streak < NODE_MARKER_RUNS) {
            det->marker_streak++;
        }
        if (!det->marker_present && det->marker_streak >= NODE_MARKER_RUNS) {
            det->marker_present = true;
            det->t_enter_ms = now;
            det->t_exit_ms = -1;
            ESP_LOGI(TAG, "marker enter");
        }
        return;
    }

    // Tidak ada penanda.
    det->marker_streak = 0;
    if (det->marker_present) {
        if (det->clear_streak < NODE_MARKER_CLEAR_RUNS) {
            det->clear_streak++;
        }
        if (det->clear_streak >= NODE_MARKER_CLEAR_RUNS) {
            det->marker_present = false;
            det->t_exit_ms = now;
            det->clear_since_ms = now;
            ESP_LOGI(TAG, "marker exit, transit %lld ms", (long long)node_detector_transit_ms(det));
        }
        return;
    }

    // Sudah tidak ada penanda: buka latch hanya setelah hilang cukup lama.
    if (det->clear_since_ms < 0) {
        det->clear_since_ms = now;
    }
    if (det->wait_clear && now - det->clear_since_ms >= NODE_MARKER_CLEAR_HOLD_MS) {
        det->wait_clear = false;
        ESP_LOGI(TAG, "marker clear: latch node keberangkatan dibuka");
    }
}

int64_t node_detector_transit_ms(const node_detector_t* det) {
    if (det->t_enter_ms < 0 || det->t_exit_ms < 0 || det->t_exit_ms < det->t_enter_ms) {
        return 0;
    }
    return det->t_exit_ms - det->t_enter_ms;
}

bool node_detector_update(node_detector_t* det, int pattern, int64_t now, int approach_ms) {
    // `pattern` sengaja tidak memengaruhi keputusan: di ujung garis maupun di
    // node belok, sensor tengah memang kehilangan garis, dan penanda warna
    // sudah cukup untuk menyatakan node tiba. Parameter dipertahankan agar
    // pemanggil tetap sama dan siap dipakai logika garis lain di kemudian hari.
    (void)pattern;

    // Jendela approach sudah berjalan: kedatangan ditentukan oleh jarak, bukan
    // oleh penanda yang masih terlihat. Penanda hanya ~L_eff panjangnya, jadi ia
    // sudah lewat jauh sebelum poros roda sampai di pusat node. Menunggu
    // `marker_present` di sini membuat node tidak pernah dilaporkan.
    if (det->approaching) {
        return now >= det->approach_until_ms;
    }

    // Masih di atas penanda node keberangkatan: jangan laporkan kedatangan.
    if (det->wait_clear) {
        return false;
    }

    if (!det->marker_present) {
        return false;
    }

    // Penanda dibaca di posisi sensor warna, sedangkan poros roda masih di
    // belakangnya. Maju dulu sejauh jarak approach sebelum berhenti.
    if (approach_ms > 0) {
        det->approaching = true;
        det->approach_until_ms = now + approach_ms;
        return false;
    }
    return true;
}
