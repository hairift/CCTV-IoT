// Deklarasi generik global
//
// s60sc 2021, 2022, 2026

#pragma once

#include "esp_arduino_version.h"

#if ESP_ARDUINO_VERSION < ESP_ARDUINO_VERSION_VAL(3, 1, 1)
#error Must be compiled with arduino-esp32 core v3.1.1 or higher
#endif

#if (__has_include("../devUtilities.cpp") || __has_include("./devUtilities.cpp"))
#define DEV_ONLY
#endif
#ifdef DEV_ONLY
// untuk mengkompilasi dengan -Wall -Weror=all -Wextra
#pragma GCC diagnostic error "-Wformat=2"
#pragma GCC diagnostic ignored "-Wformat-truncation"
#pragma GCC diagnostic ignored "-Wformat-y2k"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
//#pragma GCC diagnostik diabaikan "-Wunused-variabel"
//#Pragma GCC diagnostik diabaikan "-Wunused-but-set-variabel"
//#Pragma GCC diagnostik diabaikan "-Wignored-qualfiers"
//#Pragma GCC diagnostik diabaikan "-Wclass-memaccesscity"
#pragma GCC diagnostic ignored "-Wvolatile"
#endif

/******************** Libraries *******************/

#include "Arduino.h"
#include <ESPmDNS.h> 
#include "lwip/sockets.h"
#include <vector>
#include "ping/ping_sock.h"
#include <Preferences.h>
#if (!CONFIG_IDF_TARGET_ESP32C3 && !CONFIG_IDF_TARGET_ESP32S2)
#include <SD_MMC.h>
#endif
#include <LittleFS.h>
#include <FFat.h>
#include <sstream>
#include <Update.h>
#include <WiFi.h>
#include <ETH.h>
#ifdef APP_BT_ENABLED
#include <esp_bt.h>
#endif
#include <HTTPClient.h>
#include <NetworkClient.h> 
#include <NetworkClientSecure.h> 
#include <WiFiClientSecure.h>
#include <esp_http_server.h>
#include <esp_https_server.h>
#include "esp_sntp.h"
#include "driver/uart.h"
#include <atomic>

// ADC
#define ADC_ATTEN ADC_11db
#define ADC_SAMPLES 16
#if CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32S2
#define ADC_BITS 13
#define MAX_ADC 8191 // Nilai maksimum ADC pada resolusi ini
#else
#define ADC_BITS 12
#define MAX_ADC 4095 // Nilai maksimum ADC pada resolusi ini
#endif
#define CENTER_ADC (MAX_ADC / 2) 

// folder data def
#define DATA_DIR "/data"
#define HTML_EXT ".htm"
#define TEXT_EXT ".txt"
#define JS_EXT ".js"
#define CSS_EXT ".css"
#define ICO_EXT ".ico"
#define SVG_EXT ".svg"
#define JPG_EXT ".jpg"
#define CONFIG_FILE_PATH DATA_DIR "/configs" TEXT_EXT
#define LOG_FILE_PATH DATA_DIR "/log" TEXT_EXT
#define OTA_FILE_PATH DATA_DIR "/OTA" HTML_EXT
#define COMMON_JS_PATH DATA_DIR "/common" JS_EXT 
#define WEBDAV "/webdav"
#define GITHUB_HOST "raw.githubusercontent.com"
#define FILLSTAR "****************************************************************"
#define DELIM '~'

// Def umum
#define ONEMEG (1024 * 1024)
#define MAX_PWD_LEN 64
#define MAX_HOST_LEN 32
#define MAX_IP_LEN 16
#define BOUNDARY_VAL "123456789000000000000987654321"
#define SF_LEN 128
#define WAV_HDR_LEN 44
#define RAM_LOG_LEN (512 * 13) // Ukuran log dalam RAM RTC lambat (8 KB dikurangi variabel lain)
#define MIN_STACK_FREE 512
#define STARTUP_FAIL "Startup Failure: "
#define MAX_PAYLOAD_LEN 672 // Harus melebihi muatan WebSocket terbesar (audio 20 ms)
#define NULL_TEMP -127
#define OneMHz 1000000
#define USECS 1000000
#define MAGIC_NUM 987654321
#define MAX_FAIL 5
#define PANIC_DELAY 5 // Jeda dalam detik sebelum mulai ulang setelah kegagalan fatal
#define DAY_LENGTH (24 * 60 * 60) // Dalam detik
#define LOG_MAX_ARGS 8   // Batas argumen per pesan log
#define LOG_STR_AREA 128 // Simpan argumen %s untuk satu pesan
#define HB_PING 0xF0
#define HB_PONG 0xF1

enum RemoteFail {SETASSIST, GETEXTIP, TGRAMCONN, FSFTP, EMAILCONN, EXTERNALHB, BLOCKLIST, GETEXTMSL, GETEXTMAG, GETEXTNOCT, REMFAILCNT}; // REMFAILCNT selalu bertahan
enum class Brightness : uint8_t  { Off = 0, Low, Medium, High, Full, Count }; //  Peniruan kecerahan 25/50/75/100%
enum class LedType : uint8_t { Mono = 0, WS2812, RGB3Pin }; // Tipe LED status

// Fungsi global wajib untuk aplikasi di appSpecific.cpp 
bool appDataFiles();
bool appSetup(); 
bool appSpecificSMTP();
esp_err_t appSpecificSustainHandler(httpd_req_t* req);
esp_err_t appSpecificWebHandler(httpd_req_t *req, const char* variabel, const char* value);
void appSpecificWsBinHandler(uint8_t* wsPesan, size_t wsPesanPanjang);
void appSpecificWsHandler(const char* wsPesan);
void appSpecificTelegramTask(void* p);
char* buildAppJsonString(bool filter);
bool updateAppStatus(const char* variabel, const char* value, bool dariPengguna = true);

// Fungsi utilitas di utils.cpp, utilsFS.cpp, peripherals.cpp dan modul lain
void auxProcess(const uint8_t* payload, uint8_t length);
void auxPeriphSend(const char perintah, int kendaliNilaiSingkat = 0, bool perintahKhusus = true);
void auxResponse(const uint8_t* payload, uint8_t length);
void buildJsonString(uint8_t filter);
bool calcProgress(int kemajuanNilaiSingkat, int nilaiSingkatTotal, int persenLaporan, uint8_t &pcKemajuan);
bool changeExtension(char* namaBerkas, const char* luarBaru);
bool checkAlarm();
bool checkAppReady();
bool checkAuth(httpd_req_t* req);
void checkDataFiles();
bool checkFreeStorage();
bool checkI2Cdevice(const char* perangkatNama);
void checkMemory(const char* sumber = "");
uint32_t checkStackUse(TaskHandle_t iniTugas, int indeksTugas);
void debugMemory(const char* pemanggil);
void dateFormat(char* masukTampungan, size_t masukTampunganPanjang, bool isFolder);
void deleteFolderOrFile(const char* hapusIni);
void devCheck();
void devSetup();
void doAppPing(bool waktuTersinkron);
void doRestart(const char* mulaiUlangTeks);
esp_err_t downloadFile(File& df, httpd_req_t* req);
void dumpAllocs(const char* pemanggil = "", uint32_t ukuranDataMinimum = 4096);
void emailAlert(const char* _subject, const char* _message);
const char* encode64(const char* inp);
const uint8_t* encode64chunk(const uint8_t* inp, size_t sisa);
const char* espErrMsg(esp_err_t galatKode);
void externalAlert(const char* subjek, const char* isiPesan);
bool externalPeripheral(byte jumlahPin, uint32_t dataKeluaran = 0);
esp_err_t extractHeaderVal(httpd_req_t *req, const char* variabel, char* value, size_t nilaiUkuranData);
esp_err_t extractQueryKeyVal(httpd_req_t *req, char* variabel, char* value, size_t nilaiUkuranData);
esp_err_t fileHandler(httpd_req_t* req, bool download = false);
void flush_log(bool andTutup = false);
char* fmtSize (uint64_t ukuranDataNilaiSingkat);
void formatElapsedTime(char* waktuTeks, uint32_t waktuNilaiSingkat, bool nomorHari = false);
void formatHex(const char* masukData, size_t masukPanjang);
const char* formatIPstr(bool ambilAP = false);
bool formatSDcard();
bool fsStartTransfer(const char* direktoriBerkasBerkas);
const char* getEncType(int ssidIndeksUrut);
void getExtIP();
time_t getEpoch();
size_t getFreeStorage();
uint32_t getFrequency();
int getLogStartPtr(int penunjukAwal);
float getNTCcelsius(uint16_t hambatan, float sementaraLama);
void goToSleep(bool lelapTidur);
bool handleWebDav(httpd_req_t* rreq);
void initStatus(int setelanKelompok, int tundaNilaiSingkat);
bool isPathTraversal(const char* path);
void killSocket(int skt = -99);
bool getJsonValue(const char* json, const char* key, char* value, const char* nestedKey = nullptr, int occurrence = 1);
void listBuff(const uint8_t* b, size_t len); 
bool listDir(const char* namaFile, char* tampunganJson, size_t jsonTampunganPanjang, const char* extension);
void loadCerts();
bool loadConfig();
bool logFlush(uint32_t timeout_ms);
void logLine();
bool logSetup();
void OTAprereq();
bool parseJson(int rxUkuranData);
bool prepFreq(int frekuensiMaksimum, int jedaSampel);
bool prepI2C();
void prepPeripherals();
void prepSMTP();
bool prepTelegram();
void prepTemperature();
void prepUpload();
void printAllTasksInfo();
void reloadConfigs();
float readInternalTemp();
float readTemperature(bool apakahCelsius, bool khususDS18 = false);
float readVoltage();
void logReleaseEspLog();
void remote_log_init();
void remoteServerClose(Client& klien);
bool remoteServerConnect(Client& klien, const char* inang, uint16_t port, uint8_t indeks);
bool remoteServerConnect(NetworkClientSecure& klien, const char* inang, uint16_t port, uint8_t indeks);
bool remoteServerConnect(NetworkClientSecure& klien, const char* inang, uint16_t port, const char* sertifikat, uint8_t indeks);
void remoteServerReset();
void removeChar(char* s, char c);
void replaceChar(char* s, char c, char r);
void resetCrashLoop();
void reset_log();
void resetWatchDog(int wdIndeksUrut, uint32_t wdBatasWaktu = 1);
bool retrieveConfigVal(const char* variabel, char* value);
void runStatusCheck();
void runTaskStats(bool _onceOnly = false);
void saveRamLog(const char* ramLogNama);
esp_err_t sendChunks(File df, httpd_req_t *req, bool chunkingAkhir = true);
void sendSSE(const char* jenisPeristiwa, const char* dataPeristiwa);
void setFolderName(const char* namaFile, char* namaBerkas, size_t berkasNamaUkuranData);
void setLamp(uint8_t baruLampuTingkat);
void setPeripheralResponse(const byte jumlahPin, const uint32_t dataRespons);
void setupADC();
void showHWM(const char* msg);
void showProgress(const char* marker = ".");
void showSys();
uint16_t smoothAnalog(int analogPin, int sampelTotal = ADC_SAMPLES);
float smoothSensor(float terbaruNilaiSingkat, float halusNilaiSingkat, float alpha);
void startOTAtask();
void startSecTimer(bool pewaktuAwal);
bool startStorage();
bool startWebServer();
void stopPing();
void syncToBrowser(uint32_t perambanUTC);
char* toCase(char *s, bool keKecil = true);
char* trim(char* str);
bool uartTxPayload(const uint8_t *payload, uint8_t length);
void updateAuthCache();
bool updateConfigVect(const char* variabel, int value);
bool updateConfigVect(const char* variabel, const char* value);
void updateStatus(const char* variabel, const char* _value, bool dariPengguna = true);
esp_err_t uploadHandler(httpd_req_t *req);
void urlDecode(char* masukNilaiSingkat);
bool urlEncode(const char* masukNilaiSingkat, char* tersandi, size_t ukuranDataMaksimum);
bool updateGNSS();
uint32_t usePeripheral(const byte jumlahPin, const uint32_t diterimaData);
bool utilsStartup();
bool printWakeupReason();
void wsAsyncSendBinary(uint8_t* data, size_t len);
bool wsAsyncSendJson(const char* jenisData, const char* wsData);
bool wsAsyncSendText(const char* wsData);

// asisten jaringan terpadu (WiFi atau Ethernet)
bool startNetwork(bool firstcall = true);
const char* netMacAddress();
int netRSSI();
bool netIsConnected();
// mqtt.cpp
void startMqttClient();  
void stopMqttClient();  
void mqttPublish(const char* payload);
void mqttPublishPath(const char* akhiran, const char* payload, const char *device = "sensor");
// telegram.cpp
bool getTgramUpdate(char* response);
bool sendTgramMessage(const char* info, const char* butir, const char* uraiMode);
bool sendTgramPhoto(uint8_t* fotoTunggalData, size_t fotoTunggalUkuranData, const char* keterangan);
bool sendTgramFile(const char* namaBerkas, const char* isiJenis, const char* keterangan);
void tgramAlert(const char* subjek, const char* isiPesan);
// externalHeartbeat.cpp
void sendExternalHeartbeat();

/******************** Deklarasi utilitas global *******************/

extern char AP_SSID[];
extern char AP_Pass[];
extern char AP_ip[];
extern char AP_sn[];
extern char AP_gw[];

extern int jaringanMode; // 0=WiFi, 1=Ethernet, 2=Eth+AP
extern char namaHost[]; //Nama host untuk ddns
extern char ST_SSID[]; //Say Router
extern char ST_Pass[]; //Router lewat
extern bool gunakanHttps;
extern bool gunakanAman;
extern bool gunakanFtps;

extern char ST_ip[]; //Tinggalkan kosong untuk dhcp
extern char ST_sn[];
extern char ST_gw[];
extern char ST_ns1[];
extern char ST_ns2[];
extern char luarIP[];

extern int ethCS;   // pilih chip
extern int ethBulat;  // interrupt
extern int ethRst;  // reset
extern int ethSclk; // Jam SPI
extern int ethMiso; // Data pin SPI
extern int ethMosi; // Data pin SPI

extern char Auth_Name[]; 
extern char Auth_Pass[];

extern int responsBatasWaktuDetik; // berapa lama menunggu server jauh dalam detik
extern bool izinkanAP; // Gunakan true agar AP aktif jika perangkat gagal terhubung kembali ke perute
extern uint32_t wifiBatasWaktuDetik; // seberapa sering memeriksa status wifi
extern bool dayaWifi;
extern uint8_t persenTermuat;
extern int segarkanNilaiSingkat;
extern bool dataDaftarBerkasDiperiksa;
extern char ipLuarAlamatPerangkat[];
extern bool jalankanAmbilLuarIP;
extern bool aturLuarIP;
extern bool gunakanPing; // Gunakan false jika menemui masalah di https://github.com/s60sc/ESP32-CAM_MJPEG2SD/issues/221
extern uint16_t sustainId;
extern bool jantungDenyutSelesai;
extern TaskHandle_t jantungDenyutPegangan;
extern TaskHandle_t periksaDataPegangan;
extern TaskHandle_t statusDataPeriksaPegangan;
extern char portMaju[];
extern float latLon[];
extern uint32_t lelapTidurPewaktu;

// server berkas remote
extern char fsPeladen[];
extern char ftpPengguna[];
extern uint16_t fsPort;
extern char FS_Pass[];
extern char fsWd[];
extern bool otomatisUnggah;
extern bool hapusSetelah;
extern bool fsGunakan;
extern char masukBerkasNama[];

//  Server SMTP
extern char smtp_login[];
extern char SMTP_Pass[];
extern char smtp_Surel[];
extern char smtp_Peladen[];
extern uint16_t smtp_port;
extern bool smtpGunakan; // apakah akan menggunakan smtp
extern int surelJumlahTotal;

// Broker Mqtt
extern bool mqtt_Aktif;
extern char mqtt_Perantara[];
extern char mqtt_port[];
extern char mqtt_Pengguna[];
extern char mqtt_Pengguna_Sandi[];
extern char mqtt_Topik_Awalan[];  

// kontrol pengiriman peringatan 
extern size_t peringatanPenyanggaUkuranData;
extern size_t maksimumPeringatanTampunganUkuranData;
extern byte* alertBuffer;

// Telegram
extern bool tgramGunakan;
extern char tgramToken[];
extern char tgramChatId[];
extern char tgramHdr[];

// Layanan web
extern char timezone[];
extern char ntpPeladen[];
extern const char* persiapanHalaman_Html;
extern const char* otaHalaman_Html;
extern const char* failHalamanS_Html;
extern const char* failHalamanE_Html;
extern char awalSistemKegagalan[];
extern char* certsPeladen[];

// status app
extern uint8_t jamAlarm;
extern char* tampunganJson; 
extern bool dbgVerbose;
extern bool sdLog;
extern int jenisLog;
extern char logIsiPesan[];
extern uint16_t mlogAkhir;
extern bool waktuSinkron;
extern bool pemantauTerbuka;
extern time_t epokKini;
extern bool RCactive;
extern int bangunPin;
extern int bangunTingkat;
extern UBaseType_t uxHighWaterTandaArr[];
extern UBaseType_t STACK_MEM;
extern bool aplikasiPersiapanSelesai;

// Penyimpanan SD
extern int sdMinimumKartuBebasRuang; // Jumlah minimum kartu gratis Megabytes sebelum aksi freeSpaceMode diaktifkan
extern int sdBebasRuangMode; // 0 - Tidak Periksa, 1 - Hapus dir tertua, 2 - Unggah ke ftp dan hapus folder di SD 
extern bool formatIfKaitkanGagal ; // Format otomatis sistem berkas bila kait gagal. Tata ke false untuk tidak format otomatis.
extern const char* penyimpananJenis;

// Pin I2C
extern int I2C0sda;
extern int I2C0scl;
extern int I2C1sda;
extern int I2C1scl;

#define HTTP_METHOD_STRING(method) \
  (method == HTTP_DELETE) ? "DELETE" : \
  (method == HTTP_GET) ? "GET" : \
  (method == HTTP_HEAD) ? "HEAD" : \
  (method == HTTP_POST) ? "POST" : \
  (method == HTTP_PUT) ? "PUT" : \
  (method == HTTP_CONNECT) ? "CONNECT" : \
  (method == HTTP_OPTIONS) ? "OPTIONS" : \
  (method == HTTP_TRACE) ? "TRACE" : \
  (method == HTTP_COPY) ? "COPY" : \
  (method == HTTP_LOCK) ? "LOCK" : \
  (method == HTTP_MKCOL) ? "MKCOL" : \
  (method == HTTP_MOVE) ? "MOVE" : \
  (method == HTTP_PROPFIND) ? "PROPFIND" : \
  (method == HTTP_PROPPATCH) ? "PROPPATCH" : \
  (method == HTTP_SEARCH) ? "SEARCH" : \
  (method == HTTP_UNLOCK) ? "UNLOCK" : \
  (method == HTTP_BIND) ? "BIND" : \
  (method == HTTP_REBIND) ? "REBIND" : \
  (method == HTTP_UNBIND) ? "UNBIND" : \
  (method == HTTP_ACL) ? "ACL" : \
  (method == HTTP_REPORT) ? "REPORT" : \
  (method == HTTP_MKACTIVITY) ? "MKACTIVITY" : \
  (method == HTTP_CHECKOUT) ? "CHECKOUT" : \
  (method == HTTP_MERGE) ? "MERGE" : \
  (method == HTTP_MSEARCH) ? "MSEARCH" : \
  (method == HTTP_NOTIFY) ? "NOTIFY" : \
  (method == HTTP_SUBSCRIBE) ? "SUBSCRIBE" : \
  (method == HTTP_UNSUBSCRIBE) ? "UNSUBSCRIBE" : \
  (method == HTTP_PATCH) ? "PATCH" : \
  (method == HTTP_PURGE) ? "PURGE" : \
  (method == HTTP_MKCALENDAR) ? "MKCALENDAR" : \
  (method == HTTP_LINK) ? "LINK" : \
  (method == HTTP_UNLINK) ? "UNLINK" : \
  "UNKNOWN"

/*********************** Pemformatan log ************************/

#include "esp_debug_helpers.h"

// tingkat log
enum logLevel_t : uint8_t {
  LOG_LEVEL_RAW = 0,
  LOG_LEVEL_COMMAND,
  LOG_LEVEL_ERROR,
  LOG_LEVEL_WARN,
  LOG_LEVEL_ALERT,
  LOG_LEVEL_INFO,
  LOG_LEVEL_DEBUG,
  LOG_LEVEL_VERBOSE
};

// tipe data antrian
enum logArgType_t : uint8_t {
  LOG_ARG_INT,
  LOG_ARG_UINT,
  LOG_ARG_DOUBLE,
  LOG_ARG_STR,      // v.str_off = ofset kedalam entry strs[]
  LOG_ARG_PTR
};

struct logArg_t {
  logArgType_t type;
  uint8_t size;     // ukuran dari tipe integer asli (untuk %x/%u dari negatif)
  union {
    int64_t   i;
    uint64_t  u;
    double    d;
    uintptr_t p;
    uint16_t  str_off;
  } v;
};

struct logEntry_t {
  const char* fmt;   // statik lifetime
  const char* file;             // __FILE_, masa hidup statis (jalan tercabut dalam tugas log)
  const char* func;             // __FUNCTION___, masa hidup statis
  uint16_t line;                // __LINE__
  const char* timestamp;
  uint8_t level;
  uint8_t nargs;
  uint8_t raw = 0;    // 1 = line captured from esp_log: already fully decorated by IDF, 2 = verbatim (LOG_RAW. LOG_CMD) 
  uint16_t str_used;
  logArg_t args[LOG_MAX_ARGS];
  char strs[LOG_STR_AREA + 1]; // byte terakhir selalu NUL (target dari string "kosong")
};


void logCopyStr(logEntry_t* e, logArg_t &a, const char* s);
logEntry_t* logAcquire(logLevel_t level, const char* timestamp, const char* file, int line, const char* func, const char* fmt);
void logPost(logEntry_t* e);
static inline void logFormatCheck(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static inline void logFormatCheck(const char *, ...) {}

template <class> struct logAlways_false : std::false_type {};

// Simpan satu argumen beserta jenisnya tanpa mengatur format
template <typename T>
inline void logPush(logEntry_t* e, T value) {
  logArg_t &a = e->args[e->nargs++];
  using D = std::remove_cv_t<T>;
  a.size = 8;
  if constexpr (std::is_floating_point_v<D>) {
    a.type = LOG_ARG_DOUBLE;
    a.v.d = (double)value;
  } else if constexpr (std::is_same_v<D, const char *> || std::is_same_v<D, char *>) {
    a.type = LOG_ARG_STR;
    logCopyStr(e, a, value);
  } else if constexpr (std::is_pointer_v<D>) {
    a.type = LOG_ARG_PTR;
    a.v.p = reinterpret_cast<uintptr_t>(value);
  } else if constexpr (std::is_enum_v<D>) {
    a.type = LOG_ARG_INT;
    a.v.i = static_cast<int64_t>(value);
  } else if constexpr (std::is_integral_v<D>) {
    a.size = (uint8_t)sizeof(D);
    if constexpr (std::is_signed_v<D>) { a.type = LOG_ARG_INT;  a.v.i = (int64_t)value; }
    else                               { a.type = LOG_ARG_UINT; a.v.u = (uint64_t)value; }
  } else {
    static_assert(logAlways_false<D>::value, "LOG: unsupported argument type (use numbers, enums, pointers or C strings)");
  }
}

template <typename... Args>
static inline void logSubmit(logLevel_t level, const char* timestamp, const char* file, int line, const char* func, const char* fmt, Args... args) {
  static_assert(sizeof...(Args) <= LOG_MAX_ARGS, "ERR: too many args, increase LOG_MAX_ARGS");
  logEntry_t* e = logAcquire(level, timestamp, file, line, func, fmt);
  if (!e) return; // pool kosong atau tidak terinisialisasi: drop, never block
  if (!timestamp[0]) e->raw = 2;
  (logPush(e, args), ...); // kiri-ke-kanan
  logPost(e);
}

//  macros
#define LOG_SUBMIT(level, fmt, ...)  \
  do {  \
    if (false) { logFormatCheck((fmt), ##__VA_ARGS__); }  \
    if ((level == LOG_LEVEL_RAW) || (level == LOG_LEVEL_COMMAND)) logSubmit((level), "", NULL, 0, NULL, (fmt), ##__VA_ARGS__);  \
    else logSubmit((level), esp_log_system_timestamp(), __FILE__, __LINE__, __FUNCTION__, (fmt), ##__VA_ARGS__);  \
  } while (0)

#define LOG_RAW(fmt, ...) LOG_SUBMIT(LOG_LEVEL_RAW, fmt, ##__VA_ARGS__)
#define LOG_ERR(fmt, ...) LOG_SUBMIT(LOG_LEVEL_ERROR, fmt, ##__VA_ARGS__)
#define LOG_WRN(fmt, ...) LOG_SUBMIT(LOG_LEVEL_WARN, fmt, ##__VA_ARGS__)
#define LOG_INF(fmt, ...) LOG_SUBMIT(LOG_LEVEL_INFO, fmt, ##__VA_ARGS__)
#define LOG_ALT(fmt, ...) LOG_SUBMIT(LOG_LEVEL_ALERT, fmt, ##__VA_ARGS__)
#define LOG_DBG(fmt, ...) do {LOG_SUBMIT(LOG_LEVEL_DEBUG, fmt, ##__VA_ARGS__); delay(FLUSH_DELAY);} while(0)
#define LOG_VRB(fmt, ...) do {if (dbgVerbose) LOG_SUBMIT(LOG_LEVEL_VERBOSE, fmt, ##__VA_ARGS__);} while(0)
#define LOG_CMD(fmt, ...) LOG_SUBMIT(LOG_LEVEL_COMMAND, fmt, ##__VA_ARGS__)
#define LOG_PRT(tampungan, bufflen) log_print_buf((const uint8_t*)tampungan, bufflen)

// pemanggilan fungsi backtrace untuk decoding, bingkai adalah nomor yang menunjukkan batas kedalaman
#define LOG_TRC(frames) \
  do { \
  Serial.setDebugOutput(true);  \
  esp_backtrace_print(frames);  \
  Serial.setDebugOutput(false); \
  } while (0)

