
// Fungsi jaringan untuk:
// - wifi / ethernet
// - Koneksi server REmote
//
// s60sc 2021 - 2026
// beberapa fungsi berdasarkan kode yang berkontribusi oleh gemi254

#include "appGlobals.h"
#include <esp_task_wdt.h>
#include <esp_wifi.h>
#include <atomic>

bool waktuSinkron = false;
bool dataDaftarBerkasDiperiksa = false;
char portMaju[7] = "";
float latLon[2] = {0};
bool aplikasiPersiapanSelesai = false;
bool aturLuarIP = true;

/************************** Jaringan (WiFi/Ethernet) **************************/
 
/** Jangan melanggar peraturan apapun di bawah sini kecuali kau tahu apa yang kau lakukan **/
/** Gunakan antarmuka web untuk menata pengaturan wifi **/

char namaHost[MAX_HOST_LEN] = ""; // Nama Host bawaan
char ST_SSID[MAX_HOST_LEN]  = ""; // Say router baku
char ST_Pass[MAX_PWD_LEN] = "";   // Kata sandi perute

// tinggalkan kosong berikut untuk dhcp
char ST_ip[MAX_IP_LEN]  = ""; // IP Statik
char ST_sn[MAX_IP_LEN]  = ""; // subnet normalnya 255.255.255.0
char ST_gw[MAX_IP_LEN]  = ""; // gerbang ke internet, biasanya router IP
char ST_ns1[MAX_IP_LEN] = ""; // Server DNS, dapat router IP (diperlukan untuk SNTP)
char ST_ns2[MAX_IP_LEN] = ""; // Server DNS alternatif, dapat kosong

// Titik akses Config Portal SSID dan Pass
char AP_SSID[MAX_HOST_LEN] = "";
char AP_Pass[MAX_PWD_LEN] = "";
char AP_ip[MAX_IP_LEN]  = ""; // Tinggalkan kosong untuk menggunakan 192.168.4.1
char AP_sn[MAX_IP_LEN]  = "";
char AP_gw[MAX_IP_LEN]  = "";

// pin SPI untuk Ethernet
int ethCS = -1; // W5500 chip select / LAN8720 MDC
int ethBulat = -1; // W5500 interupsi / LAN8720 MDIO
int ethRst = -1; // W5500 reset / LAN8720 POWER
int ethSclk = -1; // W5500 jam SPI / LAN8720 CLOCK
int ethMiso = -1; // Data pin W5500 SPI
int ethMosi = -1; // Data pin W5500 SPI

// akses otentikasi HTTP dasar ke halaman web
char Auth_Name[MAX_HOST_LEN] = ""; 
char Auth_Pass[MAX_PWD_LEN] = "";

int responsBatasWaktuDetik = 10; // waktu untuk menunggu respon FTP atau SMTP
bool izinkanAP = true;  // Gunakan true agar AP aktif jika perangkat gagal terhubung ke perute
uint32_t wifiBatasWaktuDetik = 30; // seberapa sering memeriksa status wifi
bool dayaWifi = false; // 15dbm
static bool APstarted = false;
esp_ping_handle_t pingPegangan = NULL;
bool gunakanPing = true;

static bool startPing();
char timezone[FILE_NAME_LEN] = "GMT0";
char ntpPeladen[MAX_HOST_LEN] = "pool.ntp.org";

int jaringanMode = 0; // 0=WiFi only, 1=Ethernet only, 2=Ethernet+AP
// hanya rute klien AP ke LAN (NAPT) ketika AP dilindungi kata sandi
static inline bool apNaptAllowed() { return strlen(AP_Pass) >= 8; }
static bool ethTungguTautan = false; // Jika Ethernet aktif tanpa IP saat dinyalakan, gunakan Wi-Fi sementara. Mulai ulang setelah kabel memberikan IP.
static bool ethCadangan = false; // Ethernet terkonfigurasi tetapi gagal saat boot, berjalan di WiFi
static uint8_t pingKegagalanTotal = 0;    // gateway yang berturut-turut gagal ping
#define PING_FAIL_LINK_DOWN 255


#if CONFIG_IDF_TARGET_ESP32P4
// Waveshare ESP32-P4-NANO onboard IP101GRI RMII PHY
#ifndef ETH_PHY_TYPE
#define ETH_PHY_TYPE  ETH_PHY_IP101
#endif
#ifndef ETH_PHY_ADDR
#define ETH_PHY_ADDR  1
#endif
#ifndef ETH_PHY_MDC
#define ETH_PHY_MDC   31
#endif
#ifndef ETH_PHY_MDIO
#define ETH_PHY_MDIO  52
#endif
#ifndef ETH_PHY_POWER
#define ETH_PHY_POWER 51
#endif
#ifndef ETH_CLK_MODE
#define ETH_CLK_MODE  EMAC_CLK_EXT_IN
#endif
#else
// LAN8720
#define ETH_PHY_ADDR  0 
#define ETH_CLK_MODE  ETH_CLOCK_GPIO0_IN // Sinyal pewaktu eksternal dari osilator kristal
#endif

static const char* pilihanModeWifi[] = {"NULL", "STA", "AP", "STA+AP", "NAN"};

static wifi_mode_t getWifiMode() {
  wifi_mode_t modeWifi = WiFi.getMode();
  LOG_INF("WiFi Mode: %s", pilihanModeWifi[modeWifi]);
  return modeWifi;
}

static void setupMdnsHost() {  
  // Siapkan layanan mDNS 
  char mdnsNama[MAX_IP_LEN]; // panjang nama host mdns maksimal
  snprintf(mdnsNama, MAX_IP_LEN, "%.*s", MAX_IP_LEN - 1, namaHost);
  MDNS.end();
  if (MDNS.begin(mdnsNama)) {
    // Tambahkan layanan ke MDNS
    gunakanHttps ? MDNS.addService("https", "tcp", HTTPS_PORT) : MDNS.addService("http", "tcp", HTTP_PORT);
    MDNS.addService("ws", "udp", 83);
    MDNS.addService("ftp", "tcp", 21);    
    LOG_INF("mDNS service: http%s://%s.local", gunakanHttps ? "s" : "", mdnsNama);
  } else LOG_WRN("mDNS host: %s Failed", mdnsNama);
  debugMemory("setupMdnsHost");
}

static const char* wifiStatusStr(wl_status_t wlStat) {
  switch (wlStat) {
    case WL_NO_SHIELD: return "wifi not initialised";
    case WL_IDLE_STATUS: return "WL_IDLE_STATUS";
    case WL_NO_SSID_AVAIL: return "not available, use AP";
    case WL_SCAN_COMPLETED: return "WL_SCAN_COMPLETED";
    case WL_CONNECTED: return "WL_CONNECTED";
    case WL_CONNECT_FAILED: return "WL_CONNECT_FAILED";
    case WL_CONNECTION_LOST: return "WL_CONNECTION_LOST";
    case WL_DISCONNECTED: return "unable to connect";  
    case WL_STOPPED: return "wifi stopped";
    default: return "Invalid WiFi.status";
  }
}

const char* getEncType(int ssidIndeksUrut) {
  switch (WiFi.encryptionType(ssidIndeksUrut)) {
    case (WIFI_AUTH_OPEN): return "Open";
    case (WIFI_AUTH_WEP): return "WEP";
    case (WIFI_AUTH_WPA_PSK): return "WPA_PSK";
    case (WIFI_AUTH_WPA2_PSK): return "WPA2_PSK";
    case (WIFI_AUTH_WPA_WPA2_PSK): return "WPA_WPA2_PSK";
    case (WIFI_AUTH_WPA2_ENTERPRISE): return "WPA2_ENTERPRISE";
   	case (WIFI_AUTH_WPA3_PSK): return "WPA3_PSK";
	  case (WIFI_AUTH_WPA2_WPA3_PSK): return "WPA2_WPA3_PSK";
    case (WIFI_AUTH_MAX): return "AUTH_MAX";
    default: return "Not listed";
  }
}

static void onNetEvent(arduino_event_id_t peristiwa, arduino_event_info_t info) {
  // callback untuk melaporkan pada acara jaringan
  switch (peristiwa) {
    case ARDUINO_EVENT_WIFI_READY: break;
    case ARDUINO_EVENT_WIFI_SCAN_DONE: break;
    case ARDUINO_EVENT_WIFI_STA_START: LOG_INF("Wifi started"); break; 
    case ARDUINO_EVENT_WIFI_STA_STOP: LOG_INF("Wifi Station stopped %s", ST_SSID); break;
    case ARDUINO_EVENT_WIFI_AP_START: {
      if (WiFi.AP.SSID().length() > 0 && WiFi.AP.SSID() == AP_SSID) {
        LOG_INF("Wifi AP SSID: %s started, use 'http%s://%s' to connect", WiFi.AP.SSID().c_str(), gunakanHttps ? "s" : "", formatIPstr(true));
        APstarted = true;
      }
      break;
    }
    case ARDUINO_EVENT_WIFI_AP_STOP: {
      if (WiFi.AP.SSID() == AP_SSID) {
        LOG_INF("Wifi AP stopped: %s", AP_SSID);
        APstarted = false;
      }
      break;
    }
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      LOG_INF("Wifi Station IP, use '%s://%s' to connect", gunakanHttps ? "https" : "http", formatIPstr());
      if (pingPegangan == NULL) startPing(); // Mulai pemantau ping ketika IP dijamin
#ifdef IS_ADBLOCKER
      if (APstarted && jaringanMode == 0 && ST_SSID[0]) {
        // cadangan hotspot tidak lagi dibutuhkan setelah router kembali
        LOG_INF("Router connected again, stopping fallback hotspot");
        WiFi.AP.end();
        APstarted = false;
      }
#endif
      break;
    case ARDUINO_EVENT_WIFI_STA_LOST_IP: LOG_INF("Wifi Station lost IP"); break;
    case ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED: break;
    case ARDUINO_EVENT_WIFI_STA_CONNECTED: LOG_INF("WiFi Station connection to %s, using hostname: %s", ST_SSID, namaHost); break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED: LOG_INF("WiFi Station disconnected"); break;
    case ARDUINO_EVENT_WIFI_AP_STACONNECTED: LOG_INF("WiFi AP client connection"); break;
    case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED: LOG_INF("WiFi AP client disconnection"); break;
    case ARDUINO_EVENT_WIFI_AP_PROBEREQRECVED: break;
    case ARDUINO_EVENT_WIFI_AP_GOT_IP6: LOG_INF("AP interface V6 IP addr is preferred"); break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP6: LOG_INF("Station interface V6 IP addr is preferred"); break;
    case ARDUINO_EVENT_WIFI_OFF: LOG_INF("WiFi Off"); break;

    case ARDUINO_EVENT_ETH_START: LOG_INF("Ethernet started, speed %uMHz", ETH.linkSpeed()); break;
    case ARDUINO_EVENT_ETH_CONNECTED: LOG_INF("Ethernet connected, MAC: %s", ETH.macAddress().c_str()); break;
    case ARDUINO_EVENT_ETH_STOP: LOG_INF("Ethernet Stopped"); break;
    case ARDUINO_EVENT_ETH_GOT_IP: {
      if (ethTungguTautan) {
        // perubahan lokal: kabel ditancapkan setelah sebuah kejatuhan WiFi, restart untuk dijalankan di Ethernet
        ethTungguTautan = false;
        doRestart("Ethernet link now available");
        break;
      }
      LOG_INF("Ethernet IP, use '%s://%s' to connect", gunakanHttps ? "https" : "http", formatIPstr()); 
      if (jaringanMode == 2 && apNaptAllowed()) WiFi.AP.enableNAPT(true);
      if (pingPegangan == NULL) startPing(); // Mulai pemantau ping ketika IP dijamin
      break;
    }
    case ARDUINO_EVENT_ETH_DISCONNECTED: {
      LOG_INF("Ethernet disconnected");
      if (jaringanMode == 2) WiFi.AP.enableNAPT(false);
      break;
    }
    case ARDUINO_EVENT_ETH_LOST_IP: {
      LOG_INF("Ethernet lost IP");
      if (jaringanMode == 2) WiFi.AP.enableNAPT(false);
      break;
    }
    default: LOG_WRN("Unhandled network event %d", peristiwa); break;
  }
}

static void setWifiAP() {
  if (!APstarted) {
    WiFi.AP.clear();
    WiFi.AP.end(); // Hentikan keadaan sisa AP dari run sebelumnya.
    delay(100);
    WiFi.mode(WIFI_AP_STA); // Aktifkan mode Stasiun Konscurrent dan Access Point.
    // Atur Access Point (AP) bandwidth ke 20 MHz (BW20) untuk stabilitas koneksi
#if ESP_ARDUINO_VERSION < ESP_ARDUINO_VERSION_VAL(4, 0, 0)
    esp_err_t galat_Ap = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW_HT20); // WIFI_BW_HT20 untuk kestabilan pada 72,2 Mbps atau WIFI_BW_HT40 untuk laju hingga 150 Mbps
#else
    esp_err_t galat_Ap = esp_wifi_set_bandwidth(WIFI_IF_AP, WIFI_BW20); // WIFI_BW20 untuk kestabilan pada 72,2 Mbps atau WIFI_BW40 untuk laju hingga 150 Mbps
#endif
    if (galat_Ap == ESP_OK) {
      LOG_VRB("AP bandwidth successfully changed to BW20\n");
    } else {
      LOG_WRN("AP bandwidth configuration error: 0x%X\n", galat_Ap);
    }
    WiFi.AP.begin();
    // Set titik akses dengan ip statis jika disediakan
    if (strlen(AP_ip) > 1) {
      LOG_INF("Set AP static IP :%s, %s, %s", AP_ip, AP_gw, AP_sn);  
      IPAddress _ip, _gw, _sn, _ns1, _ns2;
      _ip.fromString(AP_ip);
      _gw.fromString(AP_gw);
      _sn.fromString(AP_sn);
      // Tetapkan IP statis
      WiFi.AP.config(_ip, _gw, _sn);
    } 
    if (apNaptAllowed()) WiFi.AP.enableNAPT(true);
    else LOG_WRN("AP has no password: open for setup only, no routing to LAN. Set 'AP Mode Wifi Password'");
    if (!AP_SSID[0]) {
      // gagal menjalankan konfigurasi
      sprintf(AP_SSID, "%s_%012llX", APP_NAME, ESP.getEfuseMac());
      LOG_WRN("Starting AP SSID: %s due to startup failure", AP_SSID);
    }
    WiFi.AP.create(AP_SSID, AP_Pass, WiFi.channel());
    // ijinkan waktu AP untuk memulai
    uint32_t t0 = millis();
    while (!APstarted && millis() - t0 < 2000) delay(50);
    debugMemory("setWifiAP");
  }
}

static void setWifiIP() {
  // Gunakan IP statis untuk stasiun jika tersedia
  if (ST_ip[0]) {
    IPAddress _ip, _gw, _sn, _ns1, _ns2;
    if (!_ip.fromString(ST_ip)) LOG_WRN("Failed to parse IP: %s", ST_ip);
    else {
      _ip.fromString(ST_ip);
      _gw.fromString(ST_gw);
      _sn.fromString(ST_sn);
      _ns1.fromString(ST_ns1);
      _ns2.fromString(ST_ns2);
      // Tetapkan IP statis
      WiFi.STA.config(_ip, _gw, _sn, _ns1); // perlu DNS untuk SNTP
      LOG_INF("Wifi Station set static IP");
    } 
  } else LOG_INF("Wifi Station IP from DHCP");
}

static void predefEthPins() {
  // Gunakan pin khusus papan jika ditentukan
#if defined(ETH_CS)
  char ethPin[3];
  sprintf(ethPin, "%d", ETH_CS);
  updateStatus("ethCS", ethPin);
  sprintf(ethPin, "%d", ETH_INT);
  updateStatus("ethInt", ethPin);
  sprintf(ethPin, "%d", ETH_RST);
  updateStatus("ethRst", ethPin);
  sprintf(ethPin, "%d", ETH_SCLK);
  updateStatus("ethSclk", ethPin);
  sprintf(ethPin, "%d", ETH_MISO);
  updateStatus("ethMiso", ethPin);
  sprintf(ethPin, "%d", ETH_MOSI);
  updateStatus("ethMosi", ethPin);
#endif
}

static bool startEth(bool firstcall) {
  // Inisialisasi Ethernet (W5500 via SPI di S3, LAN8720 RMII pada ESP32, IP101GRI RMI pada ES32-P4)
#if CONFIG_IDF_TARGET_ESP32P4
  if (true) {
#else
  if (ethCS != -1) {
#endif
    if (!firstcall) {
      // reset setelah gagal ping
      ETH.end();
      // Berikan PHY waktu untuk sepenuhnya de-assert
      delay(5000);
    }
#if CONFIG_IDF_TARGET_ESP32S3
    if (!ETH.begin(ETH_PHY_W5500,
                   ETH_PHY_ADDR_AUTO,
                   ethCS,
                   ethBulat,
                   ethRst,
                   SPI2_HOST,
                   ethSclk,
                   ethMiso,
                   ethMosi,
                   ETH_PHY_SPI_FREQ_MHZ)) { 
      LOG_WRN("Ethernet W5500 init failed");
      return false;
    }
#endif
#if CONFIG_IDF_TARGET_ESP32
 #ifdef ISCAM
    LOG_WRN("Insufficient pins for Ethernet on ESP32");
    jaringanMode = 0;
    return false;
 #else
    // RMII menggunakan pin yang sudah didefinisikan, 19, 21, 22, 25, 26, 27
    if (!ETH.begin(ETH_PHY_LAN8720,
                   ETH_PHY_ADDR,
                   ethCS,  // LAN8720 MDC 
                   ethBulat, // LAN8720 MDIO
                   ethRst, // LAN8720 POWER
                   ETH_CLK_MODE)) { 
      LOG_WRN("Ethernet LAN8720 init failed");
      return false;
    }
 #endif
#endif
#if CONFIG_IDF_TARGET_ESP32P4
    int mdc = (ethCS >= 0) ? ethCS : ETH_PHY_MDC;
    int mdio = (ethBulat >= 0) ? ethBulat : ETH_PHY_MDIO;
    int pwr = (ethRst >= 0) ? ethRst : ETH_PHY_POWER;
    if (!ETH.begin(ETH_PHY_TYPE,
                   ETH_PHY_ADDR,
                   mdc,
                   mdio,
                   pwr,
                   ETH_CLK_MODE)) {
      LOG_WRN("Ethernet IP101 init failed");
      return false;
    }
#endif

    if (namaHost[0]) ETH.setHostname(namaHost); // tampilkan nama perangkat dalam daftar DHCP router
    // Terapkan IP statis ke Ethernet jika dikonfigurasikan dalam ruas yang ada
    if (strlen(ST_ip) > 1) {
      IPAddress _ip, _gw, _sn, _ns1, _ns2;
      if (_ip.fromString(ST_ip)) {
        _gw.fromString(ST_gw);
        _sn.fromString(ST_sn);
        _ns1.fromString(ST_ns1);
        _ns2.fromString(ST_ns2);
        ETH.config(_ip, _gw, _sn, _ns1, _ns2);
        LOG_INF("Ethernet set static IP");
      } else LOG_WRN("Failed to parse Ethernet static IP: %s", ST_ip);
    }
  } else {
    LOG_WRN("Ethernet pins not defined");
    return false;
  }

  // menunggu tugas link dan DHCP atau statik
  uint32_t awalPercobaanKeWaktu = millis();
  while (!ETH.linkUp() && millis() - awalPercobaanKeWaktu < 8000) delay(100);
  if (!ETH.linkUp()) {
    LOG_WRN("Ethernet link not up");
    ethTungguTautan = true;
    return false; // Batalkan awal untuk mencegah kebocoran sumber daya
  }
  awalPercobaanKeWaktu = millis();
  // 30 s untuk DHCP (adalah 8 s) - slow routers / STP switches menyebabkan cadangan + start ulang loops
  while (!ETH.localIP() && millis() - awalPercobaanKeWaktu < 30000) delay(100);
  if (!ETH.localIP()) {
    LOG_WRN("Ethernet no IP yet");
    ethTungguTautan = true;
    return false; // Batalkan awal untuk mencegah kebocoran sumber daya
  }
  setupMdnsHost();
  // ARDUINO_EVENT_ETH_GOT_IP menangani startPing() 
  // Tetap di sini sebagai tempat persembunyian jika acara itu terlewatkan.
  if (pingPegangan == NULL) startPing();
  return true;
}

// Penanganan grup kejadian dan bit untuk status koneksi Wi-Fi
static EventGroupHandle_t wifiPeristiwaKelompok = NULL;
static bool wifiPeristiwaPenanganRegistered = false;
#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1

static void wifiScan() {
  for (int i=0; i < WiFi.scanNetworks(); i++) {
    if (strcmp(WiFi.SSID(i).c_str(), ST_SSID) == 0) {
      LOG_INF("Connect to SSID: %s, signal strength: %ld dBm, Encryption: %s, channel: %lu", ST_SSID, WiFi.RSSI(i), getEncType(i), WiFi.channel(i));
      break;
    }
    yield();
  }
  WiFi.scanDelete(); // Rilis tumpukan dialokasikan untuk hasil pemindaian.
  vTaskDelay(1);
}

// Inisialisasi dan atur Wi-Fi (STAT/AP), kembalikan true jika STA tersambung dengan sukses.
static bool startWifi(bool firstcall = true) { // panggilanpertama:benarpadapengabaianinisial untuk menerapkan konfigurasi satu-kali HW.
  // Terapkan konfigurasi perangkat keras Wi-Fi sekali dan tahan perilaku baku.
  wl_status_t wlStat = WL_NO_SSID_AVAIL;
  if (firstcall) {
    APstarted = false;
    WiFi.mode(WIFI_STA);
    vTaskDelay(1); // Menyerah untuk mengijinkan tugas driver Wi-Fi untuk memproses inisialisasi.
    if (ST_SSID[0]) {
      wifiScan(); // dapatkan rincian SSID
      // Atur Stasiun (STAT) bandwidth ke 20 MHz (BW20) untuk stabilitas koneksi
#if ESP_ARDUINO_VERSION < ESP_ARDUINO_VERSION_VAL(4, 0, 0)
      esp_err_t galat_Sta = esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW_HT20); // WIFI_BW_HT20 untuk kestabilan pada 72,2 Mbps atau WIFI_BW_HT40 untuk laju hingga 150 Mbps
#else
      esp_err_t galat_Sta = esp_wifi_set_bandwidth(WIFI_IF_STA, WIFI_BW20); // WIFI_BW20 untuk kestabilan pada 72,2 Mbps atau WIFI_BW40 untuk laju hingga 150 Mbps
#endif
      if (galat_Sta == ESP_OK) {
        LOG_VRB("STA bandwidth successfully changed to BW20\n");
      } else {
        LOG_WRN("STA bandwidth configuration error: 0x%X\n", galat_Sta);
      }
#ifdef NO_WIFI_SLEEP
      WiFi.setSleep(false); // Matikan Penyimpanan Daya bergantung pada aplikasi
#else
      WiFi.setSleep(true); // Setup modem tidur untuk mengkonfigurasi latensionncy DaviesOpsi: true/WIFI_PS_MIN_MODEM - untuk efisiensi energi, false/WlFI/PS_NONE - untuk ping stabil.
#endif
      // Atur daya pancar Wi-Fi sesuai jangkauan dan kebutuhan energi
      dayaWifi ? WiFi.setTxPower(WIFI_POWER_19_5dBm) : WiFi.setTxPower(WIFI_POWER_15dBm);
      WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN); // Pilih WIFI_FAST_SCAN untuk kecepatan atau WIFI_ALL_CHANNEL_SCAN untuk memeriksa seluruh kanal
      WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL); // Opsi: WIFI_CONNECT_AP_BY_SIGNAL atau WIPI_COONNEKT_P_By_SECURITY
      WiFi.persistent(false); // Nonaktifkan flash NVS untuk kredensial Wi-Fi.
#ifdef IS_ADBLOCKER
      WiFi.STA.setAutoReconnect(true);
#else
      WiFi.STA.setAutoReconnect(false); // Nonaktifkan koneksi otomatis untuk mengelola siklus hidup koneksi secara manual.
#endif
      WiFi.STA.setHostname(namaHost); // Berikan nama host ubahan untuk resolusi DHCP/DNS.
      vTaskDelay(pdMS_TO_TICKS(1)); // Menyerah untuk mengijinkan tugas driver Wi-Fi untuk memproses inisialisasi.
    }

    // Mencoba koneksi mode Stasiun jika mode jaringan mengizinkan (jaringanMode == 0).
    if (jaringanMode == 0) {
      // Buat grup acara bila tidak ada, SEBELUM mendaftarkan penangan.
      if (wifiPeristiwaKelompok == NULL) {
        wifiPeristiwaKelompok = xEventGroupCreate();
      }
      // Daftarkan penanganan acara Wi-Fi sekali untuk memperbarui grup acara.
      if (!wifiPeristiwaPenanganRegistered) {
        WiFi.onEvent([](arduino_event_id_t peristiwa, arduino_event_info_t info) {
          if (wifiPeristiwaKelompok == NULL) return;
          if (peristiwa == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
            xEventGroupSetBits(wifiPeristiwaKelompok, WIFI_CONNECTED_BIT);
          } else if (peristiwa == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
            xEventGroupSetBits(wifiPeristiwaKelompok, WIFI_FAIL_BIT);
          }
        });
        wifiPeristiwaPenanganRegistered = true;
      }

      if (wifiPeristiwaKelompok != NULL) {
        // Bersihkan bit sebelum memulai usaha koneksi untuk mencegah kondisi ras.
        xEventGroupClearBits(wifiPeristiwaKelompok, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);
      }

      setWifiIP();
      WiFi.STA.enableIPv6(USE_IP6); 
      WiFi.STA.begin();
      WiFi.STA.connect(ST_SSID, ST_Pass);
      wlStat = WL_NO_SSID_AVAIL; // Atur ulang status. Tugas ping di latar belakang akan menyambungkan ulang.
      
      // Status koneksi telepon dengan 5 detik waktu habis untuk mencegah blok tak terbatas.
      if (ST_SSID[0]) {
        if (wifiPeristiwaKelompok != NULL) {
          EventBits_t bits = 0;
          uint32_t awalPercobaanKeWaktu = millis();
          // Tunggu koneksi atau kegagalan dengan putaran 100m untuk mempertahankan log masuk.
          while (!(bits & (WIFI_CONNECTED_BIT | WIFI_FAIL_BIT)) && (millis() - awalPercobaanKeWaktu < 5000)) {
            bits = xEventGroupWaitBits(
              wifiPeristiwaKelompok,
              WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
              pdFALSE, // Jangan bersihkan bit saat keluar
              pdFALSE, // Tunggu sebentar lagi
              pdMS_TO_TICKS(100)
            );
          }
          
          if (bits & WIFI_CONNECTED_BIT) {
            wlStat = WL_CONNECTED;
          } else {
            wlStat = WiFi.STA.status(); // Dapatkan status yang tepat bila gagal atau kehabisan waktu
          }
        } else {
          // Jatuh kembali ke polling jika pembuatan grup acara gagal
          uint32_t awalPercobaanKeWaktu = millis();
          wlStat = WiFi.STA.status();
          while (wlStat != WL_CONNECTED && (millis() - awalPercobaanKeWaktu < 5000)) {
            vTaskDelay(pdMS_TO_TICKS(100)); // Beri kesempatan tugas lain berjalan agar pewaktu pengawas tidak terpicu.
            wlStat = WiFi.STA.status();
          }
        }
      }
      if (wlStat != WL_CONNECTED) LOG_WRN("WiFi failed to connect to SSID: %s", ST_SSID);
    }
  } 

  if (!firstcall) wlStat = WiFi.STA.status(); // perubahan lokal: ditinggalkan di WL_NO_SSID_AVAIL, jadi AP selalu dimulai
#ifdef IS_ADBLOCKER
  // AdBlocker: jalankan hotspot hanya ketika diperlukan - mode Eth+AP, tidak ada router dikonfigurasi (pertama kali
  // setup), atau izinkanAP set dan jaringan gagal. Sebuah cadangan hotspot harus memiliki sandi: sebuah open
  // satu memberi siapa pun dalam jangkauan radio halaman admin setiap kali router atau kabel singkat turun.
  bool provisioning = !ST_SSID[0] && !ethCadangan;
  bool cadangan = izinkanAP && (ethCadangan || (ST_SSID[0] && wlStat != WL_CONNECTED));
  if (cadangan && !provisioning && jaringanMode != 2 && strlen(AP_Pass) < 8) {
    LOG_WRN("Fallback hotspot not started: set an AP Mode Wifi Password (8+ characters) to enable it");
    cadangan = false;
  }
  if (jaringanMode == 2 || provisioning || cadangan) {
#else
  // Kembali ke mode AP jika koneksi STA gagal atau AP secara eksplisit diijinkan.
  if (izinkanAP ||
    wlStat == WL_NO_SSID_AVAIL ||
    wlStat == WL_CONNECT_FAILED ||
    wlStat == WL_DISCONNECTED ||
    wlStat == WL_IDLE_STATUS) {
#endif
    setWifiAP(); // Atur dan mulai Access Point untuk penyediaan atau cadangan akses.
    // Perbaiki Kegagalan Inisialisasi Diam: Verifikasi AP sebenarnya dimulai dan memiliki IP.
    // Hindari menunggu alamat IP tanpa batas jika WiFi.softAP() gagal.
    if (WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA) {
      if (WiFi.softAPIP() != IPAddress(0, 0, 0, 0)) {
        APstarted = true;
      } else {
        LOG_WRN("WiFi AP start failed: No IP assigned");
      }
    } else {
      LOG_WRN("WiFi AP start failed: Mode not set to AP");
    }
  }
  
  // Mulai mDNS di ESP32-S3 / ESP 32-P4 jika Stasiun memperoleh alamat IP yang valid.
#if CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32P4
  if (jaringanMode == 0) {
    if ((uint32_t)WiFi.localIP() != 0) {
      setupMdnsHost();
    }
  }
#endif

  // Pastikan tugas ping latar belakang aktif HANYA jika mode Stasiun mencapai keadaan terhubung dengan IP yang valid.
  if (wlStat == WL_CONNECTED && (uint32_t)WiFi.localIP() != 0) {
    if (pingPegangan == NULL) startPing();
  }
  
  // Kembalikan hanya benar jika mode Stasiun mencapai keadaan tersambung atau AP yang tersedia
  return (wlStat == WL_CONNECTED || APstarted);
}

static void timeSyncCallback(struct timeval *tv) {
  // tunggu waktu lokal untuk sinkronisasi dengan server NTP
  LOG_INF("Time synced with NTP: %s, using timezone: %s", ntpPeladen, timezone);
  waktuSinkron = true;
  runStatusCheck(); // jalankan pemeriksaan menunggu jam yang valid (mis. HTTPS download) sekarang, bukan pada ping berikutnya (~30-an)
}

// Pembantu menunggu hingga antarmuka jaringan siap (pantang sinkron)
static bool waitForNetworkConnection(uint32_t batasWaktuMs) {
  uint32_t tungguAwal = millis();
  while (millis() - tungguAwal < batasWaktuMs) {
    // Periksa Ethernet dulu jika sudah dicoba
    if (jaringanMode > 0 && ETH.linkUp() && ETH.localIP() != IPAddress(0, 0, 0, 0)) {
      return true;
    }
    if (jaringanMode != 1) {
      // Periksa STA WiFi
      if (WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0)) {
        return true;
      }
      // Periksa AP WiFi (Network siap segera setelah AP dimulai dan memiliki IP)
      if (WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA) {
        if (WiFi.softAPIP() != IPAddress(0, 0, 0, 0)) {
          return true;
        }
      }
    }
    // Menyerah ke penjadwal FreeRTOS, mencegah pemicu watchdog
    vTaskDelay(pdMS_TO_TICKS(100)); 
  }
  return false;
}

bool startNetwork(bool firstcall) {
  // mulai WiFi, Ethernet, Eth+AP dengan konfigurasi
  bool hasilOperasi = false;
  if (firstcall) Network.onEvent(onNetEvent);
  
  // Perbaikan anti pola: Hanya mengatur pin Ethernet jika Etheret benar-benar diminta
  if (jaringanMode > 0) {
    predefEthPins();
  }

  bool siapJaringanData = false;
  if (jaringanMode > 0) {
    // Ethernet atau Eth+AP
    if (startEth(firstcall)) {
      if (jaringanMode == 1) {
        // Mode diam: hentikan radio WiFi/BLE untuk berdiam diri (mengkipas pada P4 untuk menghindari terbangunnya C6 melalui posp-hosted)
#if !CONFIG_IDF_TARGET_ESP32P4
        WiFi.mode(WIFI_OFF);
#ifdef APP_BT_ENABLED
        if (btStarted()) btStop();
#endif
#endif
        siapJaringanData = true;
      }
    } else {
      LOG_WRN("Ethernet start failed, falling back to WiFi");
      if (!ethTungguTautan) ETH.end(); // menjaga chip mulai berjalan untuk mendeteksi kabel kemudian
      jaringanMode = 0;
      ethCadangan = true;
      // Perbaikan anti pola: Hanya non-aktifkan NAPT bila mode AP WiFi sedang aktif
      if (WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA) {
        WiFi.AP.enableNAPT(false);
      }
    }
  }

  // Wi-Fi saja, Ethernet gagal, atau Ethernet bersama AP
  if (jaringanMode == 2) izinkanAP = true;
  
  // konek wifi STA, atau AP jika rincian router tidak tersedia
  if (!siapJaringanData) {
    // Tangkap nilai kembali: startWifi kembali benar jika STA menyambung OR AP dimulai dengan sukses
    siapJaringanData = startWifi(firstcall);
    if (!siapJaringanData) {
      LOG_WRN("WiFi initialization failed (STA disconnected and AP failed to start)");
    }
  }
  
  // Perbaikan anti pola: Enforce synchronous jaringan kesiapan sebelum memulai layanan dependen
  if (siapJaringanData) {
    const uint32_t jaringanDataBatasWaktuMs = 15000; // 15 detik untuk memperoleh IP
    siapJaringanData = waitForNetworkConnection(jaringanDataBatasWaktuMs);
    if (!siapJaringanData) {
      LOG_WRN("Network connection timeout");
    }
  }

  // Awal server web adalah langkah penting untuk sukses secara keseluruhan
  bool webPeladenSiap = false;
  bool apakahAPMode = (jaringanMode != 1) && (WiFi.getMode() == WIFI_AP || WiFi.getMode() == WIFI_AP_STA);
  
  // selalu mulai server web (binds semua antarmuka): sebuah stasiun yang menyambung setelah
  // waktu keluar boot, atau kabel ditancapkan nanti, harus masih mencapai halaman
  (void)apakahAPMode;
  webPeladenSiap = startWebServer();
  
#ifdef DEV_ONLY
  devCheck();
#endif
  
  if (webPeladenSiap) {
    runStatusCheck();
    hasilOperasi = true;
	sntp_set_time_sync_notification_cb(timeSyncCallback);
    configTzTime(timezone, ntpPeladen);
  } else {
    snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Failed to complete network setup");
    LOG_WRN("%s", awalSistemKegagalan);
    hasilOperasi = false; // Pertahankan perilaku asli: kegagalan disini gagal seluruh fungsi
  }
  
  if (hasilOperasi) {
    // Mencegah loop tak terbatas dan watchdog reset dengan menambahkan batas waktu habis
    const uint32_t maksimumTungguMs = 30000; // 30 detik maksimum waktu tunggu
    uint32_t tungguAwal = millis();
    while (!dataDaftarBerkasDiperiksa) {
      if (millis() - tungguAwal > maksimumTungguMs) {
        LOG_WRN("Timeout waiting for dataFilesChecked");
        hasilOperasi = false;
        break;
      }
      // Menyerah ke penjadwal FreeRTOS
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
  if (hasilOperasi) LOG_INF("MAC Addr: %s", netMacAddress());
  return hasilOperasi;
}

static IPAddress netLocalIP() { return (jaringanMode > 0) ? ETH.localIP() : WiFi.STA.localIP(); }
static IPAddress netGatewayIP() { return (jaringanMode > 0) ? ETH.gatewayIP() : WiFi.STA.gatewayIP(); }
int netRSSI() { return (jaringanMode == 1) ? 0 : WiFi.STA.RSSI(); }
bool netIsConnected() { return (jaringanMode > 0) ? (ETH.linkUp() && ETH.localIP()) : (WiFi.STA.status() == WL_CONNECTED); }

const char* netMacAddress() {
  static char macTeks[18];
  String mac = (jaringanMode > 0) ? ETH.macAddress() : WiFi.STA.macAddress();
#ifdef ESPNOW_RECEIVER
  if (APstarted) mac = WiFi.AP.macAddress();
#endif
  strlcpy(macTeks, mac.c_str(), sizeof(macTeks));
  return macTeks;
}

const char* formatIPstr(bool ambilAP) {
  // Memutar penyangga pool mendukung hingga 4 panggilan yang bersamaan tanpa kerusakan data
  static char localIP[4][16];
  static uint8_t indeks = 0;
  char* buf = localIP[indeks++ & 3];
  
  IPAddress ipLocal = ambilAP ? WiFi.AP.localIP() : netLocalIP();
  // snprintf mencegah buffer overflow bahkan jika data IP salah bentuk
  snprintf(buf, sizeof(localIP[0]), "%u.%u.%u.%u", ipLocal[0], ipLocal[1], ipLocal[2], ipLocal[3]); 
  return buf;
}

void resetWatchDog(int wdIndeksUrut, uint32_t wdBatasWaktu) {
  // watchdog disesuaikan untuk tugas tertentu
  // tugas ping (0) digunakan sebagai watchdog dalam kasus esp freeze
  static std::atomic<bool> awasiPenjagaDimulai[4] = {false, false, false, false};
  
  // Mencegah array akses diluar-dari-batas
  if (wdIndeksUrut < 0 || wdIndeksUrut >= 4) {
    LOG_ERR("Invalid watchdog index: %d", wdIndeksUrut);
    return;
  }

  if (awasiPenjagaDimulai[wdIndeksUrut].load(std::memory_order_relaxed)) {
    esp_task_wdt_reset();
  } else {
    // setup watchdog pada panggilan pertama untuk indeks ini
    esp_task_wdt_config_t twdt_Konfigurasi = {
      .timeout_ms = wdBatasWaktu,
      .idle_core_mask = (1 << portNUM_PROCESSORS) - 1,
      .trigger_panic = true, // panik batalkan pada peringatan watchdog (mengandung wdt_isr)
    };
    
    // Konfigurasi ulang bila Watchdog bawaan telah diinisialisasi oleh sistem
    esp_err_t galat = esp_task_wdt_reconfigure(&twdt_Konfigurasi);
    if (galat == ESP_ERR_NOT_FOUND) {
      // TWDT belum diinisialisasi, inisialisasi
      galat = esp_task_wdt_init(&twdt_Konfigurasi);
    }
    
    // ESP_ERR_INVALID_STATE saat inisialisasi berarti sistem atau tugas lain sudah melakukannya
    if (galat == ESP_OK || galat == ESP_ERR_INVALID_STATE) {
      // Berlangganan tugas kini ke TWDT
      galat = esp_task_wdt_add(NULL);
      if (galat == ESP_OK || galat == ESP_ERR_INVALID_STATE) {
        // ESP_ERR_INVALID_STATE menandakan tugas sudah terdaftar dan dapat dilanjutkan
        awasiPenjagaDimulai[wdIndeksUrut].store(true, std::memory_order_relaxed);
        esp_task_wdt_reset();
        LOG_INF("WatchDog started for task: %s", pcTaskGetName(NULL));
      } else {
        LOG_ERR("WatchDog failed to add task: %s, error: 0x%X", pcTaskGetName(NULL), galat);
      }
    } else {
      LOG_ERR("WatchDog failed to init/reconfigure for task: %s, error: 0x%X", pcTaskGetName(NULL), galat);
    }
  }
}

static void pingSuccess(esp_ping_handle_t hdl, void *args) {
  //uint32_t elapsed_time;
  //esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &elapsed_time, sizeof(elapsed_time));
  if (DEBUG_MEM) {
    static uint32_t tumpukanMinimum = UINT32_MAX;
    uint32_t bebasTumpukan = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
    if (bebasTumpukan < tumpukanMinimum) {
      tumpukanMinimum = bebasTumpukan;
      if (bebasTumpukan < MIN_STACK_FREE) LOG_WRN("Task ping stack space only: %lu", bebasTumpukan);
      else LOG_INF("Task ping stack space reduced to: %lu", bebasTumpukan);
    }
  }
  resetWatchDog(0, wifiBatasWaktuDetik * 1000 * 2);
  // Hapus penanda kegagalan berulang setelah perangkat aktif dua menit melalui utilsLog.cpp
  if (pingKegagalanTotal) {
    if (pingKegagalanTotal != PING_FAIL_LINK_DOWN) LOG_INF("Gateway answers ping again");
    pingKegagalanTotal = 0;
  }
  runStatusCheck();
}

static void pingTimeout(esp_ping_handle_t hdl, void *args) {
  // pemeriksaan ping digunakan karena esp mungkin mempertahankan koneksi ke gateway yang mungkin tidak dapat digunakan, yang terdeteksi oleh kegagalan ping
  // Sebagian perute tidak membalas ping. Lihat https://github.com/s60sc/ESP32-CAM_MJPEG2SD/issues/221
  // sehingga pengaturan gunakanPing ke false mengabaikan ping gagal jika koneksi masih ada
  resetWatchDog(0, wifiBatasWaktuDetik * 1000 * 2);
  // esp_eth, DHCP dan pengandar Wi-Fi memulihkan tautan dan alamat secara otomatis. Tindak lanjuti hanya jika
  // Masalah berlanjut, dan di Ethernet tidak pernah kembali ke WiFi saat berjalan.
  const uint8_t kegagalanTotalMaksimum = 10; // ~6 menit pada 30 s jeda baku
  if (jaringanMode > 0) {
    if (!ETH.linkUp()) {
      if (pingKegagalanTotal != PING_FAIL_LINK_DOWN) LOG_WRN("Ethernet link down, waiting for cable / switch");
      pingKegagalanTotal = PING_FAIL_LINK_DOWN;
    } else {
      if (pingKegagalanTotal == PING_FAIL_LINK_DOWN) pingKegagalanTotal = 0;
      if (!gunakanPing && netIsConnected()) pingKegagalanTotal = 0; // router yang mengabaikan ping
      else if (++pingKegagalanTotal >= kegagalanTotalMaksimum) {
        doRestart(netIsConnected() ? "Ethernet up but gateway unreachable" : "Ethernet link up but no IP address");
      } else LOG_WRN("Gateway not answering ping (%u/%u)", pingKegagalanTotal, kegagalanTotalMaksimum);
    }
  } else if (ST_SSID[0]) {
    wl_status_t wStat = WiFi.STA.status();
    if (wStat != WL_CONNECTED) {
      if (++pingKegagalanTotal % 4 == 1) {
        LOG_WRN("WiFi not connected (%s), reconnecting ...", wifiStatusStr(wStat));
        WiFi.STA.reconnect();
      }
#ifdef IS_ADBLOCKER
      if (izinkanAP && !APstarted && strlen(AP_Pass) >= 8 && pingKegagalanTotal >= 4) setWifiAP(); // cadangan hotspot
#endif
    } else if (gunakanPing) {
      if (++pingKegagalanTotal >= 4) {
        LOG_WRN("Failed to ping gateway, reconnecting WiFi ...");
        WiFi.STA.reconnect();
        pingKegagalanTotal = 0;
      }
    } else pingKegagalanTotal = 0;
  }
  runStatusCheck();
}

static bool startPing() {
  IPAddress ipAlamatPerangkat = netGatewayIP();
  if (!ipAlamatPerangkat) return false; // Jangan mulai ping sampai gateway diketahui
  ip_addr_t pingDest; 
  IP_ADDR4(&pingDest, ipAlamatPerangkat[0], ipAlamatPerangkat[1], ipAlamatPerangkat[2], ipAlamatPerangkat[3]);
  esp_ping_config_t pingKonfigurasi = ESP_PING_DEFAULT_CONFIG();
  pingKonfigurasi.target_addr = pingDest;  
  pingKonfigurasi.count = ESP_PING_COUNT_INFINITE;
  pingKonfigurasi.interval_ms = wifiBatasWaktuDetik * 1000;
  pingKonfigurasi.timeout_ms = 5000;
  pingKonfigurasi.task_stack_size = PING_STACK_SIZE;
  pingKonfigurasi.task_prio = 1;
  // Atur fungsi panggilan balik tugas ping 
  esp_ping_callbacks_t cbs;
  cbs.on_ping_success = pingSuccess;
  cbs.on_ping_timeout = pingTimeout;
  cbs.on_ping_end = NULL; 
  cbs.cb_args = NULL;
  esp_ping_new_session(&pingKonfigurasi, &cbs, &pingPegangan);
  esp_ping_start(pingPegangan);
  LOG_INF("Started ping monitoring - %s", gunakanPing ? "On" : "Off");
  debugMemory("startPing");
  return true;
}

void stopPing() {
  if (pingPegangan != NULL) {
    esp_ping_stop(pingPegangan);
    esp_ping_delete_session(pingPegangan);
    pingPegangan = NULL;
  }
}

#define EXT_IP_HOST "ipwho.is"
#define EXT_IP_PATH "/"
char luarIP[MAX_IP_LEN] = "Not assigned"; // router eksternal IP
bool jalankanAmbilLuarIP = true;

void getExtIP() {
#ifndef AUXILIARY
  // Dapatkan alamat IP eksternal
  if (jalankanAmbilLuarIP && aturLuarIP) { 
    NetworkClient hclient;
    if (remoteServerConnect(hclient, EXT_IP_HOST, HTTP_PORT, GETEXTIP)) {
      HTTPClient http;
      int httpKode = HTTP_CODE_NOT_FOUND;
      if (http.begin(hclient, EXT_IP_HOST, HTTP_PORT, EXT_IP_PATH)) {
        httpKode = http.GET();
        if (httpKode == HTTP_CODE_OK) {
          String payload = http.getString();
          char nilaiSingkatJson[FILE_NAME_LEN] = "";
          if (getJsonValue(payload.c_str(), "ip", nilaiSingkatJson)) {
            if (strcmp(nilaiSingkatJson, luarIP)) {
              // IP eksternal berubah
              strncpy(luarIP, nilaiSingkatJson, sizeof(luarIP) - 1);
              updateStatus("extIP", luarIP);
              updateStatus("save", "0");
              externalAlert("External IP changed", luarIP);
            } else LOG_INF("External IP: %s", luarIP);
            aturLuarIP = false;
          } else LOG_WRN("'ip' field not present");
          
          if (getJsonValue(payload.c_str(), "latitude", nilaiSingkatJson)) latLon[0] = atof(nilaiSingkatJson);
          else LOG_WRN("'latitude' field not present");
          if (getJsonValue(payload.c_str(), "longitude", nilaiSingkatJson)) latLon[1] = atof(nilaiSingkatJson);
          else LOG_WRN("'longitude' field not present");
        } else LOG_WRN("External IP request failed, error: %d %s", httpKode, http.errorToString(httpKode).c_str());    
        
        if (httpKode != HTTP_CODE_OK) jalankanAmbilLuarIP = false;
        http.end();
      }
      remoteServerClose(hclient);
    }
  }
#endif // AUXILIARY
}


/************** generik fungsi NetworkClientSecure ******************/

#include <esp_crt_bundle.h>
extern const uint8_t x509_Certificate_Bundle_Awal[] __asm__("_binary_x509_crt_bundle_start");
extern const uint8_t x509_Certificate_Bundle_Akhir[]   __asm__("_binary_x509_crt_bundle_end");

static uint8_t failCounts[REMFAILCNT] = {0};

void remoteServerClose(Client& klien) {
  uint32_t percobaanKeAwal = millis();
  uint8_t dumpWadah[64];
  while (klien.available() > 0 && (millis() - percobaanKeAwal < 1000)) klien.read(dumpWadah, sizeof(dumpWadah));
  if (klien.connected()) klien.stop();
}

static bool checkFailureThreshold(const char* inang, uint8_t indeks) {
  // Periksa ambang batas kegagalan
  if (failCounts[indeks] >= MAX_FAIL) {
    if (failCounts[indeks] == MAX_FAIL) {
      LOG_ERR("Abandon %s connection attempt until next rollover", inang);
      failCounts[indeks] = MAX_FAIL + 1;
    }
    return false;
  } 
  return true;
}

bool remoteServerConnect(Client& klien, const char* inang, uint16_t port, uint8_t indeks) {
  if (klien.connected()) return true;
  // server remote ada pertama cek ada / tersedia
  NetworkClient tcp;
  bool ok = tcp.connect(inang, port);
  tcp.stop();
  if (!ok) {
    LOG_WRN("Server %s not reachable", inang);
    return false;
  }

  if (checkFailureThreshold(inang, indeks)) {
    // loop koneksi
    uint32_t start = millis();
    while (!klien.connected()) {
      if (klien.connect(inang, port)) break;
      if (millis() - start > (uint32_t)responsBatasWaktuDetik * 1000) break;
      delay(500); 
    }
    // Status akhir & kesalahan pelaporan
    if (klien.connected()) {
      failCounts[indeks] = 0;
      return true;
    }
    failCounts[indeks]++;
    LOG_WRN("Failed to connect to %s", inang);
  }
  return false;
}

static bool remoteServerConnectSec(NetworkClientSecure& klien, const char* inang, uint16_t port, uint8_t indeks) {
  if (checkFailureThreshold(inang, indeks)) {
    // Operasi tambahan untuk klien yang aman
    if (waktuSinkron || !gunakanAman) {
      if (ESP.getFreeHeap() <= TLS_HEAP) {
        LOG_WRN("Insufficient heap %s for %s TLS session", fmtSize(ESP.getFreeHeap()), inang);
        failCounts[indeks]++;
        return false;
      }
      if (remoteServerConnect(static_cast<Client&>(klien), inang, port, indeks)) return true;
      else {
        // gagal menyambung dalam waktu teralokasi
        // 'Memori alokasi gagal' mengindikasikan kurangnya ruang heap
        // 'Kesalahan Generik' dapat mengindikasikan kegagalan DNS
        char buf[100];
        int galat = klien.lastError(buf, sizeof(buf));
        LOG_WRN("Failed to %s connect to %s: Err %d: %s", gunakanAman ? "securely" : "insecurely", inang, galat, buf);
        return false;
      }
    } else LOG_WRN("Remote server certificate checks require a valid device datetime");
  }
  return false;
}

bool remoteServerConnect(NetworkClientSecure& klien, const char* inang, uint16_t port, const char* sertifikat, uint8_t indeks) {
  // Atur keamanan menggunakan sert publik sendiri
  if (gunakanAman) klien.setCACert(sertifikat);
  else klien.setInsecure(); 
  return remoteServerConnectSec(klien, inang, port, indeks);
}

bool remoteServerConnect(NetworkClientSecure& klien, const char* inang, uint16_t port, uint8_t indeks) {
  // Atur keamanan menggunakan serts dari IDF ESP x509 Sertifikat Bundle
  if (gunakanAman) klien.setCACertBundle(x509_Certificate_Bundle_Awal, (size_t)(x509_Certificate_Bundle_Akhir - x509_Certificate_Bundle_Awal)); 
  else klien.setInsecure(); 
  return remoteServerConnectSec(klien, inang, port, indeks);
}

void remoteServerReset() {
  // reset jumlah gagal
  for (uint8_t i = 0; i < REMFAILCNT; i++) failCounts[i] = 0;
}
