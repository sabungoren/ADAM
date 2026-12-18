# 4. Dwell time dan interaksi tempat sampah di node tujuan

*Bagian dari spesifikasi Project ADAM - indeks: [README.md](../README.md)*

Saat robot tiba di node tujuan panggilan:

1. **Pembukaan tutup tempat sampah**: Motor servo/aktuator membuka tutup tempat sampah otomatis.
2. **Dwell Timer & Sensor Interaksi**:
   * Timer internal (15 detik, `DWELL_TIME_MS`) mulai berjalan.
   * **Sensor IR tangan (FC-51)** dipasang di dekat bukaan tempat sampah, bukan di bawah robot. Output sensor aktif-*low*: `LOW` = tangan/objek terdeteksi.
   * **Aturan Reset Timer**: selama sensor IR tangan mendeteksi tangan, timer dwell di-reset ulang. Setelah tangan menjauh, timer berjalan penuh kembali sejak deteksi terakhir, sehingga pengguna masih memiliki waktu untuk membuang sampah.
   * **Batas total**: `DWELL_TOTAL_MAX_MS` (default **60 detik**) membatasi total waktu dwell per dwell; meskipun tangan terus terdeteksi, setelah batas ini tutup tetap ditutup dan tugas selesai. Batas ini menjaga durasi dwell tetap singkat dan adil dalam queue FIFO gateway; dwell yang panjang berdampak pada seluruh pemanggil berikutnya. Tanpa batas ini, robot dapat tetap berada di `DWELL` tanpa batas waktu.
3. **Penyelesaian Task**:
   * Jika **timer habis** dan **tidak ada lagi tangan** yang terdeteksi, tempat sampah otomatis menutup.
   * Robot mem-publish `adam/srv/trash` (kapasitas diukur setelah penutup ditutup), `status = IDLE`, dan `current_pos = [node][0]`, lalu **menunggu gateway**.
   * **Auto-park saat penuh**: setelah dwell normal selesai (atau setelah perjalanan internal sebelumnya), jika kapasitas >= ambang penuh (`SENSORS_TRASH_FULL_PERCENT`, 95%), robot langsung bergerak ke Home `A` (lihat [Panduan firmware](07-firmware.md) bagian 7.6) sehingga wadah selalu dapat dikosongkan di Home. Setelah wadah dikosongkan, admin mengirim reset agar telemetri `trash` diperbarui.
   * Gateway yang memiliki queue akan mengirim job berikutnya setelah menerima `IDLE` dan versi graf robot cocok. Jika queue kosong, robot tetap `IDLE` sampai ada panggilan baru. Robot tidak mengambil target berikutnya sendiri - pengecualian tunggalnya adalah auto-park saat tempat sampah penuh.

## 4.1 Sensor kapasitas tempat sampah

* **HC-SR04** tidak dipakai untuk interaksi tangan/dwell. Sensor ini dipasang di bagian atas wadah yang tetap (bukan pada tutup yang bergerak) dan mengukur jarak ke permukaan sampah.
* Jarak dikonversi menjadi persentase kapasitas terisi: `0%` = kosong, `100%` = penuh.
* Kalibrasi ada di `firmware/src/sensors.h`:
  * `SENSORS_TRASH_EMPTY_CM` - jarak sensor ke dasar wadah saat kosong (default `30 cm`).
  * `SENSORS_TRASH_FULL_CM` - jarak sensor ke permukaan saat skala mencapai 100% (default `5 cm`). Ini batas skala, bukan ambang penolakan; ambang ada di `SENSORS_TRASH_FULL_PERCENT`.
* Nilai persentase dikirim sebagai telemetri 1 byte ke topik `adam/srv/trash` (lihat [Spesifikasi protokol](06-protocol.md)).
* **Ambang penuh**: wadah dianggap penuh pada `SENSORS_TRASH_FULL_PERCENT` (default `95%`), bukan 100%, agar noise ultrasonik di sekitar ambang tidak menyebabkan keputusan fluktuatif. Selama penuh, Robot mem-publish telemetri seperti biasa tetapi membalas `moveto` dengan `ack TRASH_FULL` sampai kapasitas turun di bawah ambang (misalnya setelah wadah dikosongkan). Gateway juga menahan panggilan baru: `POST /api/call` ditolak `503 bin_full` selama retained `adam/srv/trash` >= ambang.

## 4.2 Batasan Sensor & Servo

* Pembacaan HC-SR04 **di-clamp ke rentang kalibrasi**: jarak <= `SENSORS_TRASH_FULL_CM` dihitung 100%, jarak >= `SENSORS_TRASH_EMPTY_CM` dihitung 0%. Nilai di luar rentang tidak menghasilkan `error` - hanya membatasi persentase yang dipublikasikan.
* Kegagalan servo/tutup (tidak dapat membuka atau menutup) **bukan** Error navigasi dan tidak memicu `adam/srv/error`. Spesifikasi tidak menetapkan deteksi atau retry untuk kegagalan servo; hal ini di luar cakupan.
