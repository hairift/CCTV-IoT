// Menyediakan server web untuk mengendalikan aplikasi pengguna
// 
// s60sc 2022 - 2026

#include "appGlobals.h"

#define MAX_HANDLERS 12

char masukBerkasNama[IN_FILE_NAME_LEN];
// Sediakan 96 bita untuk kunci dan nilai tersandi. Titik dua dan garis miring masing-masing menjadi tiga karakter.
// nilai yang ditolak seperti URL panjang dengan "400 string query tidak valid"
#define QUERY_LEN (FILE_NAME_LEN + 3 * IN_FILE_NAME_LEN)
static char variabel[QUERY_LEN];
static char value[IN_FILE_NAME_LEN];
static char retainTindakan[2];
int segarkanNilaiSingkat = 5000; // msecs

static httpd_handle_t httpPeladen = NULL; // Port server web
static std::atomic<int> fdWs{-1}; // kaus kaki websoket
static httpd_handle_t sseSoketHD = NULL; // Dukungan SSE
static int sseSoketFD = -1;
static SemaphoreHandle_t sseMutex = NULL;
bool gunakanHttps = false;
bool gunakanAman = false;
bool jantungDenyutSelesai = false;

static byte* chunk;

// Variabel statik cache otorisasi
static char diharapkanAutentikasiTembolok[128] = {0};
static bool autentikasiTembolokValid = false;

esp_err_t sendChunks(File df, httpd_req_t *req, bool chunkingAkhir) {   
  // gunakan pengkodean terong untuk mengirim isi besar ke peramban
  size_t chunksize = 0;
  esp_err_t hasilOperasi = ESP_OK;
  const size_t sendBlokUkuranData = 1440; // Aligned dengan nilai baku dari TCP_MSS (1440) - kapasitas maksimum aman dalam inti arduino-esp32 resmi, untuk kontrol aliran lwip optimal
  while ((chunksize = df.read(chunk, sendBlokUkuranData))) {
  	hasilOperasi = httpd_resp_send_chunk(req, (char*)chunk, chunksize);
    if (hasilOperasi != ESP_OK) break;
    // httpd_sess_update_lru_counter(req->handle, httpd_req_to_sockfd(req));
  } 
  if (chunkingAkhir) {
    df.close();
    if (hasilOperasi == ESP_OK) httpd_resp_sendstr_chunk(req, NULL);
  }
  if (hasilOperasi != ESP_OK) LOG_WRN("Failed to send to browser: %s, err %s", masukBerkasNama, espErrMsg(hasilOperasi));
  return hasilOperasi;
}

static void sendEscaped(httpd_req_t* req, const char* s) {
  // Teks HTML-escape kedalam respon chunk
  char buf[64];
  size_t n = 0;
  for (; *s; s++) {
    const char* rep = NULL;
    switch (*s) {
      case '<': rep = "&lt;"; break;
      case '>': rep = "&gt;"; break;
      case '&': rep = "&amp;"; break;
      case '"': rep = "&quot;"; break;
      case '\'': rep = "&#39;"; break;
    }
    size_t rl = rep ? strlen(rep) : 1;
    if (n + rl >= sizeof(buf)) { httpd_resp_send_chunk(req, buf, n); n = 0; }
    if (rep) { memcpy(buf + n, rep, rl); n += rl; }
    else buf[n++] = *s;
  }
  if (n) httpd_resp_send_chunk(req, buf, n);
}

esp_err_t fileHandler(httpd_req_t* req, bool download) {
  // kirim berkas ke peramban
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  if (!strcmp(masukBerkasNama, LOG_FILE_PATH)) flush_log(false);
  File df = STORAGE.open(masukBerkasNama);
  if (!df) {
    LOG_WRN("File does not exist or cannot be opened: %s", masukBerkasNama);
    httpd_resp_send_404(req);
    return ESP_FAIL;
  } 
  if (!df.size()) {
    // berkas kosong
    df.close();
    httpd_resp_sendstr(req, NULL);
    return ESP_OK;
  }
  
  // Periksa apakah peramban sudah memiliki versi berkas ini
  static char etag[32]; // httpd menyimpan penunjuk nilai kepala hingga respons terkirim
  snprintf(etag, sizeof(etag), "\"%x-%lx\"", (unsigned)df.size(), (unsigned long)df.getLastWrite());
  char masukVer[32];
  if (httpd_req_get_hdr_value_str(req, "If-None-Match", masukVer, sizeof(masukVer)) == ESP_OK && !strcmp(masukVer, etag)) {
    // telah memiliki versi cache, tidak perlu untuk mengirim kembali
    df.close();
    httpd_resp_set_status(req, "304 Not Modified");
    return httpd_resp_send(req, NULL, 0);
  }
  // versi ini tidak cache, jadi kirimkan
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
  httpd_resp_set_hdr(req, "ETag", etag);
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  return (download) ? downloadFile(df, req) : sendChunks(df, req);
}

static void displayLog(httpd_req_t *req) {
  // log keluaran ram ke peramban
  if (jenisLog == 0) {
    int penunjukAwal = getLogStartPtr(mlogAkhir);
    int penunjukAkhir = mlogAkhir;   
    httpd_resp_set_type(req, "text/plain"); 
    
    // log keluaran dalam potongan
    do {
      int potonganMaksimum = penunjukAwal < penunjukAkhir ? penunjukAkhir - penunjukAwal : RAM_LOG_LEN - penunjukAwal;
      size_t potonganUkuranData = std::min(CHUNKSIZE, potonganMaksimum);    
      if (potonganUkuranData > 0) httpd_resp_send_chunk(req, logIsiPesan + penunjukAwal, potonganUkuranData); 
      penunjukAwal += potonganUkuranData;
      if (penunjukAwal >= RAM_LOG_LEN) penunjukAwal = 0;
    } while (penunjukAwal != penunjukAkhir);
    httpd_resp_sendstr_chunk(req, NULL);
  } 
}

void updateAuthCache() {
  // Pra-commute dan cache nilai otorisasi yang diharapkan
  if (Auth_Name[0] && Auth_Pass[0]) {
    size_t credPanjang = strlen(Auth_Name) + strlen(Auth_Pass) + 2; // +2 untuk titik dua & pengakhir
    char credentials[credPanjang];
    snprintf(credentials, credPanjang, "%s:%s", Auth_Name, Auth_Pass);
    const char* tersandiCreds = encode64(credentials);
    size_t diharapkanPanjang = (sizeof("Basic ") - 1) + strlen(tersandiCreds) + 1;
    
    if (diharapkanPanjang < sizeof(diharapkanAutentikasiTembolok)) {
      snprintf(diharapkanAutentikasiTembolok, sizeof(diharapkanAutentikasiTembolok), "Basic %s", tersandiCreds);
      autentikasiTembolokValid = true;
    } else {
      autentikasiTembolokValid = false; // Kredensial terlalu panjang untuk cache tetap
    }
  } else {
    diharapkanAutentikasiTembolok[0] = '\0';
    autentikasiTembolokValid = false;
  }
}

bool checkAuth(httpd_req_t* req) {
#if USE_EMBEDDED
  if (!appSpecificRequestCheck(req)) return false; // CSRF / DNS rebinding guard
#endif
  // periksa apakah otentikasi diperlukan
  if (Auth_Name[0] && Auth_Pass[0]) {
    // Inisialisasi malas dari kredensial cache bila belum valid
    if (!autentikasiTembolokValid) {
      updateAuthCache();
    }

    // Fallback menyangkal bila cache tidak dapat dibangun (misalnya, kredensial melampaui ukuran cache)
    if (!autentikasiTembolokValid) {
      httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic");
      httpd_resp_set_status(req, "401 Unauthorised");
      httpd_resp_sendstr(req, NULL);
      return false;
    }

    size_t autentikasiHdrPanjang = httpd_req_get_hdr_value_len(req, "Authorization");
    bool terautentikasi = false;

    if (autentikasiHdrPanjang) {
      // kredensial pemeriksaan yang diberikan valid
      size_t autentikasiPanjang = autentikasiHdrPanjang + 1;
      char auth[autentikasiPanjang];
      if (httpd_req_get_hdr_value_str(req, "Authorization", auth, autentikasiPanjang) == ESP_OK) {
        if (strcmp(auth, diharapkanAutentikasiTembolok) == 0) {
          terautentikasi = true;
        }
      }
    }
    
    if (!terautentikasi) {
      // tidak terotentikasi
      httpd_resp_set_hdr(req, "WWW-Authenticate", "Basic");
      httpd_resp_set_status(req, "401 Unauthorised");
      httpd_resp_sendstr(req, NULL);
      return false;
    }
  }
  return true; // otentikasi ok atau tidak dibutuhkan
}

bool isPathTraversal(const char* path) {
  if (!path) return false;
  return strstr(path, "../") || strstr(path, "..\\") ||
         strstr(path, "/..") || strstr(path, "\\..") ||
         !strcmp(path, "..");
}

static esp_err_t indexHandler(httpd_req_t* req) {
  strcpy(masukBerkasNama, INDEX_PAGE_PATH);
  if (isPathTraversal(masukBerkasNama)) {
    LOG_WRN("Path traversal attempt detected in index: %s", masukBerkasNama);
    httpd_resp_send_404(req);
    return ESP_FAIL;
  }  // pemeriksaan pertama jika sebuah kegagalan startup perlu dilaporkan
  if (awalSistemKegagalan[0]) {
    httpd_resp_set_type(req, "text/html");
    httpd_resp_sendstr_chunk(req, failHalamanS_Html);
    sendEscaped(req, awalSistemKegagalan); // berisi URL yang diberikan pengguna
    httpd_resp_sendstr_chunk(req, failHalamanE_Html);
    httpd_resp_sendstr_chunk(req, NULL);
    return ESP_OK;
  }
  // Tampilkan wifi wifi jika tidak diset, menggunakan mode akses point
  if (!STORAGE.exists(INDEX_PAGE_PATH) && (!netIsConnected() || !ST_SSID[0])) {
    // Buka halaman setup wifi dasar
    httpd_resp_set_type(req, "text/html");
    return httpd_resp_sendstr(req, persiapanHalaman_Html);
  } else if (!checkAuth(req)) return ESP_OK; // periksa apakah otentikasi diperlukan & dilewati
#if USE_EMBEDDED
  if (appSpecificPageHandler(req, INDEX_PAGE_PATH) == ESP_OK) return ESP_OK; // halaman terbina
#endif
  return fileHandler(req);
}

esp_err_t extractHeaderVal(httpd_req_t *req, const char* variabel, char* value, size_t nilaiUkuranData) {
  // periksa apakah daerah header ada, jika begitu nilai ekstrak
  esp_err_t hasilOperasi = ESP_FAIL;
  size_t hdrFieldPanjang = httpd_req_get_hdr_value_len(req, variabel);
  if (!hdrFieldPanjang) return ESP_ERR_INVALID_ARG; // tajuk tidak ada
  else if (hdrFieldPanjang >= nilaiUkuranData - 1) LOG_WRN("Field %s value too long (%d)", variabel, hdrFieldPanjang);
  else {
    hasilOperasi = httpd_req_get_hdr_value_str(req, variabel, value, hdrFieldPanjang + 1);
    if (hasilOperasi != ESP_OK) LOG_ERR("Value for %s could not be retrieved: %s", variabel, espErrMsg(hasilOperasi));
  }
  return hasilOperasi;
}

esp_err_t extractQueryKeyVal(httpd_req_t *req, char* variabel, char* value, size_t nilaiUkuranData) {
  // get variabel dan nilai pasangan dari URL query
  size_t kueriPanjang = httpd_req_get_url_query_len(req) + 1;
  if (kueriPanjang > QUERY_LEN) {
    LOG_ERR("Query string too long");
    httpd_resp_set_status(req, "400 Invalid query string");
    httpd_resp_sendstr(req, NULL);
    return ESP_FAIL;
  }
  httpd_req_get_url_query_str(req, variabel, kueriPanjang);
  // ekstrak kunci
  char* penunjukAkhir = strchr(variabel, '=');
  if (penunjukAkhir != NULL) {
    *penunjukAkhir = 0; // membagi variabel menjadi 2 string, pertama adalah nama kunci
    urlDecode(penunjukAkhir + 1); // decode sebelum menyalin, bentuk dikodekan hingga 3x lebih lama
    if (strlen(penunjukAkhir + 1) >= nilaiUkuranData) {
      LOG_WRN("Value for %s too long", variabel);
      httpd_resp_set_status(req, "400 Value too long");
      httpd_resp_sendstr(req, NULL);
      return ESP_FAIL;
    }
    strlcpy(value, penunjukAkhir + 1, nilaiUkuranData);
    urlDecode(variabel);
    if (strlen(variabel) >= FILE_NAME_LEN) variabel[FILE_NAME_LEN - 1] = 0; // kunci pergi ke buffer FILE_NAME_LEN
    if (isPathTraversal(variabel) || isPathTraversal(value)) {
      LOG_WRN("Path traversal attempt detected in query string");
      httpd_resp_set_status(req, "400 Bad Request");
      httpd_resp_sendstr(req, "Path traversal not allowed");
      return ESP_FAIL;
    }  
  } else {
  	urlDecode(variabel);
    LOG_ERR("Invalid query string %s", variabel);
    httpd_resp_set_status(req, "400 Invalid query string");
    httpd_resp_sendstr(req, NULL);
    return ESP_FAIL;
  }
  return ESP_OK;
}

// Fungsi pencarian MIME tabel dan pembantu
struct MimeEntry {
    const char* ext;
    const char* mime;
};

static const MimeEntry mimeTabel[] = {
    {".html", "text/html"},
    {".htm",  "text/html"},
    {".js",   "text/javascript"},
    {".css",  "text/css"},
    {".txt",  "text/plain"},
    {".ico",  "image/x-icon"},
    {".svg",  "image/svg+xml"},
    {NULL,    NULL} // Sentinel
};

static const char* getMimeType(const char* filename) {
    if (!filename) return "application/octet-stream";
    const char* titik = strrchr(filename, '.');
    if (titik) {
        for (size_t i = 0; mimeTabel[i].ext != NULL; i++) {
            // Perbandingan kasus tidak sensitif bagi ekstensi berkas
            if (strcasecmp(titik, mimeTabel[i].ext) == 0) {
                return mimeTabel[i].mime;
            }
        }
    }
    return "application/octet-stream"; // Jatuh baku bagi tipe yang tak dikenal
}

static esp_err_t webHandler(httpd_req_t* req) {
    if (!checkAuth(req)) return ESP_OK;
    
    // Kembalikan halaman web yang diperlukan atau komponen untuk peramban menggunakan nama berkas dari string query
    size_t kueriPanjang = httpd_req_get_url_query_len(req) + 1;
    if (kueriPanjang > FILE_NAME_LEN) { // nama berkas: menjaga batas asli
        LOG_ERR("Query string too long");
        httpd_resp_set_status(req, "400 Invalid query string");
        httpd_resp_sendstr(req, NULL);
        return ESP_FAIL;
    }
    
    httpd_req_get_url_query_str(req, variabel, kueriPanjang);
    urlDecode(variabel);

    // Buang parameter versi tembolok seperti common.js?v=41
    char* qmark = strchr(variabel, '?');
    if (qmark != NULL) *qmark = '\0';
    char* ampersand = strchr(variabel, '&');
    if (ampersand != NULL) *ampersand = '\0';

#if USE_EMBEDDED
    if (!strcmp(variabel, "OTA.htm")) {
      httpd_resp_send_404(req); // Gunakan halaman OTA di webPages.h
      return ESP_OK;
    } else if (appSpecificPageHandler(req, variabel) == ESP_OK) return ESP_OK; // Kembalikan halaman dari webPages.h
#endif

    // Kasus khusus untuk halaman hardcode OTA, jika indeks html rusak
    if (!strcmp(variabel, "OTA.htm")) {
        httpd_resp_set_type(req, "text/html");
        return httpd_resp_sendstr(req, otaHalaman_Html);
    }

    // Bangun path penuh terlebih dahulu
    int dlen = snprintf(masukBerkasNama, sizeof(masukBerkasNama), "%s/%s", DATA_DIR, variabel);               
    if (dlen < 0 || dlen >= sizeof(masukBerkasNama)) {
        LOG_WRN("File name truncated or snprintf error");
        httpd_resp_send_404(req);
        return ESP_FAIL;
    }

    // Satu pemeriksaan jalur traversal yang kuat sesudah konstruksi jalur
    if (isPathTraversal(masukBerkasNama)) {
        LOG_WRN("Path traversal attempt detected in formatted path: %s", masukBerkasNama);
        httpd_resp_send_404(req);
        return ESP_FAIL;
    }

    // Tentukan tipe MIME melalui tabel pencarian
    httpd_resp_set_type(req, getMimeType(variabel));

    return fileHandler(req);
}

static esp_err_t controlHandler(httpd_req_t *req) {
  // proses kontrol query dari peramban 
  // memperoleh rincian dari string query
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  if (!checkAuth(req)) return ESP_OK;
  if (extractQueryKeyVal(req, variabel, value, sizeof(value)) != ESP_OK) return ESP_FAIL;
  // Jawaban adalah teks polos (baku teks/html akan mengrender masukan pengguna tercermin)
  httpd_resp_set_type(req, "text/plain");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  if (!strcmp(variabel, "displayLog")) {
    displayLog(req);
    return ESP_OK;
  }    
  if (!strcmp(variabel, "reset")) {
    httpd_resp_sendstr(req, NULL); // stop browser resending reset
    doRestart(value); 
    return ESP_OK;
  }
  if (!strcmp(variabel, "startOTA")) {
    if (strstr(value, "..") != NULL || strchr(value, '/') != NULL || strchr(value, '\\') != NULL) {
      LOG_WRN("Path traversal attempt in startOTA: %s", value);
      httpd_resp_send_404(req);
      return ESP_FAIL;
    }
    snprintf(masukBerkasNama, IN_FILE_NAME_LEN - 1, "%s/%s", DATA_DIR, value);
    httpd_resp_sendstr(req, NULL);
    return ESP_OK;
  }
  // Jika appSpecificWebHandler() tidak menangani permintaan, coba updateStatus()
  if (appSpecificWebHandler(req, variabel, value) == ESP_FAIL) {
    updateStatus(variabel, value);
    httpd_resp_sendstr(req, NULL);
  }  
  return ESP_OK;
}

static esp_err_t statusHandler(httpd_req_t *req) {
  if (!checkAuth(req)) return ESP_OK;
  uint8_t filter = (uint8_t)httpd_req_get_url_query_len(req); // nomor filter panjang dari string query
  buildJsonString(filter);
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(req, "Cache-Control", "no-store");
  httpd_resp_sendstr(req, tampunganJson);
  return ESP_OK;
}

// Pengurai terbatas untuk objek datar {"key":"value",...}
static const char* jsonToken(const char* p, const char* end, char* keluar, size_t cap) {
  size_t n = 0;
  while (p < end && isspace((unsigned char)*p)) p++;
  if (p >= end) return NULL;
  if (*p == '"') {
    for (p++; p < end && *p != '"'; ) {
      char c = *p++;
      if (c == '\\' && p < end) {
        c = *p++;
        if (c == 'n') c = '\n';
        else if (c == 't') c = '\t';
        else if (c == 'u') {
          unsigned v = 0;
          for (int i = 0; i < 4 && p < end; i++, p++) v = v * 16 + (isdigit((unsigned char)*p) ? *p - '0' : (tolower((unsigned char)*p) - 'a' + 10) & 0xF);
          c = v < 0x80 ? (char)v : '?';
        }
      }
      if (n + 1 < cap) keluar[n++] = c;
    }
    if (p >= end) return NULL;
    p++; // tutup tanda kutip
  } else {
    for (; p < end && *p != ',' && *p != '}' && *p != ':'; p++)
      if (n + 1 < cap && !isspace((unsigned char)*p)) keluar[n++] = *p;
  }
  keluar[n] = 0;
  return p;
}

bool parseJson(int rxUkuranData) {
  // proses json dalam tampunganJson untuk mengekstrak kunci terformat dengan benar: pasangan nilai
  bool hasilBalikTindakan = false;
  if (rxUkuranData < 2 || rxUkuranData >= JSON_BUFF_LEN) {
    LOG_WRN("Received json size invalid %d", rxUkuranData);
    return false;
  }
  tampunganJson[rxUkuranData] = 0; // terminator
  const char* p = tampunganJson;
  const char* end = tampunganJson + rxUkuranData;
  while (p < end && *p != '{') p++;
  if (p++ >= end) return false;
  while (p && p < end) {
    while (p < end && (isspace((unsigned char)*p) || *p == ',')) p++;
    if (p >= end || *p == '}') break;
    p = jsonToken(p, end, variabel, FILE_NAME_LEN);
    while (p && p < end && isspace((unsigned char)*p)) p++;
    if (!p || p >= end || *p != ':') break;
    p = jsonToken(p + 1, end, value, sizeof(value));
    if (!p) break;
    if (!strcmp(variabel, "action")) {
      strlcpy(retainTindakan, value, sizeof(retainTindakan));
      hasilBalikTindakan = true;
    } else updateStatus(variabel, value);
  }
  return hasilBalikTindakan;
}

static esp_err_t sseHandler(httpd_req_t *req) {
  if (!checkAuth(req)) return ESP_OK;
  if (sseMutex == NULL) sseMutex = xSemaphoreCreateMutex();
  // aktifkan Rangkaian Server Terkirim
  const char sseKepala[] = "HTTP/1.1 200 OK\r\n"
                          "Cache-Control: no-store\r\n"
                          "Connection: keep-alive\r\n"
                          "Access-Control-Allow-Origin: *\r\n"
                          "Content-Type: text/event-stream\r\n\r\n"
                          "retry: 5000\r\n\r\n";
  int fdLama = -1;
  if (sseMutex && xSemaphoreTake(sseMutex, pdMS_TO_TICKS(200)) == pdTRUE) {
    fdLama = sseSoketFD;
    sseSoketHD = req->handle;
    sseSoketFD = httpd_req_to_sockfd(req);
    int hasilOperasi = httpd_socket_send(sseSoketHD, sseSoketFD, sseKepala, strlen(sseKepala), 0);
    if (hasilOperasi < 0) {
      sseSoketFD = -1;
      sseSoketHD = NULL;
    }
    xSemaphoreGive(sseMutex);
  }
  if (fdLama >= 0 && fdLama != sseSoketFD) killSocket(fdLama);
  return ESP_OK;
}

static void onClose(httpd_handle_t hd, int fd) {
  // SSE
  if (sseMutex && xSemaphoreTake(sseMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    if (fd == sseSoketFD) {
      sseSoketFD = -1;
      sseSoketHD = NULL;
    }
    xSemaphoreGive(sseMutex);
  } else if (fd == sseSoketFD) {
    sseSoketFD = -1;
    sseSoketHD = NULL;
  }

  // WebSocket
  if (fd == fdWs.load(std::memory_order_relaxed)) {
    LOG_VRB("websocket %d closed", fd);
    fdWs.store(-1, std::memory_order_relaxed);
    appSpecificWsHandler("X");
  } 
  close(fd);
}

#define SSESEP "\r\n\r\n" // Pemisah peristiwa SSE
void sendSSE(const char* jenisPeristiwa, const char* dataPeristiwa) {
  // kirim data kejadian ke peramban (diserialisasi di tugas FreeRTOS)
  if (sseSoketFD <= 0 || sseSoketHD == NULL || sseMutex == NULL) return;
  if (xSemaphoreTake(sseMutex, pdMS_TO_TICKS(100)) != pdTRUE) return;
  if (sseSoketFD > 0 && sseSoketHD != NULL) {
    char pesanPeristiwa[32];
    int pesanPanjang = snprintf(pesanPeristiwa, sizeof(pesanPeristiwa), "event: %s\ndata: ", jenisPeristiwa);
    if (pesanPanjang >= (int)sizeof(pesanPeristiwa)) pesanPanjang = sizeof(pesanPeristiwa) - 1;
    int hasilOperasi = httpd_socket_send(sseSoketHD, sseSoketFD, pesanPeristiwa, pesanPanjang, 0);
    if (hasilOperasi >= 0) hasilOperasi = httpd_socket_send(sseSoketHD, sseSoketFD, dataPeristiwa, strlen(dataPeristiwa), 0);
    if (hasilOperasi >= 0) hasilOperasi = httpd_socket_send(sseSoketHD, sseSoketFD, SSESEP, (sizeof(SSESEP) - 1), 0);
    if (hasilOperasi == HTTPD_SOCK_ERR_TIMEOUT) esp_rom_printf("SENDSSE: Timeout/interrupted while using socket\n");
    else if (hasilOperasi == HTTPD_SOCK_ERR_FAIL) {
      esp_rom_printf("SENDSSE: Unrecoverable error while using socket\n");
      sseSoketFD = -1;
      sseSoketHD = NULL;
    }
    else if (hasilOperasi == HTTPD_SOCK_ERR_INVALID) {
      esp_rom_printf("SENDSSE: Invalid arguments %s, %s\n", jenisPeristiwa, dataPeristiwa);
      sseSoketFD = -1;
      sseSoketHD = NULL;
    }
  }
  xSemaphoreGive(sseMutex);
}

static esp_err_t updateHandler(httpd_req_t *req) {
  if (!checkAuth(req)) return ESP_OK;
  // update massal dari konfigurasi, ekstrak pasangan kunci dari string json diterima
  // menerima seluruh tubuh pada peningkatan ofset (ditulis overwritten per potongan)
  size_t total = req->content_len;
  if (!total || total >= JSON_BUFF_LEN) {
    httpd_resp_set_status(req, "413 Payload Too Large");
    httpd_resp_sendstr(req, NULL);
    return ESP_OK;
  }
  size_t got = 0;
  int timeouts = 0;
  while (got < total) {
    int hasilBalik = httpd_req_recv(req, tampunganJson + got, total - got);
    if (hasilBalik == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 5) continue;
    if (hasilBalik <= 0) {
      LOG_WRN("Update request failed with status %i", hasilBalik);
      break;
    }
    got += hasilBalik;
  }
  httpd_resp_sendstr(req, NULL);
  if (got == total && parseJson((int)got)) appSpecificWebHandler(req, "action", retainTindakan);
  return got == total ? ESP_OK : ESP_FAIL;
}

void progress(size_t prg, size_t sz) {
  static uint8_t pcKemajuan = 0;
  if (calcProgress(prg, sz, 5, pcKemajuan)) LOG_INF("OTA uploaded %d%%", pcKemajuan); 
}

esp_err_t uploadHandler(httpd_req_t *req) {
  if (!checkAuth(req)) return ESP_OK;
  // upload berkas untuk penyimpanan atau pemutakhiran firmware
  esp_err_t hasilOperasi = ESP_OK;
  size_t ukuranDataBerkas = req->content_len;
  size_t rxUkuranData = min(ukuranDataBerkas, (size_t)JSON_BUFF_LEN);
  int bitaBaca = -1;
  LOG_INF("Upload file %s", masukBerkasNama);
  
  if (isPathTraversal(masukBerkasNama)) {
    LOG_WRN("Path traversal attempt detected in upload: %s", masukBerkasNama);
    httpd_resp_send_404(req);
    return ESP_FAIL;
  }
  
  if (strstr(masukBerkasNama, ".bin") != NULL) {
    // partsi update - sketsa atau SPIFFS
    LOG_INF("Firmware update using file %s", masukBerkasNama);
    OTAprereq();
    if (fdWs.load(std::memory_order_relaxed) >= 0) httpd_sess_trigger_close(httpPeladen, fdWs);
    // sebuah spiffs binari harus memiliki 'spiffs' dalam nama berkas
    int perintah = (strstr(masukBerkasNama, "spiffs") != NULL) ? U_SPIFFS : U_FLASH;
    if (perintah == U_SPIFFS) STORAGE.end(); // tutup sistem berkas yang relevan
    bool otaOk = false;
    if (Update.begin(UPDATE_SIZE_UNKNOWN, perintah)) {
      do {
        bitaBaca = httpd_req_recv(req, tampunganJson, rxUkuranData);
        if (bitaBaca < 0) {  
          if (bitaBaca == HTTPD_SOCK_ERR_TIMEOUT) {
            delay(10);
            continue;
          } else {
            LOG_WRN("Upload request failed with status %i", bitaBaca);
            break;
          }
        }
        Update.write((uint8_t*)tampunganJson, (size_t)bitaBaca);
        Update.onProgress(progress);
        ukuranDataBerkas -= bitaBaca;
      } while (bitaBaca > 0);
      if (!ukuranDataBerkas) otaOk = Update.end(true); // true untuk mengatur ukuran ke kemajuan saat ini
    }
    if (!otaOk) {
      if (!Update.hasError()) Update.abort();
      LOG_WRN("OTA failed: %s", Update.hasError() ? Update.errorString() : "upload incomplete");
    } else LOG_INF("OTA update complete for %s", perintah == U_FLASH ? "Sketch" : "SPIFFS");
    httpd_resp_set_hdr(req, "Connection", "close");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_sendstr(req, otaOk ? "OTA update complete, restarting ..." : "OTA update failed, restarting ...");   
    doRestart("Restart after OTA");

  } else {
    // buat / ganti berkas data pada penyimpanan
    File uf = STORAGE.open(masukBerkasNama, FILE_WRITE);
    if (!uf) LOG_WRN("Failed to open %s on storage", masukBerkasNama);
    else {
      // ambil isi berkas
      do {
        bitaBaca = httpd_req_recv(req, tampunganJson, rxUkuranData);
        if (bitaBaca < 0) {  
          if (bitaBaca == HTTPD_SOCK_ERR_TIMEOUT) {
            delay(10);
            continue;
          } else {
            LOG_WRN("Upload request failed with status %i", bitaBaca);
            break;
          }
        }
        uf.write((const uint8_t*)tampunganJson, bitaBaca);
      } while (bitaBaca > 0);
      uf.close();
      hasilOperasi = bitaBaca < 0 ? ESP_FAIL : ESP_OK;
      httpd_resp_sendstr(req, hasilOperasi == ESP_OK ? "Completed upload file" : "Failed to upload file, retry");
      if (hasilOperasi == ESP_OK) LOG_INF("Uploaded file %s", masukBerkasNama);
      else LOG_WRN("Failed to upload file %s", masukBerkasNama);     
    }
  }
  return hasilOperasi;
}

static esp_err_t setupHandler(httpd_req_t *req) {
  if (!checkAuth(req)) return ESP_OK;
  // Pindai jaringan WiFi
  // terikat, SSIDs melarikan diri, di paling banyak 20 jaringan, JSON valid juga dengan tidak ditemukan
  int w = (jaringanMode == 0) ? WiFi.scanNetworks() : 0;
  // Mulai membangun string JSON
  char* p = tampunganJson;
  char* end = tampunganJson + JSON_BUFF_LEN - 4;
  p += snprintf(p, end - p, "{\"networks\":[");
  for (int i = 0; i < w && i < 20 && p < end - 160; ++i) {
    p += snprintf(p, end - p, "%s{\"ssid\":\"", i ? "," : "");
    String ssid = WiFi.SSID(i); // menjaga string tetap hidup ketika membaca buffer
    for (const char* c = ssid.c_str(); *c && p < end - 100; c++) {
      if (*c == '"' || *c == '\\') *p++ = '\\';
      *p++ = ((unsigned char)*c < 0x20) ? '?' : *c;
    }
    p += snprintf(p, end - p, "\",\"encryption\":\"%s\",\"strength\":\"%ld\"}", getEncType(i), (long)WiFi.RSSI(i));
  }
  snprintf(p, tampunganJson + JSON_BUFF_LEN - p, "]}");
  if (w > 0) WiFi.scanDelete();
  // Set tipe respon ke JSON dan mengirim JSON
  httpd_resp_set_type(req, "application/json");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "Content-Type");
  httpd_resp_sendstr(req, tampunganJson);
  return ESP_OK;
}


static esp_err_t sendCrossOriginHeader(httpd_req_t *req) {
  // mencegah CORS dari permintaan memblokir
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Access-Control-Max-Age", "600");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "POST,GET,HEAD,OPTIONS");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Headers", "*");
  httpd_resp_set_status(req, "204");
  httpd_resp_sendstr(req, NULL); 
  return ESP_OK;
}

static bool checkWsSocketStatus() {
  // Periksa apakah sambungan aktif dan merupakan WebSocket (0: tidak valid, 1: http, 2: ws)
  return (httpd_ws_get_fd_info(httpPeladen, fdWs) == HTTPD_WS_CLIENT_WEBSOCKET) ? true : false;
}

bool wsAsyncSendText(const char* wsData) {
  // websockets mengirim fungsi teks, digunakan untuk pencatatan sinkron dan pemutakhiran status
  if (checkWsSocketStatus()) {
    // kirim bila koneksi aktif
    httpd_ws_frame_t wsPkt;
    memset(&wsPkt, 0, sizeof(httpd_ws_frame_t));
    wsPkt.payload = (uint8_t*)wsData;
    wsPkt.len = strlen(wsData);
    wsPkt.type = HTTPD_WS_TYPE_TEXT;
    wsPkt.final = true;
    esp_err_t hasilBalik = httpd_ws_send_frame_async(httpPeladen, fdWs, &wsPkt);
    if (hasilBalik != ESP_OK) LOG_VRB("websocket send failed with %s", esp_err_to_name(hasilBalik));
    return hasilBalik == ESP_OK ? true : false;
  } 
  return false;
}

bool wsAsyncSendJson(const char* jenisData, const char* wsData) {
  // bangun json untuk mengirim
  char wsJson[strlen(jenisData) + strlen(wsData) + 30];
  sprintf(wsJson, "{\"type\":\"%s\",\"payload\":{%s}}", jenisData, wsData);
  return wsAsyncSendText(wsJson);
}

void wsAsyncSendBinary(uint8_t* data, size_t len) {
  // websockets mengirim fungsi binari, digunakan untuk fitur spesifik aplikasi
  if (checkWsSocketStatus()) {
    if (data == NULL || len == 0) {
      LOG_WRN("Invalid data or length: data=%p, len=%u", data, len);
      return;
    }
    // kirim bila koneksi aktif
    httpd_ws_frame_t wsPkt;
    memset(&wsPkt, 0, sizeof(httpd_ws_frame_t)); // Inisialisasi semua ruas ke nol
    wsPkt.type = HTTPD_WS_TYPE_BINARY;
    wsPkt.payload = data;
    wsPkt.len = len;
    esp_err_t hasilBalik = httpd_ws_send_frame_async(httpPeladen, fdWs, &wsPkt);
    if (hasilBalik != ESP_OK) LOG_WRN("websocket send failed with %s", esp_err_to_name(hasilBalik));
  } // abaikan lain
}

static esp_err_t wsHandler(httpd_req_t *req) {
  // terima data websocket dan menentukan respon
  // jika sambungan baru diterima, koneksi lama ditutup, tetapi peramban
  // halaman pada koneksi lebih baru mungkin perlu secara manual disegarkan untuk mengambil alih log
  esp_err_t hasilBalik = ESP_OK;
  int sktBaru = httpd_req_to_sockfd(req);
  int sktLama = fdWs.load(std::memory_order_relaxed);
  if (sktLama != sktBaru) {
    if (sktLama == -1) {
      // permintaan koneksi websocket baru dari klien peramban
      if (!checkAuth(req)) return ESP_OK;
    } else {
      // terbaru menang, membunuh koneksi tua
      killSocket(sktLama);
      // koneksi websocket dari peramban ketika koneksi perawak lain aktif
      LOG_VRB("closing connection %u, as newer Websocket on %u", sktLama, sktBaru);
    }
    fdWs.store(sktBaru, std::memory_order_relaxed);
    if (fdWs < 0) {
      LOG_WRN("failed to get socket number");
      hasilBalik = ESP_FAIL;
    } else LOG_VRB("Websocket connection: %d", fdWs.load());
  }
  if (hasilBalik == ESP_OK) {
    // data isi diterima
    httpd_ws_frame_t wsPkt;
    uint8_t wsPesan[MAX_PAYLOAD_LEN];
    memset(&wsPkt, 0, sizeof(httpd_ws_frame_t));
    wsPkt.payload = wsPesan;
    hasilBalik = httpd_ws_recv_frame(req, &wsPkt, MAX_PAYLOAD_LEN); 
    if (hasilBalik == ESP_OK) {
      if (wsPkt.len >= MAX_PAYLOAD_LEN) {
        LOG_ERR("websocket payload too long %d", wsPkt.len);
        hasilBalik = ESP_FAIL;
      }
      if (hasilBalik == ESP_OK) {
        wsPesan[wsPkt.len] = 0; // terminator
        if (wsPkt.type == HTTPD_WS_TYPE_BINARY && wsPkt.len) appSpecificWsBinHandler(wsPesan, wsPkt.len);
        else if (wsPkt.type == HTTPD_WS_TYPE_TEXT) appSpecificWsHandler((const char*)wsPesan);
      }
    } else LOG_ERR("websocket receive failed with %s", esp_err_to_name(hasilBalik));
  }
  return hasilBalik;
}

void killSocket(int skt) {
  if (skt == -99) skt = fdWs.exchange(-1); // diminta pengguna
  if (skt >= 0) httpd_sess_trigger_close(httpPeladen, skt);
}

/*
static void https_server_user_callback(esp_https_server_user_cb_arg_t *user_cb) {
  LOG_DBG("Session created, socket: %d", user_cb->tls->sockfd);
}
*/

static esp_err_t customOrNotFoundHandler(httpd_req_t *req, httpd_err_code_t galat) {
  // baik menangani metode WebDAV atau laporan URI tidak ada
#if INCLUDE_WEBDAV
  if (strncmp(req->uri, WEBDAV, strlen(WEBDAV)) == 0) return handleWebDav(req) ? ESP_OK : ESP_FAIL;
#endif
  if (req->method == HTTP_OPTIONS) sendCrossOriginHeader(req);
  // Untuk URI lain yang mengirim 404 dan soket tutup
  httpd_resp_send_404(req);
  return ESP_FAIL;
}

bool startWebServer() {
  esp_err_t hasilOperasi = ESP_FAIL;
  // Alokasikan penyangga potongan, lebih suka DRAM internal untuk mengurangi latensi selama mengirim Chunks
  if (!chunk) {
    // Periksa DRAM internal (meninggalkan marjin pengaman 4KB untuk alokasi internal lain yang kritis)
    size_t bebasInternalHeap = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    
    if (bebasInternalHeap >= (CHUNKSIZE + 4096)) { // 4KB pemeriksaan margin keamanan untuk alokasi internal lain kritis
      chunk = (byte*)malloc(CHUNKSIZE); // Memori internal pertama, eksternal jatuh kembali.
    } else if (psramFound()) {
      chunk = (byte*)ps_malloc(CHUNKSIZE);
    } else {
      chunk = (byte*)malloc(CHUNKSIZE); // Mundur jika PSRAM tidak tersedia
    }
    
    if (!chunk) {
      LOG_ERR("Failed to allocate chunk buffer (%d bytes)", CHUNKSIZE);
      snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Failed to allocate web server chunk buffer");
      return false;
    }
  }
  if (httpPeladen) {
    httpd_stop(httpPeladen);
    httpPeladen = NULL;
  }
  
#if INCLUDE_CERTS
  if (gunakanHttps) {
    // Server HTTPS
    httpd_ssl_config_t config = HTTPD_SSL_CONFIG_DEFAULT();
#if CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32P4
    config.httpd.stack_size = SERVER_STACK_SIZE;
#endif  
    config.prvtkey_pem = (const uint8_t*)certsPeladen[0];
    config.prvtkey_len = strlen(certsPeladen[0]) + 1;
    config.servercert = (const uint8_t*)certsPeladen[1];
    config.servercert_len = strlen(certsPeladen[1]) + 1;
  
    //config.user_cb = https_server_user_callback;
    config.httpd.server_port = HTTPS_PORT;
    config.httpd.max_resp_headers = 16;		 // jumlah maksimum dari header dalam sebuah respon HTTP
    config.httpd.keep_alive_enable = true;     // Aktifkan koneksi persisten
    config.httpd.keep_alive_idle = 10;         // Detik sebelum mengirim probe Keep-Alive
    config.httpd.keep_alive_interval = 5;      // Detik antara Pengawasan Jaga-Hidup
    config.httpd.lru_purge_enable = true;
    config.httpd.close_fn = onClose;
    config.httpd.max_uri_handlers = MAX_HANDLERS;
    config.httpd.max_open_sockets = 7;
    config.httpd.task_priority = HTTP_PRI;
    //config.httpd.uri_match_fn = httpd_uri_match_wildcard;
    hasilOperasi = httpd_ssl_start(&httpPeladen, &config);
  } else {
#else
  if (true) {
#endif
    // Server HTTP
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
#if CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32P4
    config.stack_size = SERVER_STACK_SIZE;
#endif
    config.server_port = HTTP_PORT;
    config.max_resp_headers = 16;		     // jumlah maksimum dari header dalam sebuah respon HTTP
    config.keep_alive_enable = true;     // Aktifkan koneksi persisten
    config.keep_alive_idle = 10;         // Detik sebelum mengirim probe Keep-Alive
    config.keep_alive_interval = 5;      // Detik antara Pengawasan Jaga-Hidup
    config.lru_purge_enable = true;
    config.close_fn = onClose;
    config.max_uri_handlers = MAX_HANDLERS;
    config.max_open_sockets = 7;
    config.task_priority = HTTP_PRI;
    //config.uri_match_fn = httpd_uri_match_wildcard;
    config.send_wait_timeout = 3;
    config.recv_wait_timeout = 5;
    hasilOperasi = httpd_start(&httpPeladen, &config);
  }
  httpd_uri_t indeksUrutUri = {.uri = "/", .method = HTTP_GET, .handler = indexHandler, .user_ctx = NULL};
  httpd_uri_t webUri = {.uri = "/web", .method = HTTP_GET, .handler = webHandler, .user_ctx = NULL};
  httpd_uri_t kendaliUri = {.uri = "/control", .method = HTTP_GET, .handler = controlHandler, .user_ctx = NULL};
  httpd_uri_t perbaruiUri = {.uri = "/update", .method = HTTP_POST, .handler = updateHandler, .user_ctx = NULL};
  httpd_uri_t statusDataUri = {.uri = "/status", .method = HTTP_GET, .handler = statusHandler, .user_ctx = NULL};
  httpd_uri_t unggahUri = {.uri = "/upload", .method = HTTP_POST, .handler = uploadHandler, .user_ctx = NULL};
  httpd_uri_t wifiUri = {.uri = "/wifi", .method = HTTP_GET, .handler = setupHandler, .user_ctx = NULL};
  httpd_uri_t sseUri = {.uri = "/sse", .method = HTTP_GET, .handler = sseHandler, .user_ctx = NULL};
  httpd_uri_t wsUri = {.uri = "/ws", .method = HTTP_GET, .handler = wsHandler, .user_ctx = NULL, .is_websocket = true};
  httpd_uri_t sustainUri = {.uri = "/sustain", .method = HTTP_GET, .handler = appSpecificSustainHandler, .user_ctx = NULL};
  httpd_uri_t periksaUri = {.uri = "/sustain", .method = HTTP_HEAD, .handler = appSpecificSustainHandler, .user_ctx = NULL};

  if (hasilOperasi == ESP_OK) {
    httpd_register_uri_handler(httpPeladen, &indeksUrutUri);
    httpd_register_uri_handler(httpPeladen, &webUri);
    httpd_register_uri_handler(httpPeladen, &kendaliUri);
    httpd_register_uri_handler(httpPeladen, &perbaruiUri);
    httpd_register_uri_handler(httpPeladen, &statusDataUri);
    httpd_register_uri_handler(httpPeladen, &unggahUri);
    httpd_register_uri_handler(httpPeladen, &sseUri);
    httpd_register_uri_handler(httpPeladen, &wifiUri);
    httpd_register_uri_handler(httpPeladen, &wsUri);
    httpd_register_uri_handler(httpPeladen, &sustainUri);
    httpd_register_uri_handler(httpPeladen, &periksaUri);
    httpd_register_err_handler(httpPeladen, HTTPD_404_NOT_FOUND, customOrNotFoundHandler);

    LOG_INF("Starting web server on port: %u", gunakanHttps ? HTTPS_PORT : HTTP_PORT);
    LOG_INF("Remote server certificates %s checked", gunakanAman ? "are" : "not");
  #if INCLUDE_WEBDAV
    LOG_INF("Webdav server available");
  #endif
    if (DEBUG_MEM) {
      uint32_t bebasTumpukan = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
      LOG_INF("Task httpServer stack space %lu", bebasTumpukan);
    }
  } else snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Failed to start webserver %s", espErrMsg(hasilOperasi));
  if (!DBG_ON) esp_log_level_set("*", ESP_LOG_NONE); // suppress ESP_LOG_ERROR messages
  debugMemory("startWebserver");
  if (hasilOperasi != ESP_OK) {
    LOG_WRN("%s", awalSistemKegagalan);
    return false;
  }
  return true;
}
