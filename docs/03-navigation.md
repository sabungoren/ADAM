# 3. Booting & Navigasi Orientasi Hadap (Heading Control)

*Bagian dari spesifikasi Project ADAM - indeks: [README.md](../README.md)*

## 3.1 Inisialisasi Booting (Initial State)

Saat robot pertama kali dinyalakan (*power-on / restart*):

* **Posisi Default**: node **'A'** (Home node).
* **Arah hadap Default**: **Utara** (`00` / `NORTH`).
* Status boot: robot dilaporkan `IDLE` setelah fetch graf selesai; bila unduhan graf gagal setelah 3 percobaan, robot masuk `ERROR` (lihat [docs/07-firmware.md](07-firmware.md) bagian 7.2).
* **Prasyarat operasional (tanggung jawab admin)**: penempatan di `A` menghadap Utara adalah syarat operasional, bukan fakta firmware - robot **tidak dapat memverifikasi posisi fisiknya**. Menyalakan robot di luar `A` menyebabkan `current_pos = [A][0]` dipublikasikan tanpa kesesuaian dengan posisi fisik, sehingga seluruh navigasi dapat salah arah tanpa error. Jika kondisi ini terjadi, robot perlu dimatikan, dipindahkan ke `A` menghadap Utara, lalu dinyalakan kembali atau di-reset (lihat [Panduan firmware](07-firmware.md) bagian 7.3.2). Prasyarat yang sama berlaku untuk reset.

## 3.2 Logika Perubahan Orientasi

Robot menyimpan variabel internal `currentHeading` (Utara, Timur, Selatan, Barat). Saat tiba di node - baik node lurus, belok, ujung garis, maupun persimpangan - robot menghitung manuver berbelok berdasarkan selisih arah hadap saat ini dengan arah edge tujuan berikutnya:

```text
selisih arah = (arah target - arah saat ini) mod 4
```

| Selisih arah | Manuver robot | Orientasi Hadap Baru |
| :--- | :--- | :--- |
| `0` (0 derajat) | **Lurus** (*Forward*) | Tetap |
| `1` (90 derajat Kanan) | **Belok Kanan** (*Turn Right*) | `(Current + 1) mod 4` |
| `2` (180 derajat) | **Putar Balik** (*U-Turn*) | `(Current + 2) mod 4` |
| `3` (270 derajat / Kiri) | **Belok Kiri** (*Turn Left*) | `(Current + 3) mod 4` |

### 3.2.1 Eksekusi Fisik Manuver

**Berhenti di node berbasis jarak.** Penanda dibaca TCS3200 di depan body, sedangkan poros putar ada di tengah body. Karena itu robot tidak berhenti begitu penanda terdeteksi: ia masih maju sejauh `approach_distance_mm` (default 160,5 mm; turunan geometri plus `ROBOT_D_TCS_OFFSET_MM` di `robot_geometry.h`) supaya poros tepat di pusat node. Durasi maju dihitung dari `(approach_distance_mm - approach_brake_mm)` dibagi kecepatan ground terkalibrasi (`approach_speed_mm_s`), bukan angka waktu tetap. `approach_brake_mm` adalah jarak luncur selama rem dinamis 150 ms: rem baru bekerja setelah durasi habis, jadi jarak itu harus dikurangkan lebih dulu. Tanpa koreksi ini poros berhenti puluhan milimeter melewati node.

**Belok closed-loop.** Sesudah berhenti, robot berputar di tempat dan berhenti ketika **sensor garis tengah** melihat garis edge baru. Selama masa buta awal (50 derajat untuk 90 derajat, 100 derajat untuk putar balik) deteksi garis diabaikan agar garis datang dan cabang dekat node tidak menghentikan putaran terlalu dini. Sensor tengah dipakai karena busurnya (radius `ROBOT_D_BFD_CENTER_MM`) baru memotong garis keluar saat arah hadap sudah benar. Jika garis belum terlihat, putaran diperlambat dan terus mencari sampai satu putaran penuh; robot baru menyerah setelah itu, bukan langsung melaporkan `LINE_LOST`. Karena titik berhenti bisa meleset beberapa milimeter, putaran bisa berakhir 10-15 derajat miring; line follower mengoreksi ini dengan **pivot di tempat** saat garis hanya terlihat sensor samping (diferensial PID saja tidak cukup). Parkir di Home memakai putaran closed-loop yang sama bila graf punya edge utara dari Home, karena garisnya ada dan bisa dipakai untuk berhenti tepat menghadap utara; bila tidak ada edge utara (tidak ada garis yang bisa ditemukan), dipakai putaran terkalibrasi `motor_face_heading` supaya robot tidak memutar satu lingkaran penuh. Reset admin selalu memakai putaran terkalibrasi karena robot diletakkan manual dan graf mungkin sedang dimuat ulang.
