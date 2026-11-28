# Project ADAM - Frontend Web (React.js + TypeScript)

Antarmuka web interaktif, pemantauan telemetri real-time, dan editor graf visual dengan pan, zoom, dan koneksi ortogonal untuk mengelola armada robot tempat sampah otomatis.

## Fitur Utama
* **Graf & penguji interaktif (`/`)**:
  - Menampilkan node secara dinamis sesuai konfigurasi admin.
  - Pengujian sekali klik: pemilihan node memanggil armada ke node tersebut dengan queue FIFO.
  - Avatar armada bergerak: marker robot animasi yang bergerak sepanjang edge antar-node secara real-time.
* **Quick-Call QR Code (`/cmd/:nodeId`)**:
  - Halaman responsif mobile yang dioptimalkan untuk memindai stiker QR Code pada titik fisik ruangan/node.
  - Panggilan sekali klik, deteksi deduplikasi ("robot sudah di sini", "path sudah dijadwalkan"), dan tombol pembatalan mandiri.
* **Editor graf Visual (`/admin/editor`)**:
  - Menampilkan node dalam kotak dengan empat anak panah (Atas/N, Kanan/E, Bawah/S, Kiri/W).
  - **Klik anak panah**: menambahkan node baru secara otomatis di direction yang dipilih dan menghubungkannya dengan edge.
  - **Drag anak panah**: menarik garis koneksi dan melepasnya ke node target yang sudah ada untuk menghubungkan kedua node.
  - **Atur Panjang/Lebar Garis**: klik atau klik kanan pada garis untuk mengubah weight/jarak (1-63 meter/cm).
  - **Hapus node**: tombol penghapus node dan seluruh koneksinya (dengan pengaman Home node A).
  - Alur deployment aman: verifikasi mode pemeliharaan dan validasi konektivitas graf sebelum menyimpan.
* **Dashboard Admin (`/admin`)**:
  - Login admin menggunakan kredensial dari variabel lingkungan.
  - Kontrol mode pemeliharaan (*maintenance mode*).
  - Admin Reset robot ke Home node A.
  - Manajemen queue dan pembatalan massal.
  - Riwayat versi graf dan rollback sekali klik.
  - Audit log kejadian sistem.
  - Panel simulator untuk menguji respons armada tanpa robot fisik.

## Konfigurasi (`.env`)
```ini
PORT=5193
VITE_PORT=5193
VITE_API_URL=http://localhost:5194
```

## Menjalankan Frontend
```bash
npm run dev
```
Aplikasi web dapat diakses di `http://localhost:5193`. `PORT`/`VITE_PORT` hanya dipakai Vite saat development.

Untuk produksi, hasil `npm run build` disajikan oleh nginx melalui [`../nginx.conf`](../nginx.conf).

