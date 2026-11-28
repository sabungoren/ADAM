#ifndef SRC_MQTT_H
#define SRC_MQTT_H

#include "esp_err.h"
#include "protocol.h"
#include <stdbool.h>
#include <stdint.h>

// Topik server -> robot.
#define MQTT_MOVE_TOPIC "srv/adam/moveto"
#define MQTT_RESET_TOPIC "srv/adam/reset"

// Topik robot -> server, semua QoS 1. Telemetri status dipertahankan (retain), ack/error
// tidak.
#define MQTT_ACK_TOPIC "adam/srv/ack"
#define MQTT_CURRENT_POS_TOPIC "adam/srv/current_pos"     // [current:1][next:1], next = 0
#define MQTT_STATUS_TOPIC "adam/srv/status"               // 1 byte adam_status_t
#define MQTT_BATTERY_TOPIC "adam/srv/battery"             // 1 byte, 0..100
#define MQTT_TRASH_TOPIC "adam/srv/trash"                 // 1 byte, 0..100 (100 = penuh)
#define MQTT_ERROR_TOPIC "adam/srv/error"                 // [req_id:2][code:1], tanpa retain
#define MQTT_GRAPH_VERSION_TOPIC "adam/srv/graph_version" // [version:4] little-endian, dipertahankan
#define MQTT_ONLINE_TOPIC "adam/srv/online"               // 0x00/0x01, dipertahankan, LWT 0x00

// Memulai klien MQTT dan tugas pembantunya (validasi, telemetri); menunggu
// pengambilan boot selesai terlebih dahulu.
// @return ESP_OK jika berhasil.
esp_err_t mqtt_app_start(void);

// Mempublikasikan payload mentah.
// @param topic string topik lengkap.
// @param data byte payload.
// @param len panjang payload dalam byte.
// @param qos level QoS, 0..2.
// @param retain true untuk menyimpan pesan sebagai nilai terakhir yang diketahui.
void mqtt_publish(const char* topic, const char* data, int len, int qos, int retain);

// Mempublikasikan payload 1 byte (battery, trash, status, heartbeat online).
// @param topic string topik lengkap.
// @param data nilai byte yang dipublikasikan.
// @param qos level QoS, 0..2.
// @param retain true untuk menyimpan pesan sebagai nilai terakhir yang diketahui.
void mqtt_publish_u8(const char* topic, uint8_t data, int qos, int retain);

// Mempublikasikan versi graf terpasang (adam/srv/graph_version, retain).
// @param version versi yang dipublikasikan, 0 = belum siap.
void mqtt_publish_graph_version(uint32_t version);

// Mengambil perintah berikutnya (move), memblokir, dipanggil oleh Route Finder.
// @param job job yang diambil, valid hanya saat true dikembalikan.
// @return true jika job berhasil diambil.
bool mqtt_get_job_blocked(adam_job_t* job);

// Mengosongkan queue perintah (dipanggil saat pemulihan error).
void mqtt_flush_jobs(void);

// Membuat job parkir otomatis internal ke Home 'A' saat level sampah
// mencapai ambang penuh. job internal: tidak ada ack yang dikirim untuknya
// dan executor melewati dwell di Home (lihat adam_job_t.internal di protocol.h).
// Dapat dipanggil dari tugas mana pun; request diabaikan saat kotak surat belum siap.
void mqtt_enqueue_internal_home(void);

#endif
