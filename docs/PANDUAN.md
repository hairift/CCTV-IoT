# Panduan perangkat dan fitur

[Beranda](../README.md) · [Galeri](GALERI.md) · [Pengujian](PENGUJIAN.md)

## 1. Pilih perangkat

Untuk demonstrasi pertama, gunakan ESP32-CAM AI Thinker dengan sensor OV2640, PSRAM, kartu microSD dan pemrogram USB yang sesuai. Jalankan kamera tunggal dahulu. Tambahkan satu periferal setiap kali dan catat perubahan laju bingkai, memori bebas dan suhu.

| Sasaran | Pilihan di AI-CCTV-IoT.h | Catatan |
| --- | --- | --- |
| ESP32 standar | `CAMERA_MODEL_AI_THINKER` | Bawaan untuk target ESP32. Pilih ESP32 Dev Module, PSRAM aktif dan Minimal SPIFFS. |
| ESP32-S3 | `CAMERA_MODEL_ESP32_S3_CAM` | Bawaan untuk target S3. Sesuaikan jenis PSRAM dan kapasitas flash pada modul. Sumber awal menyarankan partisi 8 MB dengan SPIFFS atau 16 MB dengan aplikasi 3 MB. |
| Freenove ESP32-S3 | `CAMERA_MODEL_FREENOVE_ESP32S3_CAM` | Nonaktifkan model S3 bawaan sebelum mengaktifkan pilihan ini. |
| XIAO ESP32-S3 | `CAMERA_MODEL_XIAO_ESP32S3` | Periksa pemetaan pin kamera, SD dan mikrofon. |
| M5Stack Unit CamS3 | `CAMERA_MODEL_M5STACK_CAMS3_UNIT` | Sensor PY260 mempunyai pengaturan gambar tersendiri. |
| Papan pendamping | `AUXILIARY` | ESP32-S2 dan ESP32-C3 otomatis memakai mode ini. ESP32-C3 tidak mendukung MCPWM untuk motor DC bersikat. |

Daftar lengkap ada di [pemilih papan](../AI-CCTV-IoT.h) dan [peta pin](../src/camera_pins.h). Aktifkan **satu** model sesuai papan. Periksa kecocokan modul, kamera, pin dan catu daya pada dokumentasi pabrik sebelum merangkai. Jangan memakai peta pin AI Thinker untuk papan lain tanpa pemeriksaan.

Untuk OV5640, utamakan ESP32-S3 dan gunakan resolusi di atas FHD terutama untuk foto. Periksa suhu dan spesifikasi catu sensor ketika mengganti OV2640 dengan OV3660 atau OV5640. Fokus otomatis memerlukan modul yang mendukungnya, pustaka tambahan serta `INCLUDE_AF`.

## 2. Pasang dan sambungkan

1. Gunakan folder bernama `AI-CCTV-IoT` agar Arduino IDE mengenali sketch. Buka [AI-CCTV-IoT.ino](../AI-CCTV-IoT.ino). Basis proyek mensyaratkan Arduino-ESP32 setidaknya 3.1.1. Profil pengujian menggunakan 3.3.7.
2. Pilih model, PSRAM dan partisi. Biarkan fitur tambahan nonaktif untuk percobaan pertama. Kompilasi, pilih port papan, lalu unggah lewat pemrogram yang sesuai.
3. Siapkan microSD yang dapat dibaca papan. Agar pemasangan tidak bergantung pada internet, salin isi [data](../data) ke folder `/data` di akar kartu. Struktur yang benar adalah `/data/MJPEG2SD.htm`, `/data/Auxil.htm` dan `/data/common.js`. Jangan membuat folder `/data/data`.
4. Nyalakan kamera dengan kartu terpasang. Pada pemasangan baru, cari jaringan bernama `ESP-CAM_MJPEG_...`. Buka [192.168.4.1](http://192.168.4.1) lalu pilih SSID, masukkan kata sandi dan tekan **Hubungkan**. Setelah kamera memulai ulang, hubungkan kembali komputer ke jaringan yang sama.
5. Cari alamat kamera di monitor serial atau daftar klien perute. Bila mDNS tersedia, coba `http://<nama-host>.local`. Buka **Akses perangkat**, atur nama, zona waktu dan autentikasi. Contoh zona waktu POSIX untuk WIB adalah `WIB-7`, WITA `WITA-8` dan WIT `WIT-9`.
6. Tekan **Simpan** jika perubahan perlu bertahan setelah listrik dimatikan. Mulai ulang setelah mengubah jaringan. Periksa waktu kamera sebelum merekam karena nama folder dan berkas mengikuti jam perangkat.

Firmware membuat `configs.txt` dan menyimpan sandi di NVS. Ketika aset belum ada, perangkat mencoba mengambil halaman yang diperlukan dan JavaScript dari cabang `main` repositori ini. Berkas lama yang sudah terisi dapat tetap dipakai. Untuk migrasi, cadangkan kartu dan konfigurasi, ganti ketiga aset web sebagai satu paket, lalu segarkan tembolok peramban. Jangan menimpa `configs.txt` dengan konfigurasi milik papan lain.

## 3. Pantau, rekam dan putar

**Mulai siaran** menampilkan MJPEG. **Ambil foto** meminta satu JPEG. Tombol pada gambar mengatur ukuran, rotasi, layar penuh, penyimpanan tangkapan dan penutupan tampilan. Bila gambar tersendat, mulai dari VGA dan turunkan FPS. Ukuran JPEG, kerumitan pemandangan, kecepatan kartu, jaringan dan memori menentukan laju nyata.

Kamera menggabungkan bingkai JPEG ke dalam AVI. Tekan **Rekam**, tunggu melewati durasi minimum dan pilih **Akhiri rekaman**. Hentikan siaran sebelum memutar rekaman. Buka **Rekaman dan berkas**, pilih hari, lalu pilih AVI dan tekan **Putar video**. Gunakan **Unduh** untuk menyimpan salinan dan menguji hasilnya pada pemutar seperti VLC.

| Mode | Cara memakai | Perilaku |
| --- | --- | --- |
| Manual | Tekan Rekam lalu Akhiri rekaman | Pengguna menentukan waktu mulai dan selesai. |
| Gerakan | Aktifkan Deteksi gerakan dan Rekam gerakan | Kamera membandingkan sampel bingkai. Rekaman yang terlalu singkat dapat dibuang. |
| Selang waktu | Aktifkan Selang waktu dan atur jeda, durasi serta FPS pemutaran | Dapat berjalan bersama deteksi gerak. Nama rekaman berakhir dengan `_T.avi`. |
| Kontinu | Atur Rekam kontinu dalam menit, simpan dan mulai ulang | Berkas berurutan berakhiran `_C.avi`. Deteksi gerak dinonaktifkan selama mode ini berjalan. Nilai nol mematikannya. |

Selang waktu dan rekam kontinu tidak dapat digunakan bersamaan. Contoh nama berkas selang waktu adalah `20200130_201015_VGA_15_60_T.avi`.

**Kapasitas kartu.** Di Pengaturan → Lainnya, tentukan ambang ruang kosong dan tindakan saat kartu hampir penuh. Pilih apakah sistem mengabaikan batas, menghapus folder terlama atau mengunggah lebih dahulu. Cadangkan rekaman penting. Periksa tujuan unggahan sebelum mengaktifkan penghapusan otomatis. Format ulang, hapus berkas, hapus NVS dan muat ulang data merupakan tindakan berbeda.

## 4. Kalibrasi deteksi dan AI

1. Pasang kamera pada posisi tetap. Mulai dari VGA. Aktifkan **Lihat gerakan**, lalu mulai siaran. Bandingkan tampilan saat area kosong dan ketika seseorang melintas. [Contoh visual dari proyek asal](../extras/motion.png) memperlihatkan piksel perubahan.
2. Di **Pengaturan → Gerakan**, sesuaikan zona atas dan bawah untuk mengecualikan jalan atau pepohonan. Naikkan kepekaan jika objek terlewat. Bila perubahan cahaya memicu terlalu banyak rekaman, sesuaikan ambang piksel, jumlah bingkai berurutan dan jeda tanpa gerak.
3. Periksa peralihan siang dan malam. Perubahan resolusi dapat menimbulkan gerakan semu selama sensor menyesuaikan diri. Dokumentasi asal menyebut keterbatasan dekoder untuk deteksi di atas SXGA.
4. Catat jumlah kejadian terdeteksi, terlewat, dan alarm palsu pada kondisi terang serta redup. Ulangi dengan pengaturan yang sama agar hasil bisa dibandingkan.

[Deteksi dasar](../src/motionDetect.cpp) menggunakan perbedaan citra. **Model AI tidak dibundel.** Untuk klasifikasi tambahan, gunakan ESP32-S3, siapkan model citra 96 × 96 skala abu-abu atau RGB melalui Edge Impulse dan ekspor sebagai pustaka Arduino. Pasang pustaka tersebut, aktifkan `INCLUDE_TINYML`, ubah `TINY_ML_LIB` menjadi nama header model, lalu kompilasi ulang. Periksa urutan kelas karena kode membaca skor klasifikasi indeks nol. Aktifkan pembelajaran mesin dan atur probabilitas minimum. Bandingkan kinerja dengan deteksi dasar. [Contoh konfigurasi pelatihan](../extras/TinyML.png).

## 5. Jaringan dan penyimpanan jarak jauh

- **Wi-Fi dan Ethernet.** Pilih jaringan pada Akses perangkat. Untuk ESP32-S3 yang sesuai, gunakan Ethernet bawaan atau W5500 dengan pin SPI yang benar. Mode Ethernet mematikan Wi-Fi dan tidak membuka formulir AP. Mode Eth+AP mengaktifkan jaringan tambahan. Hindari membuka dua sesi kendali bersamaan.
- **HTTPS.** Aktifkan `INCLUDE_CERTS`. Siapkan alamat tetap dan sertifikat sesuai nama atau IP perangkat. Lihat [contoh di firmware](../src/setupAssist.cpp). Unggah `servercert.pem` dan `prvtkey.pem` ke perangkat, lalu aktifkan HTTPS pada pengaturan akses. Lindungi kunci privat. Jika sertifikat salah dan halaman tidak dapat dibuka, pulihkan berkas melalui kartu SD.
- **FTP dan HTTPS.** Dengan `INCLUDE_FTP_HFS`, isi alamat, port, akun, direktori dan pilihan layanan di Akses perangkat. Uji satu berkas sebelum mengaktifkan unggahan otomatis. Aktifkan FTPS jika server mendukungnya.
- **WebDAV.** Aktifkan `INCLUDE_WEBDAV`. Di Windows gunakan `\\<alamat-ip>\webdav` melalui WebClient. Pada klien lain gunakan jalur `/webdav`. [Contoh akses](../extras/webdav.png).
- **Pusat kamera.** Aktifkan tab di Pengaturan → Lainnya. Tambah IP kamera, pilih gambar untuk membuka kameranya dan gunakan Perbarui untuk mengambil gambar baru. Daftar disimpan di peramban. Menghapus entri dari daftar tidak menghapus berkas pada kamera.
- **Sinyal berkala.** `INCLUDE_EXTHB` mengaktifkan pengiriman status JSON ke layanan seperti EspSee. Isi domain, URI, port dan token bila diperlukan. Periksa penerima data sebelum mengaktifkannya.
- **Akses luar jaringan.** Utamakan jaringan privat. Hindari membuka port kamera langsung ke internet. Lindungi akses ke rekaman dan gunakan kamera hanya di tempat yang diizinkan.
## 6. NVR, suara dan telemetri

**HTTP.** Dengan `INCLUDE_RTSP` nonaktif, buka Pengaturan → Siaran dan aktifkan jenis aliran yang diperlukan. Simpan, mulai ulang dan tambahkan alamat ke perekam jaringan (NVR).

| Jalur setelah alamat kamera | Hasil |
| --- | --- |
| `/sustain?video=1` | Video MJPEG |
| `/sustain?audio=1` | Audio WAV bila mikrofon aktif |
| `/sustain?srt=1` | Takarir waktu atau telemetri |
| `/control?still=1` | Foto JPEG |

Video, audio dan takarir HTTP memakai aliran terpisah. Sinkronisasi mungkin diperlukan di sisi perekam. Untuk RTSP, pasang [ESP32-RTSPServer](https://github.com/rjsachse/ESP32-RTSPServer) versi 1.3.1 atau lebih baru sesuai dokumentasi sumber, aktifkan `INCLUDE_RTSP` dan kompilasi ulang. Pilih video, audio dan takarir yang dibutuhkan, simpan lalu mulai ulang. Gunakan `rtsp://<alamat-kamera>:<port>`. Mulai dari satu klien. Penggunaan banyak klien dan multicast perlu diuji terhadap kapasitas jaringan.

**Audio.** Aktifkan `INCLUDE_AUDIO`. Contoh mikrofon I2S adalah INMP441, yang memerlukan tiga pin. Untuk mikrofon PDM pada S3, gunakan dua pin dan atur SCK ke -1. Atur penguatan mikrofon serta volume penguat melalui Kendali kamera. Nilai nol mematikan fungsi terkait. Format dasar audio adalah PCM mono 16 bit pada 16 kHz. Perekaman audio membebani ESP32 biasa.

**Interkom.** Gunakan S3 dengan mikrofon, penguat I2S dan pengeras suara. Periksa pin pewaktu yang dibagi. Berikan izin mikrofon di peramban saat diperlukan. Jauhkan pengeras suara dari mikrofon untuk mengurangi umpan balik.

**Telemetri.** Aktifkan `INCLUDE_I2C`, `INCLUDE_TELEM` dan makro sensor yang sesuai. Buka [telemetry.cpp](../src/telemetry.cpp) untuk menyesuaikan data BMP280 atau MPU9250. Aktifkan perekaman telemetri dan atur intervalnya. Berkas CSV dan SRT mengikuti nama AVI. Pertahankan ketiganya dalam satu folder agar pemutar dapat menemukan takarir. Penghapusan dan unggahan rekaman juga dapat mencakup data pendamping.

## 7. Integrasi

| Fitur | Makro kompilasi | Pengaturan setelah unggah |
| --- | --- | --- |
| Telegram | `INCLUDE_TGRAM` | Siapkan bot melalui BotFather. Isi token dan ID obrolan, aktifkan bot serta batasi peringatan harian. Batas unggahan yang diterapkan kode adalah 50 MB. |
| Surel | `INCLUDE_SMTP` | Isi host, port, akun, sandi aplikasi dan penerima. Pilih salah satu antara surel dan Telegram untuk menghemat memori TLS. |
| MQTT | `INCLUDE_MQTT` | Isi peladen, port, akun jika diperlukan dan awalan topik. Aktifkan koneksi lalu periksa log. |
| Home Assistant | `INCLUDE_MQTT` dan `INCLUDE_HASIO` | Aktifkan penemuan perangkat MQTT. Periksa status gerakan dan gambar yang dikirim saat ada peristiwa. |

Contoh topik dengan awalan bawaan dapat menggunakan `homeassistant/sensor/<nama-host>/state` untuk status dan `homeassistant/sensor/<nama-host>/cmd` untuk perintah. Periksa nama topik yang dipakai perangkat. Contoh nilai perintah adalah `fps=10`. Kunci perintah tetap sama dengan protokol sumber.

Contoh lama dari kontributor tersedia untuk [Telegram](../extras/telegram.png) dan [Home Assistant](../extras/hasio_device.png). Jangan masukkan sandi, token, lokasi privat maupun rekaman orang lain ke repositori publik.

## 8. Sensor, papan kedua dan kendali

**Periferal.** Aktifkan `INCLUDE_PERIPH` untuk PIR, servo, relai dan lampu. Petakan pin melalui Pengaturan → Periferal. Pemicu aktif tinggi dapat berasal dari PIR, radar atau perangkat lain yang cocok dengan masukan papan. Periksa keadaan pin saat sensor diam. Uji putaran servo pada kisaran sempit dahulu.

**I2C.** Aktifkan `INCLUDE_I2C` dan pilih perangkat melalui `USE_*`. Periksa alamat sebelum berbagi jalur. SDA dan SCL kamera dapat dipakai bersama atau diganti dengan pasangan lain. [Foto rujukan AI Thinker](../extras/I2C.jpg) berasal dari proyek awal. Peta pin berbeda antarproduk.

| Perangkat | Pilihan | Pustaka tambahan yang disebut sumber |
| --- | --- | --- |
| SSD1306 | `USE_SSD1306` | esp8266-oled-ssd1306 |
| BMP280 atau BME280 | `USE_BMx280` | SparkFun_BME280 |
| MPU6050 atau MPU9250 | `USE_MPU` | MPU9250_WE untuk MPU9250 |
| DS3231 | `USE_DS3231` | Makuna Rtc |
| LCD1602 | `USE_LCD1602` | Dukungan di dalam proyek |
| VL53L1X | `USE_VL53L1X` | SparkFun_VL53L1X_4m_Laser_Distance_Sensor |
| DS18B20 | `INCLUDE_DS18B20` dan `INCLUDE_PERIPH` | OneWire dan DallasTemperature |
| GNSS | `INCLUDE_GNSS` dan `INCLUDE_PERIPH` | SparkFun_u-blox_GNSS_v4 |

**Papan pendamping.** Pilih hanya `AUXILIARY` di blok model pada papan kedua. Mode ini tidak memerlukan kamera, kartu SD atau PSRAM. Hubungkan melalui IP pendamping atau aktifkan `INCLUDE_UART` pada kedua papan. Untuk UART, sambungkan TX ke RX, RX ke TX dan satukan GND. Atur pin pada kedua antarmuka. Atur servo, motor dan meja putar di papan yang terhubung langsung ke perangkat itu.

**Kendali jarak jauh.** Aktifkan kendali pada Pengaturan → Periferal dan mulai ulang. Untuk motor DC bersikat gunakan `INCLUDE_MCPWM` bersama `INCLUDE_PERIPH`. Sesuaikan servo kemudi atau motor kiri dan kanan, lampu, batas laju, arah dan waktu tunggu. Uji dalam keadaan roda bebas dari permukaan. Pastikan kendali berhenti saat koneksi putus. Matikan deteksi gerak saat kamera dipasang pada kendaraan bergerak.

**Fotogrametri.** Aktifkan `INCLUDE_PGRAM` dan `INCLUDE_PERIPH`. Tetapkan pin motor langkah, rasio roda gigi, jumlah foto dan waktu fokus. Gunakan kamera ESP atau rana eksternal. [Modul fotogrametri](../src/photogram.cpp) menggerakkan meja satu putaran dengan jeda pengambilan foto. Pengolahan foto menjadi model tiga dimensi dilakukan secara terpisah.

## 9. Pembaruan dan pemulihan

| Gejala | Langkah pemeriksaan |
| --- | --- |
| Kamera gagal dengan kode 0x105 | Cocokkan model dan peta pin, lalu periksa pemasangan pita kamera ketika daya mati. |
| Kartu SD tidak terbaca | Pastikan kartu terpasang dan bisa dibaca komputer. Cadangkan sebelum mempertimbangkan format. |
| Halaman lama masih muncul | Ganti aset pada kartu, lalu muat ulang tanpa tembolok. Periksa nama dan lokasi ketiga berkas. |
| Unduhan otomatis belum dimulai | Periksa internet, sinkronisasi waktu dan memori bebas. Salin berkas secara manual bila diperlukan. |
| Sering mulai ulang | Periksa catu daya dan log awal. Nonaktifkan modul opsional satu per satu. |
| Tidak ada rekaman | Periksa ruang kosong, ambang malam, durasi minimum dan apakah rekam gerakan aktif. |
| Kendali berwarna redup | Periksa fitur saat kompilasi, penetapan pin dan perangkat yang benar-benar terpasang. |

Untuk OTA, cocokkan target, partisi dan versi aset. Pilih **Unggah OTA** dan berkas yang benar. Pemilihan berkas langsung memulai unggahan. Tunggu hasil sebelum mematikan daya. Jika antarmuka utama tidak tersedia, periksa halaman pemulihan, unduh log dan gunakan pemrogram USB bila perlu. Hindari mengubah konfigurasi saat merekam.
