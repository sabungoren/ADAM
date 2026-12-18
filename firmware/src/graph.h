#ifndef SRC_GRAPH_H
#define SRC_GRAPH_H

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// arah hadap robot; nilainya sesuai dengan bidang arah 2-bit pada byte edge (EDGE_DIR)
typedef enum {
    DIR_NORTH = 0b00,
    DIR_EAST = 0b01,
    DIR_SOUTH = 0b10,
    DIR_WEST = 0b11,
} dir_t;

// Satu byte edge: bobot di bit 2..7, arah di bit 0..1
#define MAX_EDGE_WEIGHT 0x3F // bobot 6 bit.
#define EDGE_ENCODE(weight, dir) ((((uint8_t)(weight) & MAX_EDGE_WEIGHT) << 2) | ((dir) & 0x03))
#define EDGE_WEIGHT(edge) (((edge) >> 2) & MAX_EDGE_WEIGHT)
#define EDGE_DIR(edge) ((edge) & 0x03)

#define NO_EDGE 0x00 // bobot tersandi 0 berarti tidak ada edge.

typedef uint16_t dist_t;
// Sentinel untuk "tidak terjangkau" pada Dijkstra. bobot edge 6-bit (1..63) dan
// lintasan terpendek mencakup paling banyak 25 edge, sehingga bobot lintasan terpanjang
// yang mungkin adalah 25 * 63 = 1575 dan tidak akan pernah mencapai sentinel ini.
#define DIST_INF UINT16_MAX

extern const char* STR_DIR[4];

// Label node adalah huruf tunggal, sehingga graf berukuran paling banyak 26 x 26
#define GRAPH_NODE_COUNT_MAX 26
#define GRAPH_SIZE (GRAPH_NODE_COUNT_MAX * GRAPH_NODE_COUNT_MAX)

// Matriks fallback untuk build pengembangan yang mengizinkan graf dummy.
extern const uint8_t dummy_graph[GRAPH_SIZE];

// Memasang matriks yang diunduh dari server.
// @param data byte edge sejumlah GRAPH_SIZE, urutan per baris.
// @param version versi matriks server, 0 adalah sentinel "belum siap".
// @return ESP_OK, atau ESP_ERR_INVALID_ARG jika matriks NULL atau versi 0.
esp_err_t graph_update(const uint8_t* data, uint32_t version);

// Mengambil matriks yang terpasang (bobot + arah).
// @param edges diisi dengan matriks saat tersedia.
// @return true jika matriks terpasang.
bool graph_get(const uint8_t** edges);

// @return versi matriks terpasang, 0 = graf belum siap (adam/srv/graph_version).
uint32_t graph_version(void);

// Mengembalikan matriks terpasang ke status "belum siap" (version 0). Digunakan saat
// reset admin gagal mengambil ulang graf, sehingga gerbang lokal (graph_get,
// graph_ready) melihat status yang sama dengan yang dilaporkan robot pada adam/srv/graph_version.
void graph_invalidate(void);

// Gerbang penerimaan job dan keputusan gateway untuk mengirim perintah.
// @return true jika matriks terpasang dengan versi != 0
bool graph_ready(void);

#endif
