#ifndef SRC_EXECUTOR_H
#define SRC_EXECUTOR_H

#include "esp_err.h"
#include "protocol.h"
#include <stdbool.h>
#include <stddef.h>

// Membuat mutex publikasi telemetri dan memulai Task Executor.
// @return ESP_OK jika berhasil.
esp_err_t executor_init(void);

// @return status robot saat ini (kode status yang dipublikasikan melalui protokol)
adam_status_t executor_status(void);

// Mempublikasikan snapshot status dan [current][next] yang dipertahankan. Dipanggil dari
// handler koneksi MQTT sebelum online = 1: saat boot snapshot adalah IDLE + [A][0],
// saat koneksi ulang snapshot adalah status terkini termasuk edge aktif selama MOVING.
void executor_publish_telemetry(void);

// Masuk ke ERROR (LINE_LOST / NODE_TIMEOUT / NO_PATH): publikasikan [req_id:2][code:1]
// + current_pos + status, menghentikan motor, menutup tutup, mengosongkan semua queue.
// @param req_id job yang gagal, 0 untuk error tanpa request.
// @param reason kode error yang dipublikasikan.
void executor_set_error(uint16_t req_id, adam_error_t reason);

// Reset admin: hanya menaikkan flag yang dikonsumsi loop executor
// saat robot tidak sedang melayani (IDLE atau ERROR); saat MOVING/DWELL flag
// diabaikan tanpa respons (gateway seharusnya sudah menolak dengan 409).
// Executor adalah satu-satunya penulis status navigasi, sehingga tugas MQTT
// tidak pernah mengubahnya secara langsung.
void executor_request_reset(void);

#ifdef ADAM_SENSOR_MOCK
// Dukungan mock sensor (sensors.c): edge yang sedang dilalui, sehingga
// mock dapat menurunkan garis simulasi dari graf yang sebenarnya, bukan dari timer buta.
// @param from node awal edge, diisi oleh fungsi ini.
// @param to node tujuan edge, diisi oleh fungsi ini.
// @return true saat executor sedang MOVING.
bool executor_active_edge(size_t* from, size_t* to);
#endif

#endif
