# Pengujian kandidat rilis 1.0.0-rc.1

[Beranda](../README.md) · [Galeri](GALERI.md) · [Panduan](PANDUAN.md)

## Hasil pada 18 Desember 2026

| Pemeriksaan | Hasil | Batas pengujian |
| --- | --- | --- |
| Arduino CLI, Arduino-ESP32 3.3.7 | Kompilasi dan penautan berhasil | ESP32 Dev Module, AI Thinker, PSRAM aktif, Minimal SPIFFS, fitur bawaan |
| Ruang program | 1.548.545 dari 1.966.080 bita (78%) | Ukuran menurut Arduino CLI |
| Variabel global | 97.872 dari 327.680 bita (29%) | Tersisa 229.808 bita sebelum alokasi saat berjalan |
| Konfigurasi | 221 entri cocok | Nama, nilai awal, kelompok, jenis dan urutan pilihan |
| Kunci perintah | 154 di appSpecific.cpp dan 84 di prefs.cpp cocok | Cabang yang memakai murmur3_32 |
| Antarmuka kamera | 228 ID unik dan 141 kontrol lama tersedia | Termasuk opsi menu |
| Papan pendamping | 73 ID unik dan 33 kontrol lama tersedia | Antarmuka web saja |
| Chrome dengan Playwright | 37 tangkapan layar, tanpa galat JavaScript yang tidak tertangani atau lebar halaman melebihi layar | Layar 1360 dan 390 piksel, halaman bawaan firmware pada 1024 piksel |

Kompilasi menggunakan kode firmware lokal. Setelah kompilasi dimulai, beberapa komentar diperbaiki. Pemeriksaan terhadap salinan Arduino memastikan baris kode dan nomor baris modul tetap sama. Seluruh uji web memakai respons HTTP dan WebSocket tiruan. Pola warna memeriksa penempatan gambar serta perpindahan antartampilan. Pengujian ini tidak mengukur FPS kamera, keutuhan berkas AVI, stabilitas Wi-Fi atau akurasi klasifikasi.

## Mengulangi pengujian

Jalankan dari akar folder bernama `AI-CCTV-IoT`. Pasang Arduino CLI dan paket papan ESP32 versi 3.3.7 untuk kompilasi. Untuk uji peramban gunakan Python 3.11 atau lebih baru dan Google Chrome. Uji kompatibilitas memerlukan riwayat Git yang memuat [impor awal](https://github.com/hairift/CCTV-IoT/commit/37c54a475676a582e425fce1d4871b7f56de3f5c).

```sh
arduino-cli compile --fqbn esp32:esp32:esp32:PSRAM=enabled,PartitionScheme=min_spiffs .
python uji/kompatibilitas.py
python -m pip install "playwright>=1.48"
python uji/pratinjau.py
```

Skrip pratinjau mengganti berkas PNG di `docs/pratinjau`. Pengujian menekan tombol siaran, rekam, foto dan pemutaran, menavigasi panel, memeriksa pengaturan jaringan serta menambah, memperbarui dan menghapus kamera simulasi. Perintah berhenti diperiksa pada kanal WebSocket tiruan. Formulir Wi-Fi, OTA dan pemulihan dirender tanpa mengunggah apa pun ke perangkat.

## Pemeriksaan perangkat sebelum rilis stabil

Catat model papan, sensor, catu daya, ukuran SD, versi firmware dan hasil setiap langkah. Gunakan kartu uji dengan data yang sudah dicadangkan.

- [ ] Pastikan PSRAM, kamera dan kartu terdeteksi setelah tiga kali mulai dari keadaan mati.
- [ ] Sambungkan melalui AP, simpan pengaturan jaringan dan periksa koneksi ulang setelah daya diputus.
- [ ] Tampilkan VGA selama 10 menit. Catat FPS, memori bebas, suhu dan putus sambung.
- [ ] Rekam minimal 30 detik. Putar di peramban, unduh dan cocokkan durasi AVI pada pemutar lain.
- [ ] Uji perubahan cahaya, gerak nyata dan area kosong. Catat alarm benar, keliru dan terlewat.
- [ ] Coba selang waktu dan rekam kontinu secara terpisah. Periksa batas durasi, pergantian berkas dan ruang SD.
- [ ] Uji pembaruan aset serta pemulihan dengan salinan firmware sebelumnya di tangan.
- [ ] Kompilasi tiap profil tambahan yang dibutuhkan, termasuk S3 dan pendamping. Uji sensor, I2C, suara, MQTT, notifikasi, RTSP, UART dan periferal dengan perangkat yang sesuai.
- [ ] Jika memakai TinyML, ukur hasil dengan model terlatih dan data uji yang terpisah dari data latih.

## Berkas rilis

- `AI-CCTV-IoT-v1.0.0-rc.1.zip` memuat sumber dalam folder yang langsung dikenali Arduino IDE.
- `AI-CCTV-IoT-web-v1.0.0-rc.1.zip` memuat folder `data` untuk kartu SD.
- `AI-CCTV-IoT-AI-Thinker-OTA-v1.0.0-rc.1.bin` merupakan aplikasi untuk OTA pada perangkat dengan profil dan partisi yang sama. Gunakan sumber untuk pemasangan pertama atau papan lain. Berkas OTA tidak berisi bootloader atau tabel partisi.
- `SHA256SUMS.txt` berisi sidik SHA-256 untuk memeriksa unduhan.
