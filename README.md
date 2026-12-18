<p align="center">
  <img src="docs/logo.svg" width="80" height="80" alt="Logo AI-CCTV-IoT">
</p>

<h1 align="center">AI-CCTV-IoT</h1>

<p align="center">Pantau kamera ESP32 dari peramban, rekam gerakan ke microSD dan putar kembali video tanpa aplikasi tambahan.</p>

<p align="center">
  <a href="https://github.com/hairift/CCTV-IoT/releases"><img alt="Rilis 1.0.0 kandidat 1" src="https://img.shields.io/badge/rilis-1.0.0--rc.1-168563?logo=github"></a>
  <img alt="Basis firmware 10.10.5" src="https://img.shields.io/badge/firmware-10.10.5-343e49?logo=espressif">
  <img alt="Arduino ESP32 3.3.7" src="https://img.shields.io/badge/Arduino--ESP32-3.3.7-00777a?logo=arduino">
  <a href="LICENSE"><img alt="Lisensi AGPL versi 3" src="https://img.shields.io/badge/lisensi-AGPL--3.0-465469?logo=gnu"></a>
</p>

<p align="center">
  <a href="docs/PANDUAN.md">Panduan perangkat</a> ·
  <a href="docs/GALERI.md">37 tangkapan layar</a> ·
  <a href="docs/PENGUJIAN.md">Hasil pengujian</a> ·
  <a href="docs/RENCANA.md">Rencana dan prompt</a>
</p>

![Dasbor kamera saat menunggu siaran](docs/pratinjau/kamera.png)

**Tentang pratinjau.** Gambar diambil dari antarmuka proyek yang berjalan di Chrome. Identitas perangkat, statistik, berkas dan gambar uji berasal dari simulasi. Pengujian dengan kamera fisik masih diperlukan.

## Mulai dalam satu sesi praktikum

1. Unduh paket sumber pada [halaman rilis](https://github.com/hairift/CCTV-IoT/releases) atau jalankan `git clone https://github.com/hairift/CCTV-IoT.git AI-CCTV-IoT`.
2. Buka [AI-CCTV-IoT.ino](AI-CCTV-IoT.ino) di Arduino IDE. Periksa [model kamera](AI-CCTV-IoT.h) sebelum mengunggah. Untuk ESP32-CAM AI Thinker gunakan **ESP32 Dev Module**, **PSRAM Enabled** dan **Minimal SPIFFS**.
3. Salin isi [data](data) ke folder `/data` di microSD. Unggah sketch ke papan dan nyalakan dengan kartu terpasang. Berkas web juga dapat diunduh otomatis bila tersedia koneksi internet.
4. Hubungkan ke Wi-Fi `ESP-CAM_MJPEG_...` dan buka [192.168.4.1](http://192.168.4.1). Pilih jaringan yang akan dipakai kamera. Setelah mulai ulang, buka alamat IP yang muncul di monitor serial atau daftar klien perute.
5. Atur autentikasi dan zona waktu, lalu tekan **Simpan**. Coba **Mulai siaran** dan **Rekam**. Akhiri rekaman, hentikan siaran dan buka **Rekaman dan berkas** untuk memilih AVI.

Jika sudah menggunakan firmware asal, cadangkan kartu dan perbarui ketiga berkas web bersama-sama. Identitas internal dan kunci konfigurasi lama dipertahankan agar perangkat mengenali data yang tersimpan. Lihat [panduan pemasangan dan pemulihan](docs/PANDUAN.md).

## Pratinjau

| Siaran dan rekaman | Pemutaran dari kartu SD |
| --- | --- |
| [![Siaran dengan pola uji](docs/pratinjau/siaran.png)](docs/pratinjau/siaran.png) | [![Pemutaran video simulasi](docs/pratinjau/pemutaran.png)](docs/pratinjau/pemutaran.png) |
| **Pengaturan gerakan** | **Pusat kamera** |
| [![Pengaturan gerakan](docs/pratinjau/kamera-gerakan.png)](docs/pratinjau/kamera-gerakan.png) | [![Dua kamera simulasi](docs/pratinjau/kamera-pusat.png)](docs/pratinjau/kamera-pusat.png) |

<p align="center">
  <img src="docs/pratinjau/kamera-ponsel.png" width="29%" alt="Kendali kamera di ponsel">
  <img src="docs/pratinjau/siaran-ponsel.png" width="29%" alt="Siaran di ponsel">
  <img src="docs/pratinjau/kamera-gerakan-ponsel.png" width="29%" alt="Deteksi gerakan di ponsel">
</p>

[Galeri lengkap](docs/GALERI.md) mencakup kamera, papan pendamping, Wi-Fi, pembaruan OTA dan pemulihan.

## Fitur

| Kebutuhan | Dukungan |
| --- | --- |
| Pemantauan | Siaran MJPEG, foto JPEG, pengaturan sensor dan pusat beberapa kamera |
| Rekaman | AVI manual, gerakan, selang waktu, rekam kontinu serta pengelolaan kapasitas SD |
| Deteksi | Perbandingan bingkai, zona, ambang siang dan malam, PIR, radar, akselerometer serta klasifikasi opsional |
| Akses dan integrasi | Wi-Fi, Ethernet, HTTPS, FTP, FTPS, WebDAV, MQTT, Home Assistant, NVR melalui HTTP atau RTSP |
| Audio dan pemberitahuan | Mikrofon, interkom, Telegram, SMTP dan sinyal berkala |
| Perangkat tambahan | Servo, lampu, relai, GNSS, telemetri CSV dan SRT, kendali RC, papan pendamping, UART serta fotogrametri |

Banyak fitur tambahan dinonaktifkan secara bawaan untuk menghemat memori. Papan, pin, pustaka dan sakelar kompilasi menentukan fitur yang tersedia. [Lihat daftar kebutuhan setiap modul](docs/PANDUAN.md).

**Bagaimana AI digunakan?** Kamera mendeteksi perubahan antarbingkai tanpa model terlatih. Pada ESP32-S3, `INCLUDE_TINYML` dapat mengaktifkan penyaringan tambahan dengan model Edge Impulse milik pengguna. Paket ini tidak menyertakan model pengenal orang atau wajah.

## Pengembangan dan asal kode

| Lokasi | Isi |
| --- | --- |
| [AI-CCTV-IoT.h](AI-CCTV-IoT.h) | Model papan, fitur opsional, port dan pilihan pustaka |
| [src](src) | Firmware kamera, sensor, penyimpanan, jaringan dan protokol |
| [data](data) | Halaman kamera, halaman pendamping dan JavaScript bersama |
| [uji](uji) | Pemeriksaan kompatibilitas dan pembuatan galeri dengan respons perangkat tiruan |
| [extras](extras) | Materi rujukan dari sumber asal, contoh DFPlayer dan tabel partisi |

Proyek praktikum semester lima ini dikembangkan oleh [hairift](https://github.com/hairift) dari [ESP32-CAM_MJPEG2SD](https://github.com/s60sc/ESP32-CAM_MJPEG2SD) karya **s60sc dan para kontributor**. [Impor awal](https://github.com/hairift/CCTV-IoT/tree/37c54a475676a582e425fce1d4871b7f56de3f5c) menyimpan salinan sumber yang dipakai. Referensi konsep perangkat adalah [video Max Imagination](https://www.youtube.com/watch?v=Ul0h5Maeoeg).

Edisi ini menambahkan identitas visual, pelokalan Indonesia, tata letak responsif, dokumentasi dan pengujian. Nama antarmuka pustaka, parameter protokol, beberapa pengenal internal serta pesan diagnostik teknis masih memakai istilah asal. Versi rilis proyek berbeda dari versi basis firmware yang ditampilkan perangkat.

Lisensi tetap [GNU Affero General Public License versi 3](LICENSE). Pertahankan pemberitahuan hak cipta dan sediakan akses ke kode sumber yang sesuai bagi pengguna jaringan ketika mendistribusikan atau menjalankan versi modifikasi. Tautan **Sumber** tersedia di kedua halaman perangkat.
