# 7. Arsitektur Firmware (FreeRTOS) & Penanganan error

*Bagian dari spesifikasi Project ADAM - indeks: [README.md](../README.md)*

Firmware dijalankan menggunakan Sistem Operasi Real-Time (**FreeRTOS**) pada mikrokontroler multi-core (misalnya ESP32). Robot adalah **eksekutor** dengan satu mailbox job; queue target sepenuhnya dimiliki gateway.

```text
[ gateway queue ] --moveto(req_id,node)--> [ Task MQTT ]
                                                |
                                                | mailbox 1 slot
                                                v
                                       [ Task Route Finder ]
                                                |
                                                | path array
                                                v
                                        [ Task Executor ] --current_pos/status/ack/error--> [ MQTT ]
                                                |
                                                v
                                          [ RAM graph ]

[ Task Fetch ] --GET /graph.bin (boot / admin reset)--> [ gateway ]
```

## 7.1 Alokasi Task & Prioritas

| Task Name | Prioritas | Core Allocation | Fungsi |
| :--- | :--- | :--- | :--- |
| **`Task Executor`** | **High (3)** | Core 1 | PID line follower (100 Hz), sensor garis/warna, kontrol motor, dwell timer dengan sensor IR tangan, update `current_pos`, dan transisi `IDLE`/`DWELL`/`ERROR`. |
| **`Task Route Finder`** | Medium (2) | Core 0 | Menjalankan Dijkstra **saat job dieksekusi**, bukan saat perintah diterima. Tidak memiliki backlog path. |
| **`Task MQTT`** | Medium (2) | Tidak dipin (esp-mqtt) | Koneksi WSS, QoS 1, **clean sesi true**, keepalive 30 detik, LWT, validasi `moveto`, `ack`, deduplikasi `(req_id, node)`, dan publish telemetri. |
| **`Task Fetch`** | Low (1) | Core 0 | Mengambil `GET /graph.bin` **saat boot atau saat admin reset**, memvalidasi framing (HTTP 200, `X-Graph-Version` bukan `0`, body 676 byte, header & body dari snapshot yang sama), lalu menyalin ke buffer tetap 26 x 26. Maksimal 3 percobaan dengan jeda 2 detik; jika gagal, mem-publish `error(req_id = 0, FETCH_FAILED)` dan `status = ERROR`, tidak retry otomatis (reset atau reboot mengulang fetch, bagian 7.3.2). Tidak ada refresh runtime. |

## 7.2 Alur Normal

1. **Boot**
   * **Prasyarat operasional**: robot dinyalakan di posisi `A` (home) menghadap Utara - ini tanggung jawab admin, bukan kemampuan firmware (lihat [Panduan navigasi](03-navigation.md) bagian 3.1).
   * Firmware menginisialisasi NVS, network stack, dan hardware (motor, sensor, servo), lalu menjalankan `wifi_init_sta()` yang menunggu sampai STA mendapat IP atau batas waktu tercapai.
   * `Task Fetch` mulai berjalan setelah `wifi_init_sta()` selesai. `mqtt_app_start()` menunggu fetch selesai (`graph_fetch_success()`) sebelum client MQTT connect, sehingga `graph_version` sudah final saat `online = 1`.
   * Saat connect, Robot mem-publish `graph_version` (versi hasil fetch, atau `0` bila fetch gagal), lalu snapshot telemetri `current_pos = [A][0]` + `status = IDLE`, lalu `online = 1` (heartbeat 10 detik), lalu `battery` dan `trash`. Retained sesi sebelumnya (misalnya `MOVING` + `[B][C]`) tidak pernah terlihat saat boot.
   * Jika ketiga percobaan fetch gagal, robot segera mem-publish `error(req_id = 0, FETCH_FAILED)` dan `status = ERROR`; `graph_version` tetap `0` dan tidak ada retry otomatis (reset atau reboot mengulang fetch, bagian 7.3.2).

2. **Menerima `moveto`**
   * `Task MQTT` hanya menerima jika status `IDLE`, mailbox kosong, graf sudah siap, dan kapasitas sampah di bawah ambang penuh.
   * Pasangan `(req_id, node)` diperiksa di cache deduplikasi. Pasangan **hanya disimpan saat `ack ACCEPTED`** - `ack` non-`ACCEPTED` (ditolak) tidak masuk cache, sehingga retry setelah kondisi membaik tetap diproses sebagai job baru. Jika pasangan sudah pernah **diterima ke mailbox** -> `ack DUPLICATE` dan job tidak dimasukkan lagi. Pemeriksaan ini dilakukan sebelum pemeriksaan `BUSY` agar retry QoS 1 tidak dianggap sebagai job baru. Cache berukuran tetap (buffer ring 8 entri; entri lama ditimpa), dibersihkan saat connect dan saat admin reset; `req_id 0x0000` tidak pernah disimpan.
   * Jika status `ERROR`, graf belum siap, atau `graph_version = 0` -> `ack NOT_READY`.
   * Jika byte target bukan `A`-`Z` -> `ack INVALID_TARGET`. Robot tidak memvalidasi ulang apakah node itu aktif di graf; gateway merupakan source of truth dan hanya mengirim node aktif.
   * Jika tidak `IDLE` atau mailbox terisi -> `ack BUSY`.
   * Jika kapasitas sampah >= `SENSORS_TRASH_FULL_PERCENT` (default 95%, baca `sensors_trash_level_percent()` saat request masuk) -> `ack TRASH_FULL`. Robot menolak seluruh `moveto` baru sampai kapasitas di bawah ambang; tidak ada job yang diantre selama penuh. `srv/adam/reset` tetap diterima.
   * Masukkan `{req_id, node}` ke mailbox 1 slot. Hasil `xQueueSend` diperiksa; jika gagal, mailbox penuh -> `ack QUEUE_FULL` (bukan `BUSY`), sesuai tabel kode ack di `06-protocol.md`. `BUSY` hanya untuk status tidak `IDLE` atau mailbox sudah terisi sebelum pengiriman.
   * `ack ACCEPTED` dikirim setelah job benar-benar masuk mailbox. Ack berarti "diterima", bukan "path sudah ditemukan".

3. **Menghitung path**
   * `Task Route Finder` mengambil job dari mailbox dan menjalankan Dijkstra dari `current_node` ke target.
   * Jika tidak ada path -> publish `error(req_id, NO_PATH)` lalu `status = ERROR`; job tidak dieksekusi.
   * Path dihitung memakai graf yang sama untuk seluruh masa boot. Graf tidak berubah saat job berjalan. Tidak ada perhitungan path untuk job yang belum dikirim oleh gateway.

4. **Eksekusi**
   * `Task Executor` mengambil alih path array, mem-publish `status = MOVING`, lalu mulai bergerak.
   * Saat memulai setiap edge, publish `current_pos = [from][to]`.
   * Saat tiba di node, publish `current_pos = [node][next]`; jika masih ada edge berikutnya, `next` adalah node berikutnya; jika sudah di target, `next = 0`.
   * Setelah tiba di target, Robot mem-publish `status = DWELL` dan `current_pos = [target][0]`, membuka tutup, lalu menjalankan timer. Setelah tutup ditutup, Robot mem-publish `adam/srv/trash`, lalu `status = IDLE` dan `current_pos = [target][0]`; bila trash penuh, robot lanjut auto-park ke Home.
   * Robot **tidak** mengambil job berikutnya sendiri. Gateway mengirim `moveto` berikutnya setelah menerima `IDLE` dan versi graf cocok.

5. **Siklus graf**
   * Robot tidak memiliki perintah refresh graf.
   * Graf baru hanya berlaku pada boot berikutnya atau saat admin reset (reset mengunduh ulang `GET /graph.bin`, lihat bagian 7.3.2); tidak ada refresh graf melalui MQTT.
   * Gateway menahan `moveto` sampai `graph_version` robot sama dengan versi graf aktif.
   * Jika fetch/validasi framing gagal setelah 3 percobaan, Robot mem-publish `graph_version = 0` dan `status = ERROR`, mencatat log, dan tidak melakukan retry otomatis; reset atau reboot mengulang fetch dari awal. Robot tidak menerima job sampai graf siap.
   * Perubahan marka/lintasan fisik dilakukan saat Robot tidak bergerak. Robot dimatikan sebelum dipindahkan, lalu dinyalakan di Home `A` menghadap Utara.

## 7.3 error Handling & Recovery

1. **Kegagalan saat bergerak** (`LINE_LOST`, `NODE_TIMEOUT`, atau Error navigasi lain):
   * Motor langsung dimatikan; servo ditutup.
   * Robot berhenti di posisi fisik sembarang - dapat berada di **tengah edge**, bukan di sebuah node. Karena itu pemulihan memerlukan tindakan manual: admin mengangkut robot ke Home `A` menghadap Utara sebelum mereset (lihat bagian 7.3.2). Tidak ada path pemulihan otomatis.
   * `current_pos = [current][0]` adalah *node terakhir yang dikonfirmasi*, bukan bukti posisi fisik robot.
   * Mailbox dan path aktif dibersihkan. Robot tidak memiliki queue target, sehingga tidak ada *queue flush* di edge robot.
   * Publish `adam/srv/error` dengan `req_id` job aktif, lalu `current_pos = [current][0]` dan `status = ERROR`.
   * Gateway menandai request aktif `failed` dan membatalkan request `queued`.
   * Robot menunggu admin reset; tidak menerima `moveto` baru selama `ERROR`. Reset adalah **satu-satunya** lintasan keluar `ERROR` tanpa mematikan daya.

2. **Admin reset** (`srv/adam/reset`) - reset = *state fresh*, setara dengan reboot tanpa mematikan daya:
   * Diterima hanya saat robot **tidak melayani** (`IDLE` atau `ERROR`). Saat `MOVING`/`DWELL` perintah **diabaikan tanpa respons**; gateway sudah menolaknya terlebih dahulu dengan `409 robot_busy` (lihat [docs/06-protocol.md](06-protocol.md) bagian 6.2).
   * **Prasyarat operasional**: robot sudah ditempatkan manual di `A` menghadap Utara. Robot tidak dapat memverifikasi posisi fisiknya - reset memaksa posisi logika `[A][0]` dan heading Utara terlepas dari kondisi lapangan.
   * Robot membersihkan seluruh state internal: mailbox, path/sedang bergerak, dan cache deduplikasi.
   * Robot mengunduh ulang graf melalui `GET /graph.bin` (maksimal 3 percobaan, jeda 2 detik, validasi framing sama dengan boot). Reset adalah satu-satunya cara memuat versi graf terbaru tanpa mematikan daya.
   * Robot mem-publish ulang **seluruh** telemetri retained: `graph_version`, `current_pos = [A][0]`, `status`, `battery`, dan `trash` - mekanisme ini menyetel ulang state yang basi (misalnya `trash` setelah wadah dikosongkan di Home).
   * Jika unduh graf gagal: Robot mem-publish `error(req_id = 0, FETCH_FAILED)`, `status = ERROR`, `graph_version = 0`; reset boleh diulang atau robot di-reboot.
   * Reset tidak mem-publish `ack`/`error` apa pun. Konfirmasi keberhasilan: retained `status = IDLE` dengan `current_pos = [A][0]` dan `graph_version` sama dengan versi graf aktif.
   * Setelah reset, penerimaan `moveto` baru mengikuti gate normal (graf siap, kapasitas di bawah ambang, dan lain-lain).

3. **Robot reboot di tengah job**:
   * Robot selalu melakukan boot di `A`, heading Utara, `IDLE`.
   * Robot mengunduh graf terbaru. Gateway melihat `online = 1`, `current_pos = [A][0]`, `graph_version`, dan status `IDLE`; request yang masih `dispatched`/`serving` untuk target lain ditandai `failed`.
   * Jika fetch graf gagal setelah 3 percobaan, Robot mem-publish `error(req_id = 0, FETCH_FAILED)` dan masuk `ERROR` dengan `graph_version = 0`; gateway tidak melakukan dispatch sampai robot di-reset atau di-reboot dan berhasil memuat graf.

4. **Robot offline**:
   * LWT mengirim `adam/srv/online = 0`.
   * Gateway berhenti melakukan dispatch. Request aktif ditandai `failed` setelah lease; request `queued` tetap menunggu dan dapat dibersihkan admin.
   * Setelah reconnect, Robot mem-publish state retained terbaru dan subscription dipasang ulang.

## 7.4 Telemetri

* **`adam/srv/current_pos`** -> `[current][next]`, 2 byte, retain.
  * `current` = node terakhir yang dikonfirmasi.
  * `next` = node yang sedang dituju, atau `0x00` jika tidak ada.
  * Dikirim saat mulai edge, saat tiba di node, saat `DWELL`, saat `IDLE`, dan saat `ERROR`.
* **`adam/srv/status`** -> 1 byte (`IDLE`, `MOVING`, `DWELL`, `ERROR`), retain. Dikirim **saat berubah** (event-driven); kesegaran dispatch ditentukan heartbeat `online`, bukan kedatangan pesan status.
* **`adam/srv/graph_version`** -> 4 byte little-endian, retain. `0` = graf belum siap; nilai lain = versi graf yang aktif.
* **`adam/srv/battery`** -> 1 byte persentase, retain. Dikirim periodik tiap **30 detik**.
* **`adam/srv/trash`** -> 1 byte persentase kapasitas sampah, retain. Dikirim saat boot dan **setelah penutup ditutup** (akhir dwell).
* **`adam/srv/online`** -> 1 byte, retain, LWT `0`. `0x01` dipublish saat connect lalu diulang tiap **10 detik** sebagai heartbeat. Sebelum disconnect normal, Robot mem-publish `0` sendiri karena broker tidak mem-publish LWT pada clean disconnect.
* **`adam/srv/ack`** dan **`adam/srv/error`** tidak di-retain dan selalu membawa `req_id` 2 byte.

Kadensi telemetri **event-driven**: `status` saat berubah; `current_pos` saat mulai edge, tiba di node, `DWELL`, `IDLE`, dan `ERROR`; `trash` saat boot dan setelah penutup ditutup; `graph_version` saat boot/perubahan. `battery` periodik tiap 30 detik dan `online` heartbeat tiap 10 detik adalah satu-satunya pesan periodik. Setelah reconnect, Robot mem-publish ulang state retained terbaru dan heartbeat berjalan lagi. Retained `status` hanya untuk last-known di web; gateway tetap mewajibkan heartbeat fresh (<= 30 detik) sebelum dispatch.

## 7.5 Invarian Firmware

* Hanya satu job aktif; tidak ada queue target di robot.
* `moveto` hanya diterima saat `IDLE`, mailbox kosong, dan graf sudah siap.
* Path dihitung saat job dieksekusi, bukan saat perintah masuk.
* Graf memakai kapasitas tetap 26 x 26 byte; label aktif `A`-`Z` unik, boleh tidak berurutan, `A` wajib ada; jumlah node aktif `1..26`; tidak ada realokasi matriks saat runtime.
* Graf dimuat sekali saat boot; tidak ada mutasi graf saat `MOVING`, `DWELL`, atau `IDLE`.
* Robot memvalidasi framing graf (HTTP 200, versi bukan `0`, body 676 byte), tetapi tidak memvalidasi ulang semantik graf; gateway merupakan source of truth.
* `req_id` 2 byte little-endian; `0x0000` dicadangkan.
* Clean sesi true; subscription dipasang ulang setiap connect; cache deduplikasi dibersihkan saat connect **dan saat admin reset**.
* Perintah tidak di-retain; telemetri state di-retain.
* `status` dipublish saat berubah dan retained untuk last-known; gateway menuntut heartbeat `online` fresh (<= 30 detik) dan status retained `IDLE` sebelum dispatch.
* `online` retained dengan LWT `0`; Robot mem-publish `online = 0` sebelum disconnect normal.
* `IDLE` adalah sinyal kesiapan robot, tetapi gateway juga wajib menunggu heartbeat fresh, `graph_version` cocok, kapasitas sampah < 95%, dan maintenance nonaktif sebelum mengirim job berikutnya.
* `srv/adam/reset` hanya diterima saat `IDLE`/`ERROR`; reset memuat ulang graf (re-fetch `GET /graph.bin`), memaksa posisi `[A][0]` menghadap Utara, dan mem-publish ulang seluruh telemetri retained. Tidak ada path pemulihan otomatis ke Home - pengangkutan fisik Robot adalah tanggung jawab admin.

## 7.6 Catatan Perilaku Khusus Task Executor

* **Interaksi dwell memakai IR tangan**: sensor FC-51 di dekat bukaan tempat sampah (`GPIO 13`, `LOW` = tangan terdeteksi) me-reset timer dwell selama tangan pengguna berada di area bukaan. Kode status `OBSTACLE` (`0x04`) hanya dicadangkan dan tidak pernah dipublish.
* **Kapasitas trash**: HC-SR04 internal mengukur jarak ke permukaan sampah, lalu firmware mem-publish persentase 0-100% ke `adam/srv/trash` saat boot dan setelah penutup ditutup. Selama nilai >= `SENSORS_TRASH_FULL_PERCENT` (95%), `moveto` baru dibalas `ack TRASH_FULL`; `reset` tetap diterima.
* **Anti false-arrival**: setelah tiba di satu node, color marker harus hilang selama `NODE_MARKER_CLEAR_RUNS` (2) sampel berturut-turut dan `NODE_MARKER_CLEAR_HOLD_MS` (150 ms) sebelum node berikutnya boleh terdeteksi. Latch ini juga aktif saat start/reset karena robot masih berada di marker home.
* **Deteksi node hanya lewat color marker**: pola garis BFD-1000 tidak pernah memicu kedatangan node (tidak ada fallback cabang), sehingga drift yang menghasilkan `0b011`/`0b110` tidak menyebabkan belokan palsu. Marker adalah penanda hijau (kotak 7x7 cm berframe hitam) yang dikenali dari dominasi kanal G, bukan kecerahan. Sampel penanda diambil tiap `NODE_MARKER_SAMPLE_MS` (10 ms = satu siklus `LINE_PID_LOOP_MS`) dan butuh `NODE_MARKER_RUNS` (2) sampel berturut-turut, sehingga latensi deteksi terikat pada ~20 ms dan tidak lagi bergantung pada fase jadwal sampling. Pembacaan TCS3200 memblokir loop: maksimum 4,5 ms per sampel di garis hitam (3 kanal x (500 us settle + 1000 us `SENSORS_TCS_MARKER_TIMEOUT_US`)) dan jauh lebih singkat saat kanal hijau sudah terang. Sensor warna yang tidak memberi penanda berakibat `NODE_TIMEOUT`, bukan deteksi parsial.
* **Batas waktu per edge (`NODE_TIMEOUT`)**: bobot edge adalah jarak relatif/estimasi waktu tempuh (1-63, lihat [02-graph.md](02-graph.md)), sehingga deadline tidak menggunakan satu angka tetap. Firmware memakai `STEP_TIMEOUT_BASE_MS` (default **10 detik**, untuk manuver belok dan margin) ditambah `weight x STEP_TIMEOUT_PER_WEIGHT_MS` (default **1 detik per weight**). Contoh: edge weight 1 mendapat 11 detik, weight 47 mendapat 57 detik. Jika node berikutnya belum terdeteksi sampai deadline, firmware mem-publish `error(req_id, NODE_TIMEOUT)` dan masuk `ERROR`.
* **Ack dan error tidak boleh tertukar**: `ack` hanya untuk penerimaan job; kegagalan navigasi selalu melalui `error` dengan `req_id` yang sama.
* **Auto-park saat tempat sampah penuh**: setelah dwell normal selesai (atau setelah perjalanan internal auto-park sebelumnya), firmware membaca kapasitas sampah; jika `sensors_trash_level_percent() >= SENSORS_TRASH_FULL_PERCENT`, robot langsung menghitung path ke `A` dan bergerak ke sana dengan telemetri `MOVING`/`current_pos` biasa (job internal: tanpa `moveto`, tanpa `ack`, tanpa `req_id`), lalu menunggu `IDLE` di `A`. Pengosongan wadah dilakukan di Home; setelah wadah dikosongkan, admin melakukan reset agar retained `trash` diperbarui.
* **Batas dwell total**: `DWELL_TOTAL_MAX_MS` (default **60 detik**) membatasi total waktu dwell dalam satu dwell, walau sensor IR tangan terus mereset timer. Setelah batas tercapai, tutup ditutup dan Robot mem-publish `trash` + `IDLE` seperti biasa - Robot tidak dapat terkunci di `DWELL` selamanya dan pintu reset tetap terbuka. Waktu dwell di setiap node dibatasi singkat agar adil bagi queue FIFO gateway.
