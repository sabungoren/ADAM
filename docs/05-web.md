# 5. Web Interface & Interaction Strategy

*Bagian dari spesifikasi Project ADAM - indeks: [README.md](../README.md)*

Antarmuka web melayani pemanggilan dan visualisasi *real-time* melalui **HTTP**, **Server-Sent Events (SSE)**, dan **MQTT Bridge** yang dijalankan oleh satu **gateway** persisten.

## 5.1 Prinsip Arsitektur

* **Gateway adalah satu-satunya pemilik queue.** Browser tidak pernah mengirim MQTT dan tidak menyimpan queue sendiri.
* Browser hanya berkomunikasi melalui HTTP dan SSE ke gateway.
* Robot adalah eksekutor: ia hanya menerima satu job pada satu waktu dan tidak memiliki backlog target.
* Seluruh state operasional (queue, status robot, hasil request, log) disimpan di **SQLite** milik gateway.
* **Login hanya untuk admin.** Pengguna publik tidak memerlukan akun.
* Dalam topologi contoh, gateway dan broker MQTT berjalan pada satu host yang sama. Detail deployment ada di [Panduan deployment](10-deployment.md).

```text
[ Browser ]
    |
    | HTTPS + SSE
    v
[ reverse proxy TLS ]
    |
    v
[ gateway ]  (satu proses, satu instance)
    |-- static frontend
    |-- REST API
    |-- SSE /events
    |-- queue + dispatch
    |-- SQLite
    `-- MQTT client
          |
          | MQTT (WSS / localhost)
          v
     [ MQTT broker ]  <---- MQTT ---->  [ robot ADAM ]
          ^
          |
    GET /graph.bin (HTTP dari robot ke gateway, saat boot)
```

## 5.2 Halaman Antarmuka Web

1. **Halaman Quick-Call node (`/cmd/:nodeId`)**:
   * Dioptimalkan untuk **QR Code** yang ditempelkan langsung pada titik fisik/node (misalnya `/cmd/A`).
   * **1-Click Call Button** untuk memanggil robot ke lokasi node tersebut.
   * **Publik, tanpa login.** Dibatasi *rate limit* dan deduplikasi target.
   * Menampilkan posisi robot (`current` dan `next`), status, baterai, serta daftar queue aktif.
   * Jika target sudah ada di queue atau sedang dituju, tombol tidak menambah queue baru; UI menampilkan pesan seperti "lintasan ke node A sudah dijadwalkan".
   * Jika panggilan ditolak gateway (`maintenance`, `robot_offline`, `graph_update`, `bin_full`), tombol menampilkan pesan tanpa menambah queue. Untuk `bin_full`, UI menyebut tempat sampah penuh, menampilkan persentase dari `trash`, serta prosedur pemulihan: Robot menunggu di Home, wadah perlu dikosongkan, lalu admin melakukan reset.
   * **Pembatalan sendiri**: selama panggilan masih `queued`, UI menyediakan tombol batal (`DELETE /api/request/:id`, lihat [docs/06-protocol.md](06-protocol.md)) yang memperbarui queue melalui `queue_update` + `call_result`. Panggilan yang sudah `dispatched`/`serving` tidak dapat dibatalkan oleh pengguna.

2. **Halaman Visualisasi peta dan graf (`/map` atau `/viewer`)**:
   * Menampilkan denah graf secara visual dari `GET /api/graph`.
   * Mode **Read-Only** untuk publik.
   * Marker posisi robot *real-time*, arah menuju `next_node`, dan persentase baterai.
   * **Klik Interaktif**: pemilihan node pada canvas memicu panggilan ke node tersebut (mengikuti aturan deduplikasi).

3. **Halaman Admin (`/admin`)**:
   * Wajib login admin.
   * Editor graf, status versi graf gateway dan robot, riwayat versi, rollback, mode maintenance, admin reset, manajemen queue, dan riwayat log.
   * Tombol admin reset aktif hanya saat Robot tidak melayani (`IDLE`/`ERROR`; `409 robot_busy` saat `MOVING`/`DWELL`). Setelah tombol digunakan, UI memantau perubahan retained `status`/`current_pos` dan menampilkan status `resetting` sampai konfirmasi (`status = IDLE` dengan `current_pos = [A][0]`) tiba atau timeout.
   * Editor memuat graf aktif dari `GET /api/graph` dan menyimpan melalui `POST /save` dalam bentuk JSON `{ nodes, edges }`.
   * Menyimpan graf tidak langsung mengubah robot. Gateway menahan dispatch sampai robot reboot dan melaporkan `graph_version` yang sama.
   * Akun admin dibuat melalui CLI di server.

4. **Rate Limiting & Anti-Spam**:
   * Diterapkan di edge gateway pada `POST /api/call`.
   * **Cooldown Window** per IP/`client_id` (default: maksimum 1 request per 10 detik).
   * Deduplikasi target mencegah satu node memenuhi queue.
   * Kapasitas queue default 20 request; dapat dikonfigurasi.

## 5.3 Queue dan deduplikasi

* Gateway memegang queue; robot hanya memiliki **mailbox 1 slot**.
* Hanya satu request yang boleh *in-flight* pada satu waktu.
* Dispatch hanya dilakukan jika robot `online` dan heartbeat fresh (maksimal 30 detik), status retained `IDLE`, kapasitas sampah < 95%, tidak ada request aktif, maintenance nonaktif, dan `graph_version` robot sama dengan versi graf aktif.
* Jika versi graf belum cocok, `POST /api/call` ditolak `503 graph_update`; tidak ada request baru yang masuk queue. UI menampilkan status maintenance sampai robot reboot.
* Sebelum menyimpan graf, admin mengaktifkan maintenance melalui `POST /api/admin/maintenance`; ini menghentikan panggilan baru dan dispatch queue. `POST /save` ditolak `409` selama maintenance nonaktif, masih ada request aktif, atau queue masih berisi request - maintenance adalah prasyarat save.
* Request memiliki status: `queued`, `dispatched`, `serving`, `done`, `failed`, `cancelled`.
* **Kunci deduplikasi adalah target node**, bukan pengguna atau sesi.
  * Selama masih ada request aktif untuk node A (`queued`, `dispatched`, `serving`), atau robot sedang berada di node A dalam status `IDLE`/`DWELL` **dengan versi graf yang cocok**, panggilan baru ke node A tidak menambah queue.
  * Semua pemanggil mendapat `request_id` yang sama.
  * Setelah request `done`/`failed`/`cancelled` dan robot meninggalkan node, panggilan baru boleh masuk.
* Deduplikasi dicek **sebelum** kapasitas queue. Jika node A sudah ada, pemanggil mendapat status duplikat, bukan `429`.
* Detail status, response API, dan lifecycle ada di [docs/06-protocol.md](06-protocol.md).

## 5.4 Stream Real-Time via SSE (`GET /events`)

Gateway menjadi **MQTT-to-SSE Bridge**. Setiap klien yang terhubung menerima snapshot awal, lalu pembaruan berikut:

| Event | Data | Keterangan |
| :--- | :--- | :--- |
| `snapshot` | `{ pos, status, fresh, battery, trash, online, maintenance, graph: { gateway_version, robot_version, ready }, queue }` | Dikirim sekali saat koneksi SSE dibuka |
| `pos_update` | `{ current, next }` | `next = null`/`0` berarti Robot tidak sedang menuju node lain |
| `status_update` | `IDLE`, `MOVING`, `DWELL`, `ERROR` | Status operasional robot |
| `fresh_update` | `true`/`false` | `false` jika tidak ada heartbeat `online` selama 30 detik; dispatch dihentikan |
| `graph_update` | `{ gateway_version, robot_version, ready }` | `ready` = versi robot sama dengan versi gateway dan bukan `0`; client dapat memuat ulang `GET /api/graph` saat versi gateway berubah |
| `maintenance_update` | `true`/`false` | Mode maintenance aktif/nonaktif |
| `battery_update` | `0`-`100` | Persentase baterai |
| `trash_update` | `0`-`100` | Kapasitas tempat sampah terisi |
| `queue_update` | daftar request aktif dan menunggu | Termasuk status dan posisi |
| `call_result` | `{ request_id, status, message }` | Hasil request untuk pemanggil; daftar isi `message` di bawah tabel |
| `error_update` | `{ req_id, code }` | Alasan error robot (`adam/srv/error`): `NO_PATH`, `LINE_LOST`, `NODE_TIMEOUT`, `FETCH_FAILED`; `req_id = 0` untuk error global |
| `online_update` | `true`/`false` | Berdasarkan topik LWT `adam/srv/online` |

Isi `call_result.message` didefinisikan per kasus agar UI menampilkan teks yang konsisten:

| Kasus | `status` | `message` (contoh) |
| :--- | :--- | :--- |
| robot selesai dwell di target | `done` | "robot selesai di node C." |
| Dibatalkan pengguna (`DELETE /api/request/:id`) | `cancelled` | "Panggilan dibatalkan." |
| Dibatalkan admin / dibersihkan | `cancelled` | "Panggilan dibatalkan admin." |
| error `NO_PATH` | `failed` | "Tidak ada lintasan ke node tujuan; admin memeriksa graf dan posisi robot." |
| error `LINE_LOST` | `failed` | "robot kehilangan garis dan berhenti; admin mengangkut robot ke Home lalu mereset." |
| error `NODE_TIMEOUT` | `failed` | "robot gagal mencapai node berikutnya dalam batas waktu; admin memeriksa robot." |
| error `FETCH_FAILED` | `failed` | "robot gagal memuat graf; admin mereset atau me-reboot robot." |
| job deadline / lease habis | `failed` | "Robot tidak menyelesaikan panggilan dalam batas waktu." |
| `QUEUE_FULL`/`INVALID_TARGET` (ack ditolak) | `failed` | "Panggilan tidak dapat diproses robot; coba lagi." |

* `battery_update` hanya menjadi peringatan **Baterai rendah (<= 20%)** di UI. Ambang ditetapkan firmware; pengisian tetap menjadi tindakan admin.

* `status` retained adalah **last known status** untuk tampilan. Gateway baru menganggap robot fresh jika ada heartbeat `online` dalam 30 detik terakhir.
* Jika `fresh = false`, UI menampilkan indikator `stale`; Robot tidak boleh ditampilkan sebagai siap menerima job.
* Komentar heartbeat dikirim setiap 15 detik agar koneksi tidak diputus proxy.
* Klien menggunakan `EventSource` dengan reconnect otomatis.
* SSE adalah satu-satunya jalur *live update* dari gateway.
* SSE bersifat **read-only publik**. Aksi admin tetap melalui HTTP dengan sesi.

## 5.5 Autentikasi

* **Pengguna publik tidak perlu login.** `/cmd/:nodeId`, `POST /api/call`, `DELETE /api/request/:id` (pembatalan panggilan sendiri, selama masih `queued`), `/api/graph`, `/events`, `/graph.bin`, dan `/map` dapat diakses tanpa akun.
* **Hanya admin** yang memiliki akun.
* Akun admin dibuat dan di-reset melalui CLI di server.
* Sesi menggunakan cookie `HttpOnly`, `Secure`, `SameSite=Lax`, dengan token acak yang disimpan sebagai hash di SQLite.
* Endpoint `/api/admin/*` dan `POST /save` wajib sesi admin.
* Detail endpoint auth ada di [docs/06-protocol.md](06-protocol.md).

## 5.6 Deployment

Topologi contoh, prosedur deployment graf, dan opsi MQTT langsung dibahas di [Panduan deployment](10-deployment.md).
