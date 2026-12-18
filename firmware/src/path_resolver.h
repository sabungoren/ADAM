#ifndef SRC_PATH_RESOLVER_H
#define SRC_PATH_RESOLVER_H

#include "esp_err.h"
#include "graph.h"
#include "protocol.h"
#include <stdbool.h>
#include <stddef.h>

// Jumlah node maksimum per path navigasi: graph menampung paling banyak 26 label 'A'..'Z';
// graph yang lebih besar ditolak oleh Route Finder.
#define NAV_MAX_NODES GRAPH_NODE_COUNT_MAX

// Satu lintasan siap dieksekusi: indeks node ('A' = 0), panjangnya, dan job
// yang terkait (reset admin juga diterima saat status ERROR).
typedef struct {
    adam_job_t job;
    size_t path[NAV_MAX_NODES];
    size_t len;
} nav_path_t;

// Memulai tugas Route Finder (Task Route Finder).
// @return ESP_OK jika berhasil.
esp_err_t path_resolver_init(void);

// Mengambil lintasan berikutnya dari queue tanpa memblokir (Task Executor).
// @param out path yang diambil, valid hanya saat true dikembalikan.
// @return true jika path berhasil diambil.
bool path_resolver_get_nav(nav_path_t* out);

// Task Executor melaporkan kedatangan nyata pada node (posisi aktual
// yang digunakan untuk perhitungan Dijkstra berikutnya).
// @param node indeks node yang terkonfirmasi (0 = 'A').
void path_resolver_set_current(size_t node);

// @return node terkonfirmasi saat ini (0 = 'A').
size_t path_resolver_current(void);

// Mengosongkan queue path (dipanggil oleh Task Executor saat LINE_LOST).
void path_resolver_flush_paths(void);

#endif
