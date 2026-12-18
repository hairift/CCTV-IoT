
/*
* Fitur yang dapat diubah pengguna
*
* s60sc 2026
*/

#pragma once

/**************************************************************************
 Aktifkan hanya satu model kamera ESP32 atau ESP32S3 di bawah ini
 Pemilihan model yang salah dapat menyebabkan konflik pin dan kegagalan perangkat
***************************************************************************/

// Papan kamera ESP32 pengguna
#if defined(CONFIG_IDF_TARGET_ESP32)
#define CAMERA_MODEL_AI_THINKER
//#define CAMERA_MODEL_WROVER_KIT
//#define CAMERA_MODEL_ESP_EYE 
//#define CAMERA_MODEL_M5STACK_PSRAM 
//#define CAMERA_MODEL_M5STACK_V2_PSRAM 
//#define CAMERA_MODEL_M5STACK_WIDE 
//#define CAMERA_MODEL_M5STACK_ESP32CAM
//#define CAMERA_MODEL_M5STACK_UNITCAM
//#define CAMERA_MODEL_TTGO_T_JOURNAL
//#define CAMERA_MODEL_ESP32_CAM_BOARD
//#define CAMERA_MODEL_TTGO_T_CAMERA_PLUS
//#define CAMERA_MODEL_UICPAL_ESP32
//#define AUXILIARY

// Papan kamera ESP32S3 pengguna
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
#define CAMERA_MODEL_ESP32_S3_CAM
//#define CAMERA_MODEL_ESP32S3_CAM_V1_2
//#define CAMERA_MODEL_FREENOVE_ESP32S3_CAM
//#define CAMERA_MODEL_XIAO_ESP32S3
//#define CAMERA_MODEL_NEW_ESPS3_RE1_0
//#define CAMERA_MODEL_M5STACK_CAMS3_UNIT
//#define CAMERA_MODEL_ESP32S3_EYE 
//#define CAMERA_MODEL_ESP32S3_CAM_LCD
//#define CAMERA_MODEL_DFRobot_FireBeetle2_ESP32S3
//#define CAMERA_MODEL_DFRobot_Romeo_ESP32S3
//#define CAMERA_MODEL_XENOIONEX
//#define CAMERA_MODEL_Waveshare_ESP32_S3_ETH
//#define CAMERA_MODEL_DFRobot_ESP32_S3_AI_CAM
//#define AUXILIARY

#elif defined(CONFIG_IDF_TARGET_ESP32S2)
#define AUXILIARY
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
#define AUXILIARY
#else 
#error "ESP type not implemented"
#endif

/***************************************************************
  Fitur opsional dinonaktifkan untuk menghemat memori 
  Ubah false menjadi true untuk menyertakan fitur tertentu
***************************************************************/
#define INCLUDE_DRONE false // Belum diimplementasikan

#if INCLUDE_DRONE
  #define GY91_ORIENTATION 3 // Orientasi GY91. Depan = 0, kanan = 1, belakang = 2, kiri = 3
  #define USE_SECURE true // ESP-NOW memakai enkripsi jika true dan teks biasa jika false.
  // Ganti ESPNOW_PSK_BYTES dengan kunci pribadi sebelum menggunakan ESP-NOW.
  #define ESPNOW_PSK_BYTES { \
    0xA9, 0x69, 0xA5, 0x22, 0x8B, 0xA4, 0xF6, 0xEA, 0x01, 0x67, 0xCE, 0x03, 0xD0, 0xFE, 0x87, 0x13, \
    0x3C, 0x23, 0x59, 0x22, 0xCC, 0x36, 0x5A, 0x8D, 0xAC, 0x97, 0x14, 0x01, 0x0A, 0x5D, 0xB0, 0xB9 }

#else
#define INCLUDE_FTP_HFS false // Unggah berkas melalui FTP atau HTTPS
#define INCLUDE_TGRAM false   // Antarmuka bot Telegram
#define INCLUDE_AUDIO false   // Mikrofon dan pengeras suara
#define INCLUDE_PERIPH false  // Servo, PIR dan periferal lain
#define INCLUDE_SMTP false    // Pengiriman surel
#define INCLUDE_MQTT false    // Protokol MQTT
#define INCLUDE_HASIO false   // Penemuan perangkat Home Assistant. Memerlukan INCLUDE_MQTT.

#define INCLUDE_CERTS false   // Sertifikat untuk server HTTPS
#define INCLUDE_UART false    // Koneksi UART ke ESP32 pendamping
#define INCLUDE_TELEM false   // Pengumpulan data waktu nyata. Memerlukan INCLUDE_I2C.
#define INCLUDE_WEBDAV false  // Protokol WebDAV
#define INCLUDE_EXTHB false   // Kirim sinyal berkala ke server jarak jauh
#define INCLUDE_PGRAM false   // Fotogrametri. Memerlukan INCLUDE_PERIPH.
#define INCLUDE_MCPWM false   // Kendali motor DC bersikat. Memerlukan INCLUDE_PERIPH.
#define INCLUDE_RTSP false    // Siaran RTSP. Pasang ESP32-RTSPServer.
#define INCLUDE_DS18B20 false // Memerlukan INCLUDE_PERIPH, OneWire dan DallasTemperature.
#define INCLUDE_GNSS false    // Memerlukan INCLUDE_PERIPH dan SparkFun_u-blox_GNSS_v4.h.
#define INCLUDE_AF false      // Fokus otomatis OV5640. Pasang OV5640_Auto_Focus_for_ESP32_Camera.
#define INCLUDE_NEW_JPG false // Pasang esp_new_jpg untuk mempercepat pemrosesan dengan penggunaan memori lebih besar.
#define INCLUDE_I2C false     // Dukungan periferal I2C

// Jika INCLUDE_I2C aktif, pilih perangkat yang dipakai dan pasang pustaka yang diperlukan.
#define USE_SSD1306 false  // Pasang esp8266-oled-ssd1306
#define USE_BMx280 false   // Untuk BMP280 dan BME280, pasang SparkFun_BME280.
#define USE_MPU false      // Untuk MPU6050 atau MPU9250. MPU9250 memerlukan MPU9250_WE.
#define USE_DS3231 false   // Pasang Makuna Rtc.
#define USE_LCD1602 false  // Tanpa pustaka tambahan
#define USE_VL53L1X false  // Pasang SparkFun_VL53L1X_4m_Laser_Distance_Sensor.


// Gunakan pustaka Arduino dari Edge Impulse untuk menyaring hasil deteksi gerak.
// Latih model di Edge Impulse Studio.
// Pilih perangkat sasaran Espressif ESP-EYE.
// Ekspor model sebagai pustaka Arduino.
// Ekstrak arsip ke folder pustaka Arduino.
// Untuk menyertakan model saat kompilasi, sesuaikan kedua baris berikut.
#define INCLUDE_TINYML false  // Ubah menjadi true.
#define TINY_ML_LIB "your_impulse_edge_library.h" // Ganti dengan nama berkas header model Anda.
// Aktifkan pembelajaran mesin melalui pengaturan gerakan pada halaman web.

#endif // !INCLUDE_DRONE

/**************************************************************************/

#define ALLOW_SPACES false  // Izinkan spasi pada nilai dalam configs.txt jika true.

// Port server web
#define HTTP_PORT 80 // Akses tanpa enkripsi
#define HTTPS_PORT 443 // Akses terenkripsi

#define USE_IP6 false // Jika true, gunakan IPv6 saat tersedia. Jika tidak, gunakan IPv4.

#include "src/appGlobals.h"
