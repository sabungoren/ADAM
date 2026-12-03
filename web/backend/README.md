# Project ADAM - gateway (Go)

Gateway dan bridge MQTT untuk mengorkestrasi armada robot *Autonomous Mobile robot (AMR)* Trash bin otomatis.

## Fitur Utama
* **REST API & SSE**: Endpoint `/api/call`, `/save`, `/graph.bin`, `/events` (Server-Sent Events untuk streaming telemetri).
* **Database SQLite WAL**: Persistensi akun admin, sesi login, graf, queue FIFO, dan log audit di `data/adam.db`.
* **MQTT gateway Client**: Berkomunikasi langsung dengan robot melalui topik MQTT biner (`srv/adam/moveto`, `adam/srv/*`).
* **Embedded MQTT Broker**: Menyediakan broker MQTT lokal bawaan (port 1883 & ws 8083) sehingga sistem dapat langsung berjalan tanpa memerlukan broker eksternal di lingkungan pengembangan.
* **Simulator robot**: Memungkinkan pengujian menyeluruh (*end-to-end testing*) tanpa perangkat keras fisik aktif.

## Konfigurasi (`.env`)
```ini
PORT=5194
HOST=0.0.0.0
DATABASE_PATH=./data/adam.db
MQTT_BROKER=mqtt://127.0.0.1:1883
MQTT_USERNAME=gateway
MQTT_PASSWORD=<password_broker_gateway>
ADMIN_EMAIL=<email_admin>
ADMIN_PASSWORD=<password_admin>
SESSION_SECRET=<secret_sesi>
CORS_ORIGIN=http://localhost:5193
EMBEDDED_MQTT=true
```

## Menjalankan Server
```bash
go run main.go
# Atau jalankan biner yang telah dikompilasi:
./adam-gateway
```
Server aktif di `http://localhost:5194`.

