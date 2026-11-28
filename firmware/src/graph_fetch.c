#include "graph_fetch.h"
#include "esp_bit_defs.h"
#include "esp_check.h"
#include "esp_err.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/idf_additions.h"
#include "freertos/projdefs.h"
#include "freertos/task.h"
#include "graph.h"
#include "mqtt.h"
#include "nvs.h"
#include "portmacro.h"
#include "sdkconfig.h"
#include "wifi.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
#    include "esp_crt_bundle.h"
#endif

#define FETCH_RETRY_COUNT 3
#define FETCH_RETRY_DELAY_MS 2000 // Jeda antar percobaan.
#define FETCH_WIFI_WAIT_MS 30000  // Batas tunggu IP sebelum pengambilan boot dinyatakan gagal.
#define FETCH_SUCCESS_BIT BIT0
#define FETCH_ERROR_BIT BIT1

static const char* TAG = "graph_fetch";

static int s_header_version;

static EventGroupHandle_t s_fetch_events;

bool graph_fetch_success(void) {
    // Grup dibuat di graph_fetch_init() sebelum pemanggil mana pun berjalan;
    // handle NULL di sini berarti pengambilan boot tidak pernah dimulai.
    if (s_fetch_events == NULL) {
        return false;
    }
    EventBits_t bits =
        xEventGroupWaitBits(s_fetch_events, FETCH_SUCCESS_BIT | FETCH_ERROR_BIT, pdFALSE, pdFALSE, portMAX_DELAY);
    return (bits & FETCH_SUCCESS_BIT) != 0;
}

static esp_err_t http_event_handler(esp_http_client_event_t* evt) {
    // gateway mengirim versi graph sebagai header HTTP, bukan di body.
    if (evt->event_id == HTTP_EVENT_ON_HEADER) {
        if (strcasecmp(evt->header_key, "X-Graph-Version") == 0) {
            s_header_version = atoi(evt->header_value);
        }
    }
    return ESP_OK;
}

static esp_err_t fetch_graph(void) {
    nvs_handle_t nvs_handle;
    // Pembukaan dapat gagal (namespace belum diprovisi), sehingga tidak boleh melompat ke
    // label close dengan handle yang tidak valid.
    esp_err_t ret = nvs_open("server", NVS_READONLY, &nvs_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "Failed to open NVS namespace server: %s", esp_err_to_name(ret));
        return ret;
    }

    size_t required_size;
    char server_url[256];
    ESP_GOTO_ON_ERROR(nvs_get_str(nvs_handle, "server.url", NULL, &required_size), nvs_close_on_error, TAG,
                      "Failed to get NVS required size for %s", "server.url");
    ESP_GOTO_ON_ERROR(nvs_get_str(nvs_handle, "server.url", server_url, &required_size), nvs_close_on_error, TAG,
                      "Failed to get %s from NVS", "server.url");

    nvs_close(nvs_handle);

    const char* path = "/graph.bin";

    // Gabungkan URL + path pada buffer yang sama. '/' di akhir akan menghasilkan "//graph.bin".
    size_t url_len = strlen(server_url);
    if (url_len > 0 && server_url[url_len - 1] == '/') {
        url_len--;
    }
    if (url_len + strlen(path) >= sizeof(server_url)) {
        ESP_LOGE(TAG, "gateway URL too long (%u bytes)", (unsigned)url_len);
        return ESP_ERR_NVS_INVALID_LENGTH;
    }
    memcpy(server_url + url_len, path, strlen(path) + 1);

    esp_http_client_config_t config = {
        .url = server_url,
        .timeout_ms = 5000,
        .event_handler = http_event_handler,
#if CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
        .crt_bundle_attach = esp_crt_bundle_attach,
#endif
    };

    esp_http_client_handle_t client = esp_http_client_init(&config);
    if (client == NULL) {
        ESP_LOGE(TAG, "Client init failed");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err;

    s_header_version = -1; // Penanda awal: header X-Graph-Version belum diterima.

    // ESP_RETURN_ON_ERROR akan melewati esp_http_client_cleanup dan membocorkan client.
    err = esp_http_client_set_method(client, HTTP_METHOD_GET);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Set method GET failed: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return err;
    }

    err = esp_http_client_open(client, 0);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Open failed: %s", esp_err_to_name(err));
        esp_http_client_cleanup(client);
        return err;
    }

    if (esp_http_client_fetch_headers(client) < 0) {
        ESP_LOGE(TAG, "Fetch headers failed");
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        // Catatan: err masih bernilai ESP_OK dari set_method di sini; mengembalikannya
        // secara diam-diam akan memberitahu pemanggil bahwa percobaan berhasil.
        return ESP_FAIL;
    }

    int version = s_header_version;
    int64_t len = esp_http_client_get_content_length(client);
    int status = esp_http_client_get_status_code(client);

    // Pemeriksaan framing: HTTP 200, X-Graph-Version bukan 0, dan isi n*n byte.
    if (status != 200 || version <= 0 || len != (int64_t)(GRAPH_SIZE)) {
        ESP_LOGE(TAG, "Invalid response: status=%d v=%d len=%lld", status, version, (long long)len);
        esp_http_client_close(client);
        esp_http_client_cleanup(client);
        return ESP_ERR_INVALID_RESPONSE;
    }

    uint8_t buf[GRAPH_SIZE];

    int total = 0;
    int read_len;
    while (total < (int)len && (read_len = esp_http_client_read(client, (char*)(buf + total), (int)len - total)) > 0) {
        total += read_len;
        taskYIELD(); // Memberi jatah CPU pada IDLE0 selama pembacaan beruntun.
    }
    esp_http_client_close(client);
    esp_http_client_cleanup(client);

    // Body yang tidak lengkap tidak boleh memasang matriks yang terisi setengah.
    if (total != (int)len) {
        ESP_LOGE(TAG, "Partial read: %d / %lld", total, (long long)len);
        return ESP_ERR_HTTP_INCOMPLETE_DATA;
    }

    err = graph_update(buf, (uint32_t)version);

    if (err != ESP_OK) {
        ESP_LOGE(TAG, "graph update failed: %s", esp_err_to_name(err));
        return err;
    }

    ESP_LOGI(TAG, "graph v%d installed: %lld bytes", version, (long long)len);
    return ESP_OK;

nvs_close_on_error:
    nvs_close(nvs_handle);
    return ret;
}

// Hanya dipanggil dari graph_fetch_task(): handshake TLS membutuhkan ~8 KB, sehingga
// ini tidak boleh berjalan di stack pemanggil (lihat graph_fetch_start_task()).
static bool graph_fetch_once(void) {
    // Jangan menyentuh soket sebelum WiFi memiliki IP. Batasi penantian ini agar
    // pemanggil dapat menetapkan status ERROR saat AP tidak pernah terhubung.
    if (!wifi_wait_connected(FETCH_WIFI_WAIT_MS)) {
        ESP_LOGE(TAG, "WiFi did not obtain an IP within %d ms; fetch failed", FETCH_WIFI_WAIT_MS);
#ifdef ADAM_GRAPH_FALLBACK_DUMMY
        ESP_LOGW(TAG, "DEV: no WiFi, falling back to the graf dummy");
        if (s_fetch_events != NULL && graph_update(dummy_graph, 1) == ESP_OK) {
            xEventGroupSetBits(s_fetch_events, FETCH_SUCCESS_BIT);
            return true;
        }
#endif
        if (s_fetch_events != NULL) {
            xEventGroupSetBits(s_fetch_events, FETCH_ERROR_BIT);
        }
        return false;
    }

    for (int attempt = 1; attempt <= FETCH_RETRY_COUNT; attempt++) {
        if (fetch_graph() == ESP_OK) {
            if (s_fetch_events != NULL) {
                xEventGroupSetBits(s_fetch_events, FETCH_SUCCESS_BIT);
            }
            return true;
        }
        ESP_LOGW(TAG, "Attempt %d/%d failed", attempt, FETCH_RETRY_COUNT);
        if (attempt < FETCH_RETRY_COUNT) {
            vTaskDelay((TickType_t)pdMS_TO_TICKS(FETCH_RETRY_DELAY_MS));
        }
    }

#ifdef ADAM_GRAPH_FALLBACK_DUMMY
    if (graph_update(dummy_graph, 1) == ESP_OK) {
        ESP_LOGW(TAG, "DEV: fetch failed, installed graf dummy v1");
        if (s_fetch_events != NULL) {
            xEventGroupSetBits(s_fetch_events, FETCH_SUCCESS_BIT);
        }
        return true;
    }
#endif
    // graph_versi tetap 0, tidak ada percobaan ulang sampai reset admin atau reboot.
    if (s_fetch_events != NULL) {
        xEventGroupSetBits(s_fetch_events, FETCH_ERROR_BIT);
    }
    return false;
}

// Task Fetch: prioritas rendah (1), core 0. Berjalan sekali saat boot lalu
// menghapus dirinya sendiri, sehingga tidak ada tugas idle yang tertinggal.
static void graph_fetch_task(void* pvParameters) {
    graph_fetch_once();

    // Satu kali jalan: pengambilan selesai (berhasil atau percobaan habis), bebaskan stack.
    vTaskDelete(NULL);
}

// 8192: esp_http_client + handshake TLS membutuhkan sekitar sebesar itu - jauh lebih
// besar dari CONFIG_ESP_MAIN_TASK_STACK_SIZE (3584) atau 4096 milik Task Executor,
// sehingga digunakan tugas khusus. Event group dibuat di sini, bukan di dalam tugas:
// executor dan MQTT sudah membaca status pengambilan sebelum tugas ini mendapat
// jatah CPU pertamanya.
static esp_err_t graph_fetch_start_task(void) {
    if (s_fetch_events == NULL) {
        s_fetch_events = xEventGroupCreate();
        if (s_fetch_events == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }

    // Dibersihkan sebelum tugas dimulai, agar graph_fetch_success() yang menunggu
    // hasil berikutnya tidak pernah membaca hasil pengambilan sebelumnya.
    xEventGroupClearBits(s_fetch_events, FETCH_SUCCESS_BIT | FETCH_ERROR_BIT);

    if (xTaskCreatePinnedToCore(graph_fetch_task, "Task Fetch", 8192, NULL, 1, NULL, 0) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

esp_err_t graph_fetch_init(void) {
    return graph_fetch_start_task();
}

bool graph_fetch_rerun(void) {
    if (graph_fetch_start_task() != ESP_OK) {
        return false;
    }
    bool ok = graph_fetch_success();
    // Reset mempublikasikan versi 0 sebelum pengambilan; laporkan apa yang benar-benar
    // terpasang (pengambilan gagal tetap 0). Saat boot klien belum ada, sehingga handler
    // koneksi yang mempublikasikan.
    if (ok) {
        mqtt_publish_graph_version(graph_version());
    }
    return ok;
}
