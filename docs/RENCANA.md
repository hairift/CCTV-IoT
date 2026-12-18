# Rencana modifikasi dan aturan kerja

## Tujuan

Menyiapkan AI-CCTV-IoT untuk praktikum semester lima dengan tetap memakai alur perekaman, pemutaran, deteksi gerak, komunikasi dan penyimpanan dari ESP32-CAM_MJPEG2SD 10.10.5. Versi konfigurasi tetap 44.

## Tahapan dan bukti

| Tahap | Kriteria pemeriksaan | Bukti |
| --- | --- | --- |
| Simpan sumber | Salinan asli terpisah, lisensi dan atribusi utuh | [Impor awal](https://github.com/hairift/CCTV-IoT/tree/37c54a475676a582e425fce1d4871b7f56de3f5c) |
| Sesuaikan sketch | Nama folder sama dengan nama berkas utama. Aset diambil dari repositori ini | [Sketch](../AI-CCTV-IoT.ino) dan [konstanta](../src/appGlobals.h) |
| Lokalkan | Pertahankan nilai bawaan, format AVI, nama parameter, urutan pilihan, pin dan sakelar kompilasi | [Uji kompatibilitas](../uji/kompatibilitas.py) |
| Rancang antarmuka | Kamera dan papan bantu memiliki navigasi, logo serta tampilan ponsel. Akses Wi-Fi dan OTA tetap tersedia | [Galeri](GALERI.md) |
| Verifikasi | Kompilasi profil utama, uji interaksi peramban dengan data tiruan, catat hasil dan keterbatasan | [Pengujian](PENGUJIAN.md) |
| Publikasikan | Periksa isi arsip, kredensial, lisensi, tag dan tautan sumber | [Rilis](https://github.com/hairift/CCTV-IoT/releases) |
| Validasi lapangan | Uji kamera, kartu SD, daya dan periferal pada papan yang digunakan | Belum diuji pada perangkat fisik |

## Prompt untuk modifikasi berikutnya

> Kerjakan perubahan di atas salinan AI-CCTV-IoT yang ada. Baca README, dokumentasi pengujian dan modul terkait sebelum menyunting. Telusuri alur dari kontrol web sampai fungsi firmware dan responsnya. Gunakan bahasa Indonesia untuk penjelasan, komentar, nama variabel baru dan tampilan. Pertahankan API pustaka, nama fungsi Arduino, pengenal HTML yang dipakai skrip, protokol, kunci JSON, konfigurasi, identitas NVS dan format berkas. Jangan mengganti fungsi perangkat dengan demonstrasi atau membuang modul yang sedang dinonaktifkan. Jangan menyimpan sandi, token atau kunci privat dalam Git. Pertahankan AGPL-3.0 dan atribusi. Uji perbedaan terhadap sumber, kompilasi profil sasaran, cek tampilan komputer serta ponsel dan perbarui dokumentasi. Tandai simulasi dengan jelas. Pisahkan hasil kompilasi, pengujian peramban dan bukti dari perangkat. Laporkan perubahan, risiko dan pengujian yang belum dilakukan.
