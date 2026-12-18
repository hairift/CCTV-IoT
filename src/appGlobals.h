// deklarasi MJPEG2SD global
//
// s60sc 2021, 2022, 2024, 2026

/** Jangan mengubah apa pun di sini kecuali Anda tahu apa yang Anda lakukan **/

#pragma once
#ifndef APPGLOBALS_H
#define APPGLOBALS_H

#include "globals.h"
#include "AI-CCTV-IoT.h"

// ESP32-C3 hanya dapat menjadi papan pendamping
#if defined(CONFIG_IDF_TARGET_ESP32C3)
#define AUXILIARY
#endif

#if !defined(CONFIG_IDF_TARGET_ESP32S3) && !defined(CONFIG_IDF_TARGET_ESP32) && !defined(AUXILIARY)
#error "Must select ESP32 or ESP32S3 board for camera"
#endif

#ifndef AUXILIARY
#include "esp_camera.h"
#endif
#include "camera_pins.h"

#define APP_VER "10.10.5"
#define CFG_VER 44 // Penanda versi berkas konfigurasi

#if INCLUDE_DRONE // camDrone.cpp, opticalFlow.cpp, usbDS4.cpp
//// #define ESPNOW_RECEIVER  // Nonaktifkan untuk menguji DS4 lewat USB tanpa ESP-NOW
 #define INCLUDE_DS4 true
 #ifdef ESPNOW_RECEIVER
  #define INCLUDE_USBHOST false
 #else
  #ifndef AUXILIARY
   #define INCLUDE_USBHOST true
  #endif
 #endif // ESPNOW_RECEIVER
#endif // INCLUDE_DRONE

#if INCLUDE_DRONE
 // Periferal spesifik drone
 #define INCLUDE_UART true
 #define INCLUDE_I2C true
 #define USE_VL53L1X false
 #ifdef AUXILIARY
  #define GY91_BACKWARD  // Nonaktifkan jika sumbu X GY-91 menghadap ke depan
  #define USE_MPU true 
  #define USE_BMx280 true
  #define INCLUDE_PERIPH true
  #ifdef ARDUINO_USB_CDC_ON_BOOT
   #define INCLUDE_GNSS false // UART0 dipakai sebagai port USB
  #else
   #define INCLUDE_GNSS true 
  #endif
 #else
  // cam 
  #define INCLUDE_RTSP true 
 #endif // AUXILIARY
#endif // INCLUDE_DRONE

#define NO_WIFI_SLEEP

#define DEBUG_MEM false // Biarkan false
#define FLUSH_DELAY 0 // Untuk menelusuri penyebab kegagalan
#define DBG_ON false // Keluaran diagnostik ESP
#define DBG_LVL ESP_LOG_ERROR // Pilihan tingkat log saat DBG_ON aktif meliputi ESP_LOG_ERROR, ESP_LOG_WARN, ESP_LOG_INFO, ESP_LOG_DEBUG dan ESP_LOG_VERBOSE
#define DOT_MAX 50
#define HOSTNAME_GRP 99

#if defined(AUXILIARY)
#define APP_NAME "ESP-CAM_AUX" // Maksimum 15 karakter
#define INDEX_PAGE_PATH DATA_DIR "/Auxil" HTML_EXT
#elif defined(SIDE_ALARM)
#define APP_NAME "ESP-CAM_SIDE" // Maksimum 15 karakter
#define INDEX_PAGE_PATH DATA_DIR "/SideAl" HTML_EXT
#define NO_SD
#else
#define APP_NAME "ESP-CAM_MJPEG" // Maksimum 15 karakter
#define INDEX_PAGE_PATH DATA_DIR "/MJPEG2SD" HTML_EXT
#define NEED_PSRAM true
#define MIN_PSRAM 2
#endif

#define HTTP_CLIENTS 3 // HTTP(S), WS(S), SSE
#define MAX_STREAMS 4 // Siaran web, pemutaran atau unduhan, beserta NVR, audio dan takarir
#define CAMERA_FB_COUNT 4 // Sediakan penyangga kamera untuk perekaman dan siaran aktif
#define FILE_NAME_LEN 64
#define IN_FILE_NAME_LEN (FILE_NAME_LEN * 2)
#ifdef AUXILIARY
#define JSON_BUFF_LEN (8 * 1024)
#else
#define JSON_BUFF_LEN (32 * 1024) // Harus cukup untuk menampung seluruh nama berkas dalam satu folder
#endif
#define MAX_CONFIGS 230 // Harus melebihi jumlah entri configs.txt
#define MIN_RAM 8 // Ukuran minimum objek di RAM alih-alih PSRAM
#define MAX_RAM 4096 // Ukuran maksimum objek di RAM alih-alih PSRAM
#define TLS_HEAP (64 * 1024) // Heap bebas minimum untuk sesi TLS
#define WARN_HEAP (32 * 1024) // Ambang peringatan sisa heap
#define WARN_ALLOC (16 * 1024) // Ambang peringatan ukuran blok heap bebas terbesar
#define MAX_FRAME_WAIT 1200
#define RGB888_BYTES 3 // Jumlah bita per piksel
#define GRAYSCALE_BYTES 1 // Jumlah bita per piksel
#define EXTHB_LEN 64

#ifdef NO_SD
#define STORAGE LittleFS
#else
#define STORAGE SD_MMC
#endif
#define GITHUB_PATH "/hairift/CCTV-IoT/main"
#define RAMSIZE (1024 * 8) // Gunakan kelipatan ukuran sektor SD (512 atau 1024 bita)
#define CHUNKSIZE (1024 * 4)
#define ISCAM // Kode khusus kamera dalam modul umum

#define AVI_EXT "avi"
#define CSV_EXT "csv"
#define SRT_EXT "srt"
#define AVI_HEADER_LEN 310 // Panjang kepala AVI
#define CHUNK_HDR 8 // Bita per kepala JPEG dalam AVI
#define WAVTEMP "/current.wav"
#define AVITEMP "/current.avi"
#define TLTEMP "/current.tl"
#define TELETEMP "/current.csv"
#define SRTTEMP "/current.srt"

#define DMA_BUFF_LEN 512 // Menentukan ukuran penyangga I2S
#define DMA_BUFF_CNT 4
#define MIC_GAIN_CENTER 3 // Titik tengah

#ifdef CONFIG_IDF_TARGET_ESP32S3 
#define SERVER_STACK_SIZE (1024 * 7)
#define DS18B20_STACK_SIZE (1024 * 2)
#else
#define SERVER_STACK_SIZE (1024 * 4)
#define DS18B20_STACK_SIZE (1024)
#endif
#define STICK_STACK_SIZE (1024 * 4)
#define BATT_STACK_SIZE (1024 * 2)
#define CAPTURE_STACK_SIZE (1024 * 4)
#define EMAIL_STACK_SIZE (1024 * 5)
#define FS_STACK_SIZE (1024 * 4)
#define LOG_STACK_SIZE (1024 * 3)
#define AUDIO_STACK_SIZE (1024 * 4)
#define MICREM_STACK_SIZE (1024 * 2)
#define MQTT_STACK_SIZE (1024 * 4)
#define PING_STACK_SIZE (1024 * 3)
#define PLAYBACK_STACK_SIZE (1024 * 2)
#define SERVO_STACK_SIZE (1024 * 1)
#define SUSTAIN0_STACK_SIZE (1024 * 5)
#define SUSTAINn_STACK_SIZE (1024 * 3)
#define TGRAM_STACK_SIZE (1024 * 5)
#define TELEM_STACK_SIZE (1024 * 4)
#define HB_STACK_SIZE (1024 * 2)
#define UART_STACK_SIZE (1024 * 2)
#define INTERCOM_STACK_SIZE (1024 * 2)
#define SENSOR_STACK_SIZE (1024 * 2)
#define GNSS_STACK_SIZE (1024 * 3)
#define STATUS_STACK_SIZE (1024 * 4)
#define CHECK_STACK_SIZE (1024 * 5)
#define DRONE_STACK_SIZE (1024 * 4)
#define LED_STACK_SIZE (1024 * 2)
#define ESPNOW_STACK_SIZE (1024 * 3)

// prioritas tugas
#define CAPTURE_PRI 6
#define SUSTAIN_PRI 5
#define HTTP_PRI 5
#define STICK_PRI 5
#define AUDIO_PRI 5
#define INTERCOM_PRI 5
#define LOG_PRI 5
#define PLAY_PRI 4
#define TELEM_PRI 3
#define GNSS_PRI 3
#define TGRAM_PRI 1
#define EMAIL_PRI 1
#define FTP_PRI 1
#define MQTT_PRI 1
#define LED_PRI 1
#define SERVO_PRI 1
#define HB_PRI 1
#define UART_PRI 1
#define DS18B20_PRI 1
#define BATT_PRI 1
#define SENSOR_PRI 1
#define STATUS_PRI 1
#define CHECK_PRI 1
#define DRONE_PRI 7
#define ESPNOW_PRI 4

enum class DevStatus : uint8_t { READY, STARTING, FAILURE, Count };  // status perangkat yang ditampilkan oleh LED
enum audioAction {NO_ACTION, UPDATE_CONFIG, RECORD_ACTION, PLAY_ACTION, PASS_ACTION, WAV_ACTION, STOP_ACTION};
enum stepperModel {BYJ_48, BIPOLAR_8mm};

/******************** deklarasi fungsi *******************/

struct mjpegStruct {
  size_t buffLen;
  size_t buffOffset;
  size_t jpegSize;
};

struct fnameStruct {
  uint8_t recFPS;
  uint32_t recDuration;
  uint16_t jumlahBingkai;
};

// fungsi spesifik aplikasi global

void applyFilters();
void applyVolume();
void appShutdown();
void browserMicInput(uint8_t* wsPesan, size_t wsPesanPanjang);
void buildAviHdr(uint8_t FPS, uint8_t jenisBingkai, uint16_t jumlahBingkai, bool apakahTL = false);
void buildAviIdx(size_t ukuranDataData, bool apakahGambar = true, bool apakahTL = false);
size_t buildSubtitle(int srtUrutanNomor, uint32_t jedaSampel);
void buzzerAlert(bool aktifBuzzer);
bool checkAccelMove();
bool checkGeofence(bool apakahSiaga);
int8_t checkPotVol(int8_t penyesuaianVolume);
bool checkSDFiles();
void currentStackUsage();
void displayAudioLed(int16_t sampelAudio);
void finalizeAviIndex(uint16_t jumlahBingkai, bool apakahTL = false);
void finishAudioRecord(bool apakahValid);
float* getBMx280();
float* getGNSSdata();
float* getMPUdata();
void getNocturnal();
uint16_t getTofData(uint8_t pilihanI2C = 0);
mjpegStruct getNextFrame(bool panggilanPertama = false);
bool getPIRval();
bool haveWavFile(bool apakahTL = false);
bool identifyBMx();
bool identifyMPU(char* _mpuModel);
bool initCam();
void intercom();
bool isNight(uint8_t sakelarMalam);
void laserLevel() ;
void micTaskStatus();
void motorSpeed(int kecepatanNilaiSingkat, bool kiriMotor = true);
void openSDfile(const char* berkasSiaran);
void prepAudio();
void prepAviIndex(bool apakahTL = false);
bool prepCam();
bool prepRecording();
void prepTelemetry();
void prepMic();
void prepMotors();
void prepRTSP();
void prepUart();
void setCamPan(int panNilaiSingkat);
void setCamTilt(int tiltNilaiSingkat);
uint8_t setFPS(uint8_t nilaiSingkat);
uint8_t setFPSlookup(uint8_t nilaiSingkat);
void setLamp(DevStatus s);
void setLightsRC(bool lampuKendaliAktif);
void setSteering(int kemudiNilaiSingkat);
void setStepperPin(uint8_t jumlahPin, uint8_t posisiPin);
void setStickTimer(bool mulaiUlangPewaktu, uint32_t jeda = 0);
bool shareI2C(int sdaBerbagi, int sclBerbagi);
void startAudioRecord();
void startHeartbeat();
void startSustainTasks();
bool startTelemetry();
void stepperDone();
void stepperRun(float RPM, float balikPecahan, bool _clockwise, stepperModel iniStepper);
void stopPlaying(const char* reason);
void stopSustainTask(int idTugas);
void stopTelemetry(const char* namaBerkas);
void storeSensorData(bool dariSiaran);
void takePhotos(bool fotoAwal);
void trackSteeering(int kendaliNilaiSingkat, bool pengarah);
float* updateBMx280();
float* updateMPU9250data();
size_t updateWavHeader();
bool waitForFrame();
size_t writeAviIndex(byte* wadahKlien, size_t tampunganUkuranData, bool apakahTL = false);
size_t writeWavFile(byte* wadahKlien, size_t tampunganUkuranData);

#ifndef AUXILIARY
bool checkMotion(camera_fb_t* penampungBingkai, bool statusDataGerakan, bool cahayaTingkatKhusus = false);
void keepFrame(camera_fb_t* penampungBingkai);
#endif

#if INCLUDE_DRONE

enum FlightMode { MODE_HEIGHT_HOLD, MODE_POSITION_HOLD, MODE_HOVER, MODE_STATIONARY };

// Data pengendali DS4 untuk UART dan ESP-NOW
struct AppControllerPacket {
  uint8_t command;   // 'F' mengindikasikan perintah untuk drone
  uint8_t button;    // identifier tombol ditekan
  uint8_t state;     // 1 = pressed / active, 0 = released / inactive
  uint8_t trigger;   // pemicu 0..255
  int8_t stickX;     // tempel X, -128..0..127
  int8_t stickY;     // tempel Y -128..0..127
};
using AppDataPacket = AppControllerPacket;

void appControllerCommand(const AppControllerPacket &p);
bool espNowConnect();
void espNowLinkLost();
void espNowLinkRestored();
bool espNowPrep();
void espNowCommand(const AppDataPacket &p);
void opticalFlow(const uint8_t* currBuff, size_t masukLebar, size_t masukTinggi);
bool prepDrone();
bool prepUSB();
void processControllerCommand(const AppControllerPacket &p);
void releaseDS4inputs();
void setDronePinout();
void setGY91orientation();
void showControllerCommand(const AppControllerPacket &p);
#endif

/******************** deklarasi aplikasi global *******************/

// parameter deteksi gerak
extern int gerakAwalPemeriksaan; // pemeriksaan per detik untuk awal gerak
extern int gerakBerhentiDetik; // detik antara setiap pemeriksaan untuk berhenti, juga menentukan waktu gerak post

// parameter rekaman gerak
extern int deteksiGerakanBingkaiTotal; // urutan min dari bingkai berubah untuk mengkonfirmasi gerak 
extern int deteksiMalamBingkaiTotal; // bingkai kegelapan sequential untuk menghindari pergantian hari / malam
extern int deteksiJumlahZona;
extern int deteksiAwalJalur;
extern int deteksiAkhirJalur; // inclusive
extern int deteksiPerubahanAmbang; // perbedaan min dalam perbandingan piksel untuk mengindikasikan sebuah perubahan
extern bool mlGunakan; // apakah menggunakan ML untuk deteksi gerak, membutuhkan INCLUDE_TINYML bernilai true
extern float mlProbabilitas; // probabilitas minimum (0.0 - 1.0) untuk klasifikasi positif

// catatan waktu berlalu avi independen dari penangkapan gerak, nama berkas memiliki format yang sama seperti avi kecuali berakhir dengan T
extern int tlDetikAntaraBingkaiTotal; // jeda terlalu pendek akan mengganggu kegiatan lain
extern int tlDurasiMenit; // sebuah berkas baru dimulai ketika akhir sebelumnya
extern int tlPemutaranFPS;  // laju untuk memutar selang waktu, min 1 

// status & daerah kontrol 
extern const char* konfigurasiAplikasi;
extern bool otomatisUnggah;
extern bool debugGerakan;
extern bool jalankanPemutaran;
extern bool jalankanPerekaman; // apakah menangkap SD atau tidak
extern bool paksaRekam; // Merekam diaktifkan oleh tombol rec atau slider srishcam
extern uint8_t FPS;
extern uint8_t fsizePenunjuk; // indeks ke dataBingkai[] untuk catatan
extern std::atomic<bool> sedangMerekam;
extern uint8_t lightLevel;
extern uint8_t tingkatLampu;  
extern int penguatanMic;
extern int8_t ampVolume;
extern uint8_t jumlahDetikMinimum; // panjang video min baku (includes waktu stopsecs move)
extern float nilaiGerak;  // pengaturan sensitivitas gerak - min persentase dari perubahan piksel yang membentuk sebuah gerakan
extern uint8_t sakelarMalam; // tingkat putih awal % untuk pergantian malam/hari
extern bool waktuMalam;
extern bool aturAmbilNokturnal;
extern std::atomic<bool> stopPlayback;
extern bool gunakanDeteksiGerak; // Gunakan kamera untuk mendeteksi gerak melalui motionDetect.cpp  
extern uint8_t warnaKedalaman;
extern bool selangWaktuAktif; // aktifkan waktu rekaman selang
extern int dasborKameraAktif; // aktifkan perekaman terus-menerus, dengan jeda yang diberikan
extern int batasBingkai;
extern uint8_t xclkMhz;
extern char modelKamera[];
extern bool jalankanSimpanBingkai;
extern int maksimumPeringatan; // terlalu banyak dapat menyebabkan suspensi akun (hari-hari email)
extern bool gambarSiaran;
extern bool suaraSiaran;
extern bool srtSiaran;
extern uint8_t jumlahAliran;
extern uint8_t gambarAliran;

#ifndef AUXILIARY
extern framesize_t fSMaksimum;
#endif

// buffers
extern uint8_t iSDbuffer[];
extern uint8_t aviKepala[];
extern const uint8_t dcWadah[]; // 00dc
extern const uint8_t wbWadah[]; // 01wb
#ifndef AUXILIARY
struct StreamFrame {
  camera_fb_t* owner;
  uint8_t* data;
  size_t size;
};
bool retainCapturedFrame(camera_fb_t* frame);
void publishStreamFrame(uint8_t taskNum, camera_fb_t* frame);
StreamFrame getStreamFrame(uint8_t taskNum);
void releaseStreamFrame(uint8_t taskNum, StreamFrame frame);
void setStreamFrameActive(uint8_t taskNum, bool active);
void releaseCapturedFrame(camera_fb_t* frame);
#endif
extern uint8_t* jpegGerakan;
extern size_t gerakanJpegPanjang;
extern uint8_t* penyanggaAudio;
extern size_t bitaAudio;
extern char penyanggaSrt[];
extern size_t bitaSrt;
extern size_t maksimumBingkaiTampunganUkuranData;
extern char simpanDataKegagalan[];

// Tambahan pemakaian
extern bool gunakanUart;
extern int uartTxdPin;
extern int uartRxdPin;

// periferal digunakan
extern bool pirGunakan; // true untuk menggunakan PIR atau sensor radar (RCWL-0516) untuk deteksi gerak
extern bool akselerometerGunakan; // true untuk menggunakan MPU6050 atau MPU9250 akselerometer untuk deteksi gerak
extern int akselerometerDerajat; // gerakan accelerometer minimum untuk deteksi gerak
extern bool otomatisLampu; // jika benar dalam konjunsi dengan usePir, menyalakan lampu ketika PIR diaktifkan
extern bool malamLampu;
extern int jenisLampu;
extern int modeLampu;
extern int lampuAktifHi;
extern bool voltGunakan; // true untuk melaporkan pada ADC pin eg untuk baterai
extern bool bangunGunakan;
extern bool gunakanBuzzer; // benar untuk menggunakan bel aktif
extern int buzzerPin; 
extern int durasiBuzzer; 
extern int relayPin;
extern bool relayMode;

// sensors 
extern int pirPin; // jika usePir benar
extern int pinLampu; // jika useLamp benar
extern int lampuKendaliPin;
extern bool telemetriGunakan;
extern int jedaSrt;
extern bool pirNilaiSingkat;

// Pan / Tilt Servos 
extern int servoPanPin; 
extern int servoTiltPin;
// ambient / modul suhu membaca 
extern int ds18b20Pin; // jika INCLUDE_DS18B20 benar
// pemantauan batt 
extern int voltPin; 

// audio
extern bool AudActive;
extern int micSckPin; // I2S SCK 
extern int micSWsPin;  // I2S WS / PDM CLK
extern int micSdPin;  // I2S SD / PDM DAT
extern bool sisaMic;
extern bool spkrSisa; // true untuk menggunakan speaker peramban
extern int mampBckIo; 
extern int mampSwsIo;
extern int mampSdIo;
extern std::atomic<bool> berhentiAudio;
extern std::atomic<audioAction> THIS_ACTION;
extern uint32_t SAMPLE_RATE; // tingkat cuplikan audio
extern SemaphoreHandle_t audioSiapSemafor;

// konfigurasi untuk model servo tertentu, mis untuk SG90
extern int tundaServo;
extern int servoMinimumSudut; // degrees
extern int servoMaksimumSudut;
extern int servoMinimumPulsaLebar; // usecs
extern int servoMaksimumPulsaLebar;
extern int tengahServo;
extern bool SVactive;

// monitor baterai
extern int voltPembagi;
extern float voltRendah;
extern int voltJeda;

// motor stepper
extern bool stepperGunakan;
extern uint8_t stepINpins[];

// Motor dan RC
extern bool gunakanBDC;
extern int motorBalikPin;
extern int motorMajuPin;
extern int motorBalikPinR;
extern int motorMajuPinR;
extern bool lintasanKemudi;
extern int servoKemudiPin;
extern int lampuKendaliRCpin;
extern char AuxIP[];
extern int pwmFrekuensi;
extern int maksimumKemudiSudut;
extern int maksimumBelokKecepatan;
extern int maksimumKerjaSiklus;
extern int minimumKerjaSiklus;
extern bool izinkanMundur;
extern bool otomatisKendali;
extern int tungguWaktu;
extern int detakRC;
extern bool tuasGunakan;
extern int stickzPushPin;
extern int tuasXpin;
extern int tuasYpin;

// Detak Jantung Eksternal
extern bool eksternal_Detak_Aktif;
extern char eksternal_Detak_Domain[]; //Domain detak jantung eksternal/IP  
extern char eksternal_Detak_Uri[];    //Eksternal Heartbeat uri (mis. /mysp32-cam-hub/index.php)
extern int eksternal_Detak_Port;      //Server detak jantung eksternal akan terhubung.  
extern char eksternal_Detak_Token[];  //Tanda auth server Heartbeat eksternal.  

// photogrammetry
extern bool PGactive; 
extern bool jamSistemWise;
extern uint8_t waktuForFokus; // dalam detik
extern uint8_t waktuForFotoTunggal; // dalam detik
extern int ranaPin;
extern int fokusPin;
extern uint8_t fotoSelesai;
extern float rodaGigi;
extern uint8_t nomorUrutOfFoto;
extern float tRPM;
extern bool luarKamera;

// RTSP 
extern int quality; // Variabel untuk menyimpan kualitas untuk bingkai RTSP
extern bool rtspVideo;
extern bool audioRtsp;
extern bool takarirRtsp;
extern int rtspPort;
extern uint16_t rtpVideoPort;
extern uint16_t rtpAudioPort;
extern uint16_t rtpSubtitlesPort;
extern char RTP_ip[];
extern uint8_t rtspMaksimumKlienTotal;
extern uint8_t rtpTTL;
extern char RTSP_Name[];
extern char RTSP_Pass[];

// penanganan tugas
extern TaskHandle_t bateraiPegangan;
extern TaskHandle_t peganganTangkap;
extern TaskHandle_t DS18B20handle;
extern TaskHandle_t surelPegangan;
extern TaskHandle_t fsPegangan;
extern TaskHandle_t peganganLog;
extern TaskHandle_t mqttTugasPegangan;
extern TaskHandle_t pemutaranPegangan;
extern esp_ping_handle_t pingPegangan;
extern TaskHandle_t peganganServo;
extern TaskHandle_t tuasPegangan;
extern TaskHandle_t sustainPegangan[];
extern TaskHandle_t telegramPegangan;
extern TaskHandle_t peganganTelemetri;
extern TaskHandle_t uartRxPegangan;
extern TaskHandle_t peganganAudio;
extern SemaphoreHandle_t semaforBingkai[];
extern SemaphoreHandle_t semaforGerakan;

// drone
extern int motorRL;
extern int motorFL;
extern int motorRR;
extern int motorFR;
extern int gnssTxdPin;
extern int gnssRxdPin;

/************************** structures ********************************/

struct frameStruct {
  const char* frameSizeStr;
  const uint16_t frameWidth;
  const uint16_t frameHeight;
  const uint16_t defaultFPS;
  const uint8_t scaleFactor; // (0..3) lihat esp_jpeg_image_scale_t
  const uint8_t sampleRate; // (1..N)
};

// Urutan ukuran bingkai harus sesuai dengan framesize_t dalam sensor.h
// Perbarui pula entri ukuran bingkai di avi.cpp 
// https://github.com/espressif/esp32-camera/blob/master/driver/include/sensor.h
const frameStruct dataBingkai[] = {
  {"96X96", 96, 96, 30, 0, 1},     // 2MP sensor //PY260
  {"QQVGA", 160, 120, 30, 0, 1},
  {"128X128", 128, 128, 30, 0, 1}, // PY260
  {"QCIF", 176, 144, 30, 1, 1}, 
  {"HQVGA", 240, 176, 30, 2, 1}, 
  {"240X240", 240, 240, 30, 2, 1}, 
  {"QVGA", 320, 240, 30, 2, 1},    // PY260
  {"320X320", 320, 320, 30, 2, 1}, // Hanya PY260
  {"CIF", 400, 296, 30, 2, 1},  
  {"HVGA", 480, 320, 30, 2, 1}, 
  {"VGA", 640, 480, 20, 3, 1},     // PY260
  {"SVGA", 800, 600, 20, 3, 1}, 
  {"XGA", 1024, 768, 5, 3, 1},   
  {"HD", 1280, 720, 5, 3, 1},      // PY260
  {"SXGA", 1280, 1024, 5, 3, 1}, 
  {"UXGA", 1600, 1200, 5, 4, 1},   // PY260
  {"FHD", 1920, 1080, 5, 3, 1},    // Hanya sensor 3 MP dan PY260
  {"P_HD", 720, 1280, 5, 3, 1},    //
  {"P_3MP", 864, 1536, 5, 3, 1},   //
  {"QXGA", 2048, 1536, 5, 4, 1},
  {"QHD", 2560, 1440, 5, 4, 1},    // 5MP Sensors saja
  {"WQXGA", 2560, 1600, 5, 4, 1},  //
  {"P_FHD", 1080, 1920, 5, 4, 1},  //
  {"QSXGA", 2560, 1920, 4, 4, 1},  //
  {"5MP", 2592, 1944, 4, 4, 1}     // Hanya PY260
};

#endif // APPGLOBALS_H