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
