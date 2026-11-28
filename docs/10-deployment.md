# 10. Deployment & Infrastruktur

*Bagian dari spesifikasi Project ADAM - indeks: [README.md](../README.md)*

Topologi contoh menjalankan seluruh sistem operasional pada **satu VPS**:

* **Gateway** - HTTP API, SSE, queue, dispatch MQTT, dan SQLite.
* **Mosquitto** - broker MQTT lokal untuk gateway dan robot.
* **nginx** - reverse proxy untuk HTTP/SSE, WebSocket MQTT, dan berkas statis frontend.
* **Cloudflare Tunnel** - jalur masuk HTTPS/WSS tanpa membuka port publik di VPS.
* **Robot ADAM** - klien MQTT WSS dan pengunduh `GET /graph.bin` saat boot.

Browser memakai HTTP/SSE; state aplikasi disimpan di SQLite lokal.

## 10.1 Topologi

```text
Internet
   |
   | HTTPS / WSS :443
   v
[ Cloudflare edge ]
   |
   | Cloudflare Tunnel (koneksi keluar dari VPS)
   v
[ cloudflared ]
   |
   | http://127.0.0.1:8080
   v
[ nginx ]
   |-- /mqtt                       -> 127.0.0.1:8083  (Mosquitto WebSocket, robot only)
   |-- /api, /events, /graph.bin   -> 127.0.0.1:5194  (gateway)
   `-- /*                          -> /opt/adam/web/frontend/dist
                        |
                        |-- SQLite: web/backend/data/adam.db
                        |-- SSE /events
                        `-- MQTT client -> 127.0.0.1:1883
                                              |
                                              v
                                         [ MQTT broker ]
                                              ^
                                              | WSS /mqtt :443
                                              |
                                         [ robot ]
```

VPS berada di belakang NAT. Tidak ada port 80, 443, 1883, 8083, atau 8883 yang perlu dibuka ke internet. Cloudflare Tunnel membuka koneksi **keluar** ke Cloudflare, lalu Cloudflare meneruskan trafik masuk.

Jalur WSS `/mqtt` hanya digunakan robot. Browser tidak pernah membuka koneksi MQTT dan tidak boleh menerima kredensial MQTT; browser hanya memakai HTTP/SSE ke gateway. jalur `/mqtt` tetap publik agar robot dapat terhubung dari jaringan luar; oleh karena itu, lintasan ini dilindungi dengan TLS, password kuat, ACL, dan rate limit di edge.

## 10.2 Komponen & Port

| Komponen | Bind | Port | Akses |
| :--- | :--- | :---: | :--- |
| gateway | `127.0.0.1` | `5194` | Hanya melalui nginx |
| nginx | `127.0.0.1` | `8080` | Hanya melalui Cloudflare Tunnel |
| Mosquitto MQTT | `127.0.0.1` | `1883` | gateway lokal |
| Mosquitto WebSocket | `127.0.0.1` | `8083` | nginx |
| cloudflared | keluar | `443` | Cloudflare |
| SSH | sesuai kebijakan | `22` | Admin |

Layanan internal tidak di-bind ke `0.0.0.0` kecuali diperlukan.

## 10.3 Cloudflare Tunnel & nginx

Pada topologi contoh, Cloudflare Tunnel menjalankan `cloudflared` di VPS dan mendaftarkan hostname publik, misalnya `gateway.example.invalid`. Konfigurasi ingress minimal:

```yaml
tunnel: adam
credentials-file: /etc/cloudflared/adam.json

ingress:
  - hostname: gateway.example.invalid
    service: http://127.0.0.1:8080
  - service: http_status:404
```

Konfigurasi situs nginx ada di [`web/nginx.conf`](../web/nginx.conf). Salin ke VPS lalu aktifkan:

```bash
cp web/nginx.conf /etc/nginx/sites-available/adam
ln -s /etc/nginx/sites-available/adam /etc/nginx/sites-enabled/adam
nginx -t && systemctl reload nginx
```

Perilaku utamanya:

* `/mqtt` diteruskan ke WebSocket Mosquitto di `127.0.0.1:8083` dengan header `Upgrade`.
* `/events` diteruskan ke gateway di `127.0.0.1:5194` dengan `proxy_buffering off`; SSE tidak boleh di-buffer atau di-cache.
* `/api/*`, `/graph.bin`, `/healthz`, dan `/save` diteruskan ke gateway yang sama, lengkap dengan `X-Forwarded-For` untuk rate limit.
* Path lain disajikan dari `/opt/adam/web/frontend/dist` dengan fallback `index.html` untuk SPA.
* Cloudflare menangani TLS di edge; koneksi `cloudflared` -> nginx -> Mosquitto berada di localhost.
* WebSocket MQTT memakai jalur `/mqtt`, dan gateway mengirim heartbeat SSE setiap 15 detik agar koneksi tidak diputus proxy.
* Cloudflare Access **opsional** untuk melindungi `/admin*`, `/api/admin/*`, dan `/save`. Access tidak dipasang di `/mqtt`, `/api/call`, `/api/graph`, `/graph.bin`, atau `/events`, karena robot dan pengguna publik membutuhkannya.
* Jika memakai Cloudflare Access untuk admin, login admin di gateway tetap dipertahankan; Access adalah lapisan tambahan, bukan pengganti sesi.

## 10.4 Mosquitto

Konfigurasi dasar `/etc/mosquitto/conf.d/adam.conf`:

```conf
per_listener_settings false
allow_anonymous false
password_file /etc/mosquitto/passwd
acl_file /etc/mosquitto/acl

listener 1883 127.0.0.1
protocol mqtt

listener 8083 127.0.0.1
protocol websockets

persistence true
persistence_location /var/lib/mosquitto/
```

Akun gateway dan robot dibuat dengan:

```bash
mosquitto_passwd -c /etc/mosquitto/passwd gateway
mosquitto_passwd /etc/mosquitto/passwd robot
```

ACL `/etc/mosquitto/acl`:

```conf
user gateway
topic write srv/adam/#
topic read adam/srv/#

user robot
topic write adam/srv/#
topic read srv/adam/#
```

Aturan:

* Broker MQTT mewajibkan autentikasi.
* Gateway hanya boleh menulis perintah dan membaca telemetri.
* Robot hanya boleh menulis telemetri dan membaca perintah.
* Retain hanya untuk state telemetri (`current_pos`, `status`, `graph_version`, `battery`, `trash`, `online`), bukan perintah.
* `status` retained adalah last-known untuk web. Gateway tetap mewajibkan heartbeat `online` fresh maksimal 30 detik sebelum dispatch; Robot mem-publish heartbeat tiap 10 detik, sedangkan `status` hanya saat berubah.
* Clean sesi `true` di robot; subscription dipasang ulang setiap connect.
* Gunakan QoS 1 untuk seluruh perintah dan telemetri.

## 10.5 Koneksi robot

Konfigurasi target robot:

```text
Broker URI : wss://gateway.example.invalid/mqtt
Port       : 443
TLS        : ya (Cloudflare edge)
Username   : robot
Password   : <secret>
Clean session : true
Keepalive  : 30 detik
Heartbeat  : adam/srv/online = 0x01 tiap 10 detik (retain)
LWT        : adam/srv/online = 0x00, retain
```

Sebelum disconnect normal, robot wajib mem-publish `adam/srv/online = 0x00` sendiri; broker tidak mem-publish LWT pada clean disconnect.

Kredensial MQTT disimpan di NVS robot, bukan di source code. Robot juga menyimpan URL gateway untuk `GET /graph.bin`.

### Fallback MQTT langsung

Jika WSS tidak memungkinkan, MQTT over TLS langsung dapat digunakan:

1. Port publik `8883` di provider/NAT dipetakan ke VPS `8883`.
2. Tambahkan listener TLS di Mosquitto:

```conf
listener 8883 0.0.0.0
protocol mqtt
cafile   /etc/mosquitto/certs/chain.pem
certfile /etc/mosquitto/certs/fullchain.pem
keyfile  /etc/mosquitto/certs/privkey.pem
```

3. Sertifikat diterbitkan dengan **DNS-01** (bukan HTTP-01), karena port 80 tidak terbuka.
4. URI robot diubah menjadi `mqtts://broker.example.invalid:8883`.

Fallback ini tidak digunakan secara default: WSS 443 lebih ramah NAT dan firewall. Jika fallback diaktifkan, port `8883` menjadi satu-satunya pengecualian pada firewall; akses tetap dibatasi dan TLS tetap digunakan. Dua jalur masuk tidak diaktifkan tanpa alasan operasional.

## 10.6 SQLite

Semua state persisten berada di `data/adam.db`:

* `admins` - akun admin dan password hash.
* `sessions` - hash token sesi, waktu kedaluwarsa.
* `requests` - request_id, target, status, `req_id` wire, timestamps, error.
* `queue`/view queue - request `queued`/`dispatched`/`serving`.
* `graph_versions` - riwayat immutable setiap versi: body matriks 676 byte, daftar node/edge, timestamp.
* `graph` - pointer ke versi graf aktif dan timestamp deployment.
* `settings` - flag maintenance dan konfigurasi gateway yang harus bertahan saat restart.
* `robot_state`/cache - versi graf terakhir yang dilaporkan robot, kesegaran heartbeat, dan timestamp telemetry.
* `logs` - audit dan kejadian sistem.

versi graf pertama adalah `1`; `0` dicadangkan untuk "graf belum siap". Setiap save/rollback menambah baris baru di `graph_versions`; baris lama tidak diubah.

WAL diaktifkan dengan:

```sql
PRAGMA journal_mode = WAL;
PRAGMA foreign_keys = ON;
PRAGMA busy_timeout = 5000;
```

Aturan:

* Hanya **satu proses gateway** yang boleh menulis; mode cluster tidak digunakan.
* File database dan direktori `data/` hanya dapat diakses oleh akun service.
* Backup harian menggunakan perintah backup SQLite, bukan salinan file mentah saat database aktif:

```bash
mkdir -p /var/backups/adam
sqlite3 /opt/adam/data/adam.db \
  ".backup '/var/backups/adam/adam-$(date +%F).db'"
```

* 7-14 backup terakhir disimpan, dan restore diuji secara berkala.
* `data/`, `.env`, dan file secret tidak di-commit ke Git.

## 10.7 Admin & Autentikasi

Akun admin hanya dibuat melalui CLI di server:

```bash
node scripts/admin.mjs create admin
node scripts/admin.mjs reset-password admin
node scripts/admin.mjs list
```

* Akun admin dibuat dan di-reset melalui CLI server.
* Password disimpan sebagai hash Argon2id.
* Sesi memakai cookie `HttpOnly`, `Secure`, `SameSite=Lax`; token disimpan sebagai hash di SQLite.
* Login admin dibatasi rate limit dan dicatat di audit log.
* Jika memakai Cloudflare Access, akun Access tidak otomatis menjadi admin gateway.

## 10.8 Proses & Service

Satu instance gateway digunakan. Contoh unit systemd:

```ini
[Unit]
Description=ADAM gateway
After=network-online.target mosquitto.service
Wants=network-online.target

[Service]
Type=simple
User=adam
Group=adam
WorkingDirectory=/opt/adam
EnvironmentFile=/opt/adam/.env
ExecStart=/opt/adam/web/backend/adam-gateway
Restart=always
RestartSec=3
NoNewPrivileges=true
PrivateTmp=true

[Install]
WantedBy=multi-user.target
```

Alternatif PM2: gunakan `instances: 1`. `pm2 start ... -i max` dan cluster mode tidak digunakan karena queue dan koneksi MQTT harus dimiliki oleh satu proses.

Service lain diaktifkan dengan:

```bash
systemctl enable --now mosquitto
systemctl enable --now nginx
systemctl enable --now cloudflared
systemctl enable --now adam-gateway
```

## 10.9 Keamanan

* Firewall default-deny; hanya SSH dari IP admin.
* Port aplikasi dan MQTT hanya terbuka di loopback; akses publik melewati reverse proxy TLS.
* MQTT mewajibkan autentikasi, ACL ketat, password kuat, TLS di edge.
* `allow_anonymous false` dan `acl_file` wajib.
* `.env` berisi `SESSION_SECRET`, kredensial MQTT, dan konfigurasi sensitif; permission `0600`, dimiliki oleh akun service.
* Rate limit `POST /api/call` (default 1 request/10 detik per IP/`client_id`) dan batas queue (default 20 `queued`).
* **Trusted proxy untuk rate limit**: IP asli diambil dari `X-Forwarded-For` pertama yang diteruskan nginx (yang menerima trafik hanya dari Cloudflare Tunnel di localhost). Header dari sumber lain diabaikan, sehingga IP tidak dapat dipalsukan oleh klien langsung dan seluruh pengguna publik tidak terbaca sebagai satu IP VPS.
* Validasi ketat input graf di `POST /save`: label `A`-`Z` unik dengan `A` wajib ada, boleh tidak berurutan, maksimal 26 node; bobot `1..63`; tidak ada self-loop/duplicate pair; maksimal satu edge per arah mata angin per node; graf terhubung dari `A`; reverse edge dibuat otomatis.
* Password, token sesi, dan kredensial MQTT tidak dicatat di log.
* Mosquitto, gateway Go, nginx, dan cloudflared diperbarui secara berkala.
* Akses SSH dibatasi dan menggunakan key, bukan password.

## 10.10 Observability & Operasional

* `GET /healthz` memeriksa gateway, SQLite, koneksi MQTT, status online robot, kesegaran heartbeat, maintenance, dan kecocokan versi graf.
* Log gateway ke journald/PM2; log Mosquitto ke file dengan rotasi.
* Pantau disk, memori, dan uptime.
* Alert sederhana jika robot offline, MQTT disconnect, SQLite gagal dibuka, heartbeat `online` hilang lebih dari 30 detik, maintenance aktif terlalu lama, atau `graph_version` Robot tidak cocok dengan graf aktif.
* Sertakan `request_id`/`req_id` di log untuk melacak satu panggilan dari HTTP sampai `ack`/`error`.

## 10.11 Deployment graf

Graf hanya diaktifkan saat robot boot atau saat admin reset (reset mengunduh ulang `GET /graph.bin`, lihat [docs/07-firmware.md](07-firmware.md) bagian 7.3.2). Tidak ada refresh graf melalui MQTT.

> **Urutan operasional**: **Gateway (dan tunnel) dinyalakan sebelum robot**. `GET /graph.bin` menunjuk gateway - jika gateway down saat robot boot, 3 percobaan habis -> Robot `ERROR` + `FETCH_FAILED` dan perlu di-reboot **setelah** Gateway hidup; tidak ada retry otomatis.

1. Aktifkan maintenance melalui `POST /api/admin/maintenance` dengan `{ "enabled": true }`. Panggilan baru ditolak `503 maintenance` dan dispatch queue dihentikan.
2. Tunggu request aktif selesai, lalu kosongkan queue melalui admin. `POST /save` ditolak `409` selama masih ada request aktif atau queue.
3. Simpan graf baru melalui `POST /save` dalam bentuk JSON `{ nodes, edges }`. Gateway memvalidasi, menulis versi baru ke riwayat, menaikkan nomor versi, dan menahan dispatch.
4. Jika ada perubahan marka/lintasan fisik, perubahan dilakukan saat Robot berhenti. Software tidak dapat memverifikasi kesesuaian graf dengan lantai.
5. Queue dipastikan tetap kosong dan maintenance tetap aktif. Robot dimatikan, dipindahkan ke Home `A` menghadap Utara, lalu dinyalakan kembali. Untuk perubahan murni software tanpa manipulasi fisik, `POST /api/admin/reset` dapat menggantikan power cycle selama robot sudah berada di `A` menghadap Utara.
6. Robot mengunduh `GET /graph.bin` secara atomic (header versi dan body 676 byte dari snapshot yang sama). Robot memvalidasi HTTP 200, `X-Graph-Version` bukan `0`, dan body 676 byte; maksimal 3 percobaan dengan jeda 2 detik. Setelah berhasil, Robot mem-publish `adam/srv/graph_version`.
7. Gateway membandingkan versi. Setelah versi cocok, heartbeat fresh, dan status `IDLE`, nonaktifkan maintenance. Dispatch baru dilanjutkan.

Jika langkah 6 gagal setelah 3 percobaan, Robot mem-publish `adam/srv/error` `FETCH_FAILED`, `graph_version = 0`, `status = ERROR`, dan tidak melakukan retry otomatis; reset atau reboot mengulang langkah 6. Gateway tetap menahan dispatch. Graf tidak boleh dikirim melalui MQTT, dan Robot tidak boleh dipaksa menerima job dengan graf lama.

Rollback:

1. Lihat riwayat melalui `GET /api/admin/graph/versions`.
2. Panggil `POST /api/admin/graph/rollback` dengan `{ "version": <lama> }`. Gateway membuat **versi baru** dari snapshot lama; nomor versi tidak diturunkan.
3. Ulangi prosedur maintenance dan reboot di atas. Baris versi tidak boleh diubah secara manual di SQLite.

## 10.12 Batasan

Satu VPS adalah **single point of failure**. Desain satu host dipilih untuk menjaga queue, SQLite, dan MQTT tetap sederhana. Untuk ketersediaan tinggi, queue perlu dipisah ke penyimpanan bersama dan gateway perlu memakai mekanisme kepemilikan tunggal; penambahan instance kedua di belakang load balancer saja tidak mencukupi.
