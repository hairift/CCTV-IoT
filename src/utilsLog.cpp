/*
Log tersedia di monitor serial dan web. Aktifkan pencatatan ke kartu SD
untuk menyimpan log. Gunakan tab Log sistem untuk membaca atau menghapusnya.

s60sc 2026
*/

#include "appGlobals.h"
#include "esp_memory_utils.h"
#include <freertos/timers.h>

// configuration
#define MAX_OUT_BODY 128
#define MAX_OUT_FULL 192
#define LOG_POOL_SIZE 8  // Batas pesan yang sedang diproses

static logEntry_t s_pool[LOG_POOL_SIZE];       // .bss, bukan stack
static QueueHandle_t s_Bebas_Q = NULL;
static QueueHandle_t s_filled_q = NULL;

#define HWM_MIN 32 // Nilai di bawah ambang ini saat terjadi galat dapat menandakan luapan tumpukan
#define HWM_MAX 128 // Nilai di atas ambang ini saat terjadi galat dapat menandakan kesalahan format printf
#define WRITE_CACHE_CYCLE 5
TaskHandle_t peganganLog = NULL;

bool sdLog = false; // log ke SD
int jenisLog = 0; // isi log mana yang ditampilkan (0: ram, 1: sd)
static FILE* log_JarakJauh_Fp = NULL;
static uint32_t pencacah_Tulis = 0;
bool pemantauTerbuka = true;
bool dbgVerbose = false;
// mengijinkan kegagalan awalan yang akan dilaporkan melalui peramban bagi perangkat remote
char awalSistemKegagalan[SF_LEN] = {0};
static char turunTeganganStatusData;

// Memori RAM berbasis loging di RTC memori lambat (tidak dapat init)
RTC_NOINIT_ATTR char logIsiPesan[RAM_LOG_LEN];
RTC_NOINIT_ATTR uint16_t mlogAkhir;
static RTC_NOINIT_ATTR uint32_t crashLoop;
static RTC_NOINIT_ATTR uint32_t crashJumlahTotal; // perubahan lokal: sepatu bot tidak stabil berturut-turut
bool amanModeMode = false; // perubahan lokal: server web hanya (app tidak dimulai) setelah berulang kali crash
static RTC_NOINIT_ATTR uint32_t backtrace[60]; // array dari alamat backtrace
static RTC_NOINIT_ATTR size_t btLen; // jumlah dari masukan backtrace
static RTC_NOINIT_ATTR char btAlasan[64]; // alasan untuk panik
static RTC_NOINIT_ATTR char btTugas[20]; // nama tugas
static RTC_NOINIT_ATTR int btCore; // cpu core id
static RTC_NOINIT_ATTR uint32_t btHWM; // tanda air tinggi byte kiri
static RTC_NOINIT_ATTR uint32_t punyaTrace; // boolean

// ====================================================================
// Dekorasi per tingkat
// ====================================================================
struct levelStyle_t {
  const char* identifier;
  const char* color;     // ANSI memulai urutan, "" untuk tidak ada
  bool useFunc; // true untuk nama fungsi, false untuk nama berkas:lineno
};

static const levelStyle_t k_style[] = {
              // identifier, warna, fungsi atau berkas:line
  /* RAW     */ { "", "", false},
  /* CMD     */ { "", "", false},
  /* ERROR   */ { "ERROR ", "\033[0;31m", false},   // red
  /* WARN    */ { "WARN ",  "\033[0;33m", true},   // yellow
  /* INFO    */ { "", "", true},   
  /* ALERT   */ { "", "", true},
  /* DEBUG   */ { "### DEBUG ", "\033[0;34m", false},   // blue
  /* VERBOSE */ { "VERBOSE ", "\033[0;36m", true},   // cyan
};
static_assert(sizeof(k_style) / sizeof(k_style[0]) == LOG_LEVEL_VERBOSE + 1, "style table size");


// manajemen log persisten

void resetCrashLoop() {
  crashLoop = 0;
  crashJumlahTotal = 0;
}

static void bootTimerCb(TimerHandle_t t) {
  // Setelah dua menit pengaktifan dianggap stabil. Mode aman mencoba kembali setelah sepuluh menit.
  resetCrashLoop();
  if (amanModeMode) esp_restart(); // tugas timer: tidak ada logging / penundaan disini
  xTimerDelete(t, 0);
}

void logLine() {
  LOG_RAW(" \n");
}

int getLogStartPtr(int mlogAkhir) {
  // lewati saja sampai kosong
  int penunjukAwal = mlogAkhir;
  while (logIsiPesan[penunjukAwal] == 0) {
    penunjukAwal++;
    if (penunjukAwal >= RAM_LOG_LEN) penunjukAwal = 0;
    if (penunjukAwal == mlogAkhir) break;
  }
  return penunjukAwal;
}

void saveRamLog(const char* ramLogNama) {
  // simpan  ramlog ke penyimpanan 
  File ramBerkas = STORAGE.open(ramLogNama, FILE_WRITE);
  int penunjukAwal = getLogStartPtr(mlogAkhir);
  int penunjukAkhir = mlogAkhir;  

  // tulis log dalam potongan
  do {
    int potonganMaksimum = penunjukAwal < penunjukAkhir ? penunjukAkhir - penunjukAwal : RAM_LOG_LEN - penunjukAwal;
    size_t potonganUkuranData = std::min(CHUNKSIZE, potonganMaksimum);    
    if (potonganUkuranData > 0) ramBerkas.write((uint8_t*)logIsiPesan + penunjukAwal, potonganUkuranData);
    penunjukAwal += potonganUkuranData;
    if (penunjukAwal >= RAM_LOG_LEN) penunjukAwal = 0;
    delay(1);
  } while (penunjukAwal != penunjukAkhir);
  ramBerkas.close();
}

static void ramLogClear() {
  mlogAkhir = 0;
  memset(logIsiPesan, 0, RAM_LOG_LEN);
}
  
static void ramLogStore(const char* keluarWadah, size_t pesanPanjang) {
  // simpan log masukan dalam buffer ram
  if (mlogAkhir + pesanPanjang >= RAM_LOG_LEN) {
    // log perlu menggulung buffer siklik
    uint16_t bagianPertama = RAM_LOG_LEN - mlogAkhir;
    memcpy(logIsiPesan + mlogAkhir, keluarWadah, bagianPertama);
    pesanPanjang -= bagianPertama;
    memcpy(logIsiPesan, keluarWadah + bagianPertama, pesanPanjang);
    mlogAkhir = 0;
  } else memcpy(logIsiPesan + mlogAkhir, keluarWadah, pesanPanjang);
  mlogAkhir += pesanPanjang;
}

void flush_log(bool andTutup) {
  if (log_JarakJauh_Fp != NULL) {
    fsync(fileno(log_JarakJauh_Fp));  
    fflush(log_JarakJauh_Fp);
    if (andTutup) {
      LOG_INF("Closed SD file for logging");
      fclose(log_JarakJauh_Fp);
      log_JarakJauh_Fp = NULL;
    } else delay(1000);
  }  
}

static void remote_log_init_SD() {
#if (!CONFIG_IDF_TARGET_ESP32C3 && !CONFIG_IDF_TARGET_ESP32S2)
  STORAGE.mkdir(DATA_DIR);
  // Buka berkas jauh
  log_JarakJauh_Fp = NULL;
  log_JarakJauh_Fp = fopen("/sdcard" LOG_FILE_PATH, "a");
  if (log_JarakJauh_Fp == NULL) {LOG_WRN("Failed to open SD log file %s", LOG_FILE_PATH);}
  else {
    logLine();
    LOG_INF("Opened SD file for logging");
  }
#endif
}

void reset_log() {
  if (jenisLog == 0) ramLogClear();
  if (jenisLog == 1) {
    if (log_JarakJauh_Fp != NULL) flush_log(true); // Tutup berkas log
    STORAGE.remove(LOG_FILE_PATH);
    remote_log_init_SD();
  }
  LOG_INF("Cleared %s log file", jenisLog == 0 ? "RAM" : "SD"); 
}

void remote_log_init() {
  // setup mode log yang diperlukan
  if (sdLog) {
    flush_log(false);
    remote_log_init_SD(); // simpan log pada kartu sd
  } else flush_log(true);
}

// helpers

void formatHex(const char* masukData, size_t masukPanjang) {
  // format data sebagai hex bytes untuk keluaran
  char formatted[(masukPanjang * 3) + 1];
  for (int i=0; i<masukPanjang; i++) sprintf(formatted + (i*3), "%02x ", masukData[i]);
  formatted[(masukPanjang * 3)] = 0; // terminator
  LOG_INF("Hex: %s", formatted);
}

const char* espErrMsg(esp_err_t galatKode) {
  // ubah esp kode kesalahan ke teks
  // https://github.com/espressif/esp-idf/blob/master/components/esp_common/include/esp_err.h
  static char galatTeksTampilan[100];
  esp_err_to_name_r(galatKode, galatTeksTampilan, 100);
  return galatTeksTampilan;
}

static void appPanicHandler(arduino_panic_info_t *info, void *argumen) {
  // penyimpanan crash backtrace dan menunda reboot untuk menghindari thrashing
  // https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/esp32-hal-misc.c
  TaskHandle_t task =  xTaskGetCurrentTaskHandleForCore(info->core);
  btHWM = uxTaskGetStackHighWaterMark(task);
  const char* namaTugas = task ? pcTaskGetName(task) : "idle";
  strncpy(btTugas, namaTugas, sizeof(btTugas) - 1);
  strncpy(btAlasan, info->reason, sizeof(btAlasan) - 1);
  btCore = info->core;
  btLen = info->backtrace_len;
  int start = (btLen > 60) ? btLen - 60 : 0; // masukan kemudian lebih penting
  for (int i = start; i < info->backtrace_len; i++) backtrace[i - start] = info->backtrace[i];
  punyaTrace = MAGIC_NUM; // tanda yang kembali tersedia
  esp_rom_delay_us(PANIC_DELAY * 1000 * 1000);
}

static void expandReason() {
  if (!btAlasan[0]) strcpy(btAlasan, "unknown");
#if CONFIG_IDF_TARGET_ARCH_RISCV
  // riscV
  else if (strstr(btAlasan, "Breakpoint") != NULL) sprintf(btAlasan, "probably printf format"); // Biasanya karena posisi atau format vsnprintf() keliru
  else if (strstr(btAlasan, "Stack protection fault") != NULL) sprintf(btAlasan, "stack overflow after HWM: %lu bytes", btHWM);  
  else if (!strcmp(btAlasan, "LoadAccessFault") || !strcmp(btAlasan, "StoreAccessFault") || !strcmp(btAlasan, "InstructionAccessFault")) strcat(btAlasan, " (pointer issue)");
#else
  // Xtensa
  else if (strstr(btAlasan, "Unhandled debug exception") != NULL) {
    if (btHWM < HWM_MIN) sprintf(btAlasan, "probably stack overflow @ HWM: %lu bytes", btHWM);
    else if (btHWM > HWM_MAX) sprintf(btAlasan, "probably printf format"); // Biasanya karena posisi atau format vsnprintf() keliru
    else sprintf(btAlasan, "stack overflow / printf format. HWM: %lu bytes", btHWM); 
  }
  else if (!strcmp(btAlasan, "LoadProhibited") || !strcmp(btAlasan, "StoreProhibited") || !strcmp(btAlasan, "InstructionFetchError")) strcat(btAlasan, " (pointer issue)");
#endif
}

static void showBacktrace() {
  // tampilkan alasan dan backtrace setelah memulai kembali setelah panik
  if (punyaTrace == MAGIC_NUM) {
    punyaTrace = 0;
    expandReason();
    LOG_WRN("Core %d task: %s - %s", btCore, btTugas, btAlasan); 
    char bt[(11 * btLen) + 1]; // 11 adalah ukuran dari setiap hex jejak
    bt[0] = 0;
    int ofset = 0;
    for (int i = 0; i < btLen; i++) {
      int tersisa = sizeof(bt) - ofset;
      if (tersisa < 12) break; // Perlu ruang untuk 11 karakter + null terminator
      int written = snprintf(bt + ofset, tersisa, "0x%08x ", (unsigned int)backtrace[i]);
      if (written > 0 && written < tersisa) ofset += written;
      else  break;
    }
    LOG_WRN("Paste backtrace below into Arduino Exception Decoder:\n");
    LOG_RAW("Backtrace: %s\n\n", bt);
  }
}

bool printWakeupReason() {
  uint32_t penyebab = 0;
  bool ioBangun = false;
#if ESP_ARDUINO_VERSION < ESP_ARDUINO_VERSION_VAL(4, 0, 0)
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  if (cause != ESP_SLEEP_WAKEUP_UNDEFINED) penyebab = (1UL << cause);
#else
  penyebab = esp_sleep_get_wakeup_causes();
#endif
  if (penyebab == 0) LOG_INF("Wakeup by reset");
  if (penyebab & (1UL << ESP_SLEEP_WAKEUP_EXT0))     { LOG_INF("Wakeup by external signal using RTC_IO"); ioBangun = true; }
  if (penyebab & (1UL << ESP_SLEEP_WAKEUP_EXT1))     LOG_INF("Wakeup by external signal using RTC_CNTL");
  if (penyebab & (1UL << ESP_SLEEP_WAKEUP_TIMER))    LOG_INF("Wakeup by internal timer");
  if (penyebab & (1UL << ESP_SLEEP_WAKEUP_TOUCHPAD)) LOG_INF("Wakeup by touchpad");
  if (penyebab & (1UL << ESP_SLEEP_WAKEUP_ULP))      LOG_INF("Wakeup by ULP program");
  if (penyebab & (1UL << ESP_SLEEP_WAKEUP_GPIO))     LOG_INF("Wakeup by GPIO");
  if (penyebab & (1UL << ESP_SLEEP_WAKEUP_UART))     LOG_INF("Wakeup by UART");
  return ioBangun;
}

static esp_reset_reason_t printResetReason() {
  esp_reset_reason_t bootAlasan = esp_reset_reason();
  switch (bootAlasan) {
    case ESP_RST_UNKNOWN: LOG_INF("Reset for unknown reason"); break;
    case ESP_RST_POWERON: {
      LOG_INF("Power on reset");
      turunTeganganStatusData = 0;
      logIsiPesan[0] = 0; 
      break;
    }
    case ESP_RST_EXT: LOG_INF("Reset from external pin"); break;
    case ESP_RST_SW: LOG_INF("Software reset via esp_restart"); break;
    case ESP_RST_PANIC: LOG_INF("Software reset due to exception/panic"); break;
    case ESP_RST_INT_WDT: LOG_INF("Reset due to interrupt watchdog"); break;
    case ESP_RST_TASK_WDT: LOG_INF("Reset due to task watchdog"); break;
    case ESP_RST_WDT: LOG_INF("Reset due to other watchdogs"); break;
    case ESP_RST_DEEPSLEEP: LOG_INF("Reset after exiting deep sleep mode"); break;
    case ESP_RST_BROWNOUT: LOG_INF("Software reset due to brownout"); break;
    case ESP_RST_SDIO: LOG_INF("Reset over SDIO"); break;
    case ESP_RST_USB: LOG_INF("Reset by USB peripheral"); break;
    case ESP_RST_JTAG: LOG_INF("Reset by JTAG"); break;
    default: LOG_WRN("Unhandled reset reason"); break;
  }
  showBacktrace();
  return bootAlasan;
}

static void wakeupResetReason() {
  printResetReason();
  printWakeupReason();
}

static void boardInfo() {
  LOG_INF("Chip %s, %u cores @ %luMhz, rev %u", ESP.getChipModel(), ESP.getChipCores(), ESP.getCpuFreqMHz(), ESP.getChipRevision() / 100);
  FlashMode_t ideMode = ESP.getFlashChipMode();
  LOG_INF("Flash %s, mode %s @ %luMhz", fmtSize(ESP.getFlashChipSize()), (ideMode == FM_QIO ? "QIO" : ideMode == FM_QOUT ? "QOUT" : ideMode == FM_DIO ? "DIO" : ideMode == FM_DOUT ? "DOUT" : "UNKNOWN"), ESP.getFlashChipSpeed() / OneMHz);

#if defined(CONFIG_SPIRAM_MODE_OCT)
  const char* psramMode = "OPI";
#elif defined(CONFIG_SPIRAM_MODE_HEX)
  const char* psramMode = "HEX";
#else 
  const char* psramMode = "QSPI";
#endif
  char memInfo[100] = "none";
#if !CONFIG_IDF_TARGET_ESP32C3
  if (psramFound()) sprintf(memInfo, "%s, mode %s @ %dMhz", fmtSize(ESP.getPsramSize()), psramMode, CONFIG_SPIRAM_SPEED);
#endif
  LOG_INF("PSRAM %s", memInfo);
}

// Meng-Logging API

logEntry_t* logAcquire(logLevel_t level, const char* timestamp, const char* file, int line, const char* func, const char* fmt);
void logPost(logEntry_t* e);

void logCopyStr(logEntry_t* e, logArg_t &a, const char* s) {
  if (!s) s = "(null)";
  uint16_t off = e->str_used;
  size_t room = (size_t)LOG_STR_AREA - off;       // bytes left incl. NUL
  if (room == 0) {               // area penuh: titik di pengakhir
    a.v.str_off = LOG_STR_AREA;
    return;
  }
  size_t n = 0;
  while (s[n] && n < room - 1) { e->strs[off + n] = s[n]; n++; }
  e->strs[off + n] = '\0';
  a.v.str_off = off;
  e->str_used = (uint16_t)(off + n + 1);
}

// ====================================================================
// Argumen paksaan: spesifikasi format menentukan bagaimana arg disimpan dicetak,
// sehingga tipe yang tidak cocok degrades anggun bukan merusak stack
// Seperti printf nyata akan.
// ====================================================================
static int64_t asInt(const logArg_t *a) {
  switch (a->type) {
    case LOG_ARG_INT:    return a->v.i;
    case LOG_ARG_UINT:   return (int64_t)a->v.u;
    case LOG_ARG_DOUBLE: return (int64_t)a->v.d;
    case LOG_ARG_PTR:    return (int64_t)a->v.p;
    default:               return 0;
  }
}

static uint64_t asUInt(const logArg_t *a) {
  uint64_t u;
  switch (a->type) {
    case LOG_ARG_INT:    u = (uint64_t)a->v.i; break;
    case LOG_ARG_UINT:   u = a->v.u; break;
    case LOG_ARG_DOUBLE: u = (uint64_t)(int64_t)a->v.d; break;
    case LOG_ARG_PTR:    u = (uint64_t)a->v.p; break;
    default:               u = 0; break;
  }
  // %x/%u/%o dari sebuah negatif 32-bit int harus mencetak 32 bits, sebagai printf nyata tidak
  if (a->type == LOG_ARG_INT && a->size < 8) u &= ((1ULL << (a->size * 8)) - 1ULL);
  return u;
}

static double asDouble(const logArg_t *a) {
  switch (a->type) {
    case LOG_ARG_INT:    return (double)a->v.i;
    case LOG_ARG_UINT:   return (double)a->v.u;
    case LOG_ARG_DOUBLE: return a->v.d;
    default:               return 0.0;
  }
}

static const char *asStr(const logEntry_t *e, const logArg_t *a) {
  return (a->type == LOG_ARG_STR) ? &e->strs[a->v.str_off] : "<?>";
}

static const logArg_t *nextArg(const logEntry_t *e, uint8_t *indeks) {
  return (*indeks < e->nargs) ? &e->args[(*indeks)++] : NULL;
}

// ====================================================================
// Tubuh pesan: berjalanlah format string, format setiap konversinya sendiri
// ====================================================================
#define EMIT(...)                                                              \
  do {                                                                         \
    size_t room_ = cap - pos;                                                  \
    int r_ = snprintf(keluar + pos, room_, __VA_ARGS__);                          \
    if (r_ < 0) r_ = 0;                                                        \
    if ((size_t)r_ >= room_) { pos = cap - 1; trunc = true; }                  \
    else pos += (size_t)r_;                                                    \
  } while (0)

// render Body membangun setiap spesifikasi konversi pada waktu berjalan, sehingga snprintf secara sah mendapat
// format bukan literal di sini, jadi peringatan dikecualikan
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
static size_t renderBody(const logEntry_t *e, char *keluar, size_t cap) {
  size_t pos = 0;
  bool trunc = false;
  uint8_t ai = 0;
  const char *p = e->fmt ? e->fmt : "";
  keluar[0] = '\0';

  while (*p && !trunc) {
    // ---- teks literal sampai ke '%' berikutnya
    if (*p != '%') {
      size_t jalan = strcspn(p, "%");
      size_t room = cap - 1 - pos;
      size_t c = jalan < room ? jalan : room;
      memcpy(keluar + pos, p, c);
      pos += c;
      keluar[pos] = '\0';
      if (c < jalan) trunc = true;
      p += jalan;
      continue;
    }

    p++; // lewati '%'
    if (*p == '%') { EMIT("%%"); p++; continue; }

    // ---- membangun kembali spesifikasi konversi (flag, lebar, presisi) dalam åspecé
    char spec[24];
    size_t sl = 0;
    auto put = [&](char c) { if (sl < sizeof(spec) - 5) spec[sl++] = c; };  // per ruang untuk "ll"+conv+NUL
    auto putInt = [&](int v) { char t[12]; snprintf(t, sizeof t, "%d", v); for (char *q = t; *q; q++) put(*q); };

    put('%');
    while (*p && strchr("-+ #0", *p)) put(*p++);

    if (*p == '*') {  // lebar dari argumen
      const logArg_t *w = nextArg(e, &ai);
      putInt(w ? (int)asInt(w) : 0);
      p++;
    } else {
      while (isdigit((unsigned char)*p)) put(*p++);
    }

    if (*p == '.') {
      p++;
      if (*p == '*') {  // presisi dari argumen (negatif = tidak ada)
        const logArg_t *pr = nextArg(e, &ai);
        int v = pr ? (int)asInt(pr) : -1;
        if (v >= 0) { put('.'); putInt(v); }
        p++;
      } else {
        put('.');
        while (isdigit((unsigned char)*p)) put(*p++);
      }
    }

    // pemodifikasi panjang dijatuhkan: lebar ditentukan oleh tipe argumen tersimpan
    while (*p && strchr("hljztLq", *p)) p++;

    char konversi = *p;
    if (!konversi) break;
    p++;

    auto finish = [&](const char *lenmod, char c) {
      for (const char *m = lenmod; *m; m++) spec[sl++] = *m;
      spec[sl++] = c;
      spec[sl] = '\0';
    };

    const logArg_t *a = nextArg(e, &ai);
    if (!a) { EMIT("<?>"); continue; }     // konversi lebih dari argumen

    switch (konversi) {
      case 'd': case 'i':
        finish("ll", 'd');
        EMIT(spec, (long long)asInt(a));
      break;
      case 'u': case 'x': case 'X': case 'o':
        finish("ll", konversi);
        EMIT(spec, (unsigned long long)asUInt(a));
      break;
      case 'c':
        finish("", 'c');
        EMIT(spec, (int)asInt(a));
      break;
      case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
        finish("", konversi);
        EMIT(spec, asDouble(a));
      break;
      case 's':
        finish("", 's');
        EMIT(spec, asStr(e, a));
      break;
      case 'p':
        finish("", 'p');
        EMIT(spec, (void *)(uintptr_t)asUInt(a));
      break;
      default:  // %n dan apapun yang tidak dikenal tidak didukung
        EMIT("<%%%c?>", konversi);
      break;
    }
  }

  if (trunc && pos >= 3) { keluar[pos - 3] = '.'; keluar[pos - 2] = '.'; keluar[pos - 1] = '.'; }
  return pos;
}
#pragma GCC diagnostic pop

// ====================================================================
// Baris keluaran penuh
// ====================================================================
static size_t renderLine(char* keluar, size_t cap, uint8_t level, const char* timestamp, const char* file, int line, const char* func, const char* body) {
  const levelStyle_t &st = k_style[level];
//#define LOG_USE_COLOR // uncomment if serial monitor supports colors - eg platformio, but not arduino
#ifdef LOG_USE_COLOR
  const char* color = st.color;
  const char* reset = st.color[0] ? "\033[0m" : "";
#else
  const char* color = "";
  const char* reset = "";
#endif
  int n = 0;
  if (st.useFunc) n = snprintf(keluar, cap, "%s[%s %s%s] %s%s", color, timestamp, st.identifier, func, body, reset);
  else n = snprintf(keluar, cap, "%s[%s %s@ %s:%u] %s%s", color, timestamp, st.identifier, pathToFileName(file), line, body, reset);
  // Batasi panjang sebelum menambahkan teks karena snprintf mengembalikan panjang sebelum pemotongan. Pertahankan NUL.
  if (n < 0) n = 0;
  if ((size_t)n > cap - 3) n = (int)cap - 3;
  if (level < LOG_LEVEL_INFO) keluar[n++] = '~';
  keluar[n++] = '\n';
  keluar[n] = 0;
  return (size_t)n;
}

// ====================================================================
//
//  Log keluaran Misssage formatting. 
//
// Caller -> logAcquire() -> fill entry -> logPost() -> [s_filled_q]
// logTask menerima entri, memanggil renderBody() dan renderLine(), menulis hasil lalu mengembalikan entri
//
// Kedua antrian membawa penunjuk masukan ke s_pool, sehingga tidak ada yang disalin dan entri
// dimiliki oleh tepat satu partai pada suatu waktu ( antrian bebas, penelepon, antrian penuh, atau tugas log).

// Tugas Memanggil hampir tidak bekerja dan menggunakan hampir tidak ada stack:
//   1. meraih entri yang telah dialokasikan dari sebuah kolam renang tetap (bukan-blok)
//   2. simpan tag/fmt penunjuk, timestamp, nama tugas, core, dan mentah, diketik
//      nilai argumen (string disalin)
//   3. posting penunjuk masukan ke tugas log (bukan blok)
// Tidak ada vsnprintf, tidak ada formatting float dan tidak ada penyangga besar yang pernah berjalan di stack pemanggil.
//
// Tugas LOG (bahkan, stack lebih besar) berjalan pada string format, format masing-masing
// argumen dan cetakan baris dengan dekorasi per tingkat 
//
// Aturan:
//  - fmtå harus memiliki statik lifetime (string literal): hanya penunjuk
//    disimpan. %s ARGUMENS disalin, sehingga mereka mungkin penyangga sementara.
//  Batas LOG_MAX_ARGS diperiksa saat kompilasi
//  - TIDAK TERSEBUT DARI ISR.
//  - Format string dicentang oleh kompiler (-Wformat) persis seperti printf.
// ====================================================================

static void logTask(void *pvParameters) {
  // statis: ini (dan internal printf) adalah mengapa tugas ini memiliki stack besar
  static char pesanBody[MAX_OUT_BODY];
  static char pesanFull[MAX_OUT_FULL];
  size_t pesanPanjang = 0;

  while (1) {
    logEntry_t *e = NULL;
    if (xQueueReceive(s_filled_q, &e, portMAX_DELAY) != pdTRUE || e == NULL) continue;
    pesanPanjang = renderBody(e, pesanBody, sizeof pesanBody);
    if (e->raw) {   
      // tidak ada dekorasi tambahan yang diperlukan
      if (pesanPanjang >= sizeof pesanBody) pesanPanjang = sizeof pesanBody - 1;
      memcpy(pesanFull, pesanBody, pesanPanjang);
      pesanFull[pesanPanjang] = 0; // sendSSE() uses strlen
    } else {
      // terapkan dekorasi yang diperlukan
      pesanPanjang = renderLine(pesanFull, sizeof pesanFull, e->level, e->timestamp, e->file, e->line, e->func, pesanBody);
    }
    if (e->level == LOG_LEVEL_COMMAND) {
      pesanFull[pesanPanjang] = 0;
      sendSSE("cmd", pesanFull); // kirim perintah ke peramban
    } else {
      // Pastikan memiliki baris baru dan terminator untuk msg overlong
      pesanFull[MAX_OUT_FULL - 2] = '\n'; 
      pesanFull[MAX_OUT_FULL - 1] = 0; 
      // pesan keluaran ke berbagai penerima
      if (pesanPanjang > 1) { // melewati penanda kemajuan
        sendSSE("log", pesanFull); // keluaran pesan log ke peramban 
        if (pesanFull[pesanPanjang - 2] == '~') pesanFull[pesanPanjang - 2] = ' '; // hapus '~' jika ada
      }
      if (pemantauTerbuka && pesanPanjang) {
        // keluaran untuk memantau konsol jika dicantolkan
        fwrite(pesanFull, 1, pesanPanjang, stdout); 
        fflush(stdout);
      } else delay(10); // perbanyak waktu untuk tugas lain
      if (pesanPanjang > 1) {
        ramLogStore(pesanFull, pesanPanjang); // simpan dalam rtc ram 
        if (sdLog) {
          if (log_JarakJauh_Fp != NULL) {
            // keluaran ke SD jika berkas dibuka
            fwrite(pesanFull, sizeof(char), pesanPanjang, log_JarakJauh_Fp); // log.txt
            // periodik sinkronisasi ke SD
            if (pencacah_Tulis++ % WRITE_CACHE_CYCLE == 0) fsync(fileno(log_JarakJauh_Fp));
          } 
        }
      }
    }
    if (e->level == LOG_LEVEL_DEBUG) delay(FLUSH_DELAY);
    xQueueSend(s_Bebas_Q, &e, 0);  // Kembalikan entri. Kapasitas antrean sama dengan jumlah entri yang disediakan.
  }
}

// ====================================================================
// Produser (jalankan tugas penelepon, tetap kecil dan tidak menghalangi)
// ====================================================================
logEntry_t* logAcquire(logLevel_t level, const char* timestamp, const char* file, int line, const char* func, const char* fmt) {
  if (s_Bebas_Q == NULL) return NULL;       // tidak terinisialisasi

  logEntry_t* e = NULL;
  if (xQueueReceive(s_Bebas_Q, &e, 0) != pdTRUE) return NULL;

  e->fmt = fmt;
  e->file = file;
  e->line = (uint16_t)line;
  e->func = func;
  e->level = (uint8_t)level;
  e->timestamp = timestamp;
  e->nargs = 0;
  e->raw = 0;
  e->str_used = 0;
  e->strs[LOG_STR_AREA] = '\0';
  return e;
}

void logPost(logEntry_t* e) {
  xQueueSend(s_filled_q, &e, 0);  // capacity == pool size, so this never fails
}

// ====================================================================
// Tangkap log ESP melalui esp_log_set_vprintf(vprintfRedirect).
// Kait tidak dapat menyerahkan daftar va_nya ke tugas lain (titiknya ke dalam pemanggil
// stack), sehingga berjalan pada string format dan menyimpan nilai yang diketik sebagai gantinya.
// Pemformatan masih terjadi dalam tugas log.
// ====================================================================
static vprintf_like_t s_Sebelumnya_Vprintf = NULL;

static void releaseEntry(logEntry_t* e) { xQueueSend(s_Bebas_Q, &e, 0); }

static bool captureStar(logEntry_t* e, va_list &ap) {
  if (e->nargs >= LOG_MAX_ARGS) return false;
  logPush(e, va_arg(ap, int));
  return true;
}

// Baca åapé sebagaimana didikte oleh æfmté. Mengembalikan salah jika tidak dapat (terlalu banyak args, %n, konversi yang tidak diketahui).
static bool captureVaList(logEntry_t* e, const char* fmt, va_list &ap) {
  const char* p = fmt;
  while (*p) {
    if (*p++ != '%') continue;
    if (*p == '%') { p++; continue; }

    while (*p && strchr("-+ #0", *p)) p++;
    if (*p == '*') { if (!captureStar(e, ap)) return false; p++; }
    else while (isdigit((unsigned char)*p)) p++;
    if (*p == '.') {
      p++;
      if (*p == '*') { if (!captureStar(e, ap)) return false; p++; }
      else while (isdigit((unsigned char)*p)) p++;
    }

    int lm = 0;  // 0 tidak ada/h/hh, 2 l, 3 II, 4 j, 5 z, 6 t, 7 L
    for (;; p++) {
      if (*p == 'h') { /* dipromosikan ke int */ }
      else if (*p == 'l') lm = (lm == 2) ? 3 : 2;
      else if (*p == 'j') lm = 4;
      else if (*p == 'z') lm = 5;
      else if (*p == 't') lm = 6;
      else if (*p == 'L') lm = 7;
      else break;
    }

    char konversi = *p;
    if (!konversi) return false;
    p++;
    if (e->nargs >= LOG_MAX_ARGS) return false;

    switch (konversi) {
      case 'd': case 'i':
        if (lm == 3)                logPush(e, va_arg(ap, long long));
        else if (lm == 2)           logPush(e, va_arg(ap, long));
        else if (lm == 4)           logPush(e, va_arg(ap, intmax_t));
        else if (lm == 5 || lm == 6) logPush(e, va_arg(ap, ptrdiff_t));
        else                        logPush(e, va_arg(ap, int));
      break;
      case 'u': case 'x': case 'X': case 'o':
        if (lm == 3)                logPush(e, va_arg(ap, unsigned long long));
        else if (lm == 2)           logPush(e, va_arg(ap, unsigned long));
        else if (lm == 4)           logPush(e, va_arg(ap, uintmax_t));
        else if (lm == 5 || lm == 6) logPush(e, va_arg(ap, size_t));
        else                        logPush(e, va_arg(ap, unsigned int));
      break;
      case 'c':
        logPush(e, va_arg(ap, int));
      break;
      case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': case 'a': case 'A':
        if (lm == 7) logPush(e, (double)va_arg(ap, long double));
        else         logPush(e, va_arg(ap, double));
      break;
      case 's':
        logPush(e, va_arg(ap, const char *));   // disalin ke dalam entri
      break;
      case 'p':
        logPush(e, va_arg(ap, void *));
      break;
      default:
        return false;  // %n atau tidak dikenal
    }
  }
  return true;
}

static int logVprintfHook(const char* fmt, va_list ap) {
  vprintf_like_t prev = s_Sebelumnya_Vprintf ? s_Sebelumnya_Vprintf : vprintf;

  // Tidak diinisialisasi, atau konteks ISR (panggilan antrian log hanya: berperilaku seperti sebelumnya
  if (s_Bebas_Q == NULL || xPortInIsrContext()) return prev(fmt, ap);

  logEntry_t* e = logAcquire(LOG_LEVEL_INFO, NULL, NULL, 0, NULL, fmt);
  if (!e) return 0;  // kehabisan kolam renang: tidak pernah blok
  e->raw = 1;

  // Biasanya fmt adalah literal dalam flash/rodata dan hanya penunjuk disimpan. Jika hidup di
  // DRAM (stack/heap/.data) mungkin tidak hidup lebih lama dari panggilan ini, jadi salin ke entri.
  if (esp_ptr_in_dram(fmt)) {
    logArg_t tmp;
    logCopyStr(e, tmp, fmt);
    e->fmt = &e->strs[tmp.v.str_off];
  }

  va_list copy;
  va_copy(copy, ap);
  bool ok = captureVaList(e, fmt, copy);
  va_end(copy);

  if (!ok) {  // langka: kembali ke penanganan lama (gunakan pemanggil stack)
    releaseEntry(e);
    return prev(fmt, ap);
  }
  logPost(e);
  return 0;
}

static void logCaptureEspLog() {
  if (s_Sebelumnya_Vprintf != NULL) return;  // telah dipasang
  s_Sebelumnya_Vprintf = esp_log_set_vprintf(logVprintfHook);
}

void logReleaseEspLog() {
  if (s_Sebelumnya_Vprintf == NULL) return;
  esp_log_set_vprintf(s_Sebelumnya_Vprintf);
  s_Sebelumnya_Vprintf = NULL;
}

bool logSetup() {
  // prep lingkungan penebangan
  // USB/JTAG, reset-pin atau reset tenaga bukan sebuah crash, bahkan dalam jeda ping pertama
  esp_reset_reason_t rr = esp_reset_reason();
  if (rr == ESP_RST_POWERON || rr == ESP_RST_EXT || rr == ESP_RST_USB || rr == ESP_RST_JTAG) crashLoop = 0;
  // satu tabrakan sebelum boot menjadi stabil secara normal di-retried (aplikasi terus
  // berjalan). Tiga kegagalan beruntun memicu mode aman yang hanya menjalankan server web.
  // yang retries awal normal setelah 10 menit
  crashJumlahTotal = (crashLoop == MAGIC_NUM) ? (crashJumlahTotal < 100 ? crashJumlahTotal + 1 : crashJumlahTotal) : 0;
  if (crashJumlahTotal >= 3) {
    amanModeMode = true;
    snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Crash loop detected, check log %s", (turunTeganganStatusData == 'B' || turunTeganganStatusData == 'R') ? "(brownout)" : " ");
  }
  crashLoop = MAGIC_NUM;
  TimerHandle_t bootPewaktu = xTimerCreate("bootTimer", pdMS_TO_TICKS(amanModeMode ? 10 * 60 * 1000 + 1000 : 2 * 60 * 1000), pdFALSE, NULL, bootTimerCb);
  if (bootPewaktu) xTimerStart(bootPewaktu, 0);
  if (peganganLog == NULL) {
    set_arduino_panic_handler(appPanicHandler, NULL);
    Serial.begin(115200);
    Serial.setDebugOutput(DBG_ON);
    esp_rom_printf("\n\n");
    if (DEBUG_MEM) esp_rom_printf("init > Free: heap %lu\n", ESP.getFreeHeap()); 
    (DBG_ON) ? esp_log_level_set("*", DBG_LVL) : esp_log_level_set("*", ESP_LOG_ERROR); // show ESP_LOG_ERROR messages during init
    logCaptureEspLog(); // redirect keluaran esp_log ke log aplikasi

    QueueHandle_t fq = xQueueCreate(LOG_POOL_SIZE, sizeof(logEntry_t *));
    QueueHandle_t lq = xQueueCreate(LOG_POOL_SIZE, sizeof(logEntry_t *));
    if (!fq || !lq) {
      if (fq) vQueueDelete(fq);
      if (lq) vQueueDelete(lq);
      return false;
    }

    for (int i = 0; i < LOG_POOL_SIZE; i++) {
      logEntry_t *p = &s_pool[i];
      xQueueSend(fq, &p, 0);
    }

    s_filled_q = lq;  // Atur sebelum tugas dapat berjalan
    if (xTaskCreateWithCaps(logTask, "logTask", LOG_STACK_SIZE, NULL, LOG_PRI, &peganganLog, STACK_MEM) != pdPASS) {
      s_filled_q = NULL;
      vQueueDelete(fq);
      vQueueDelete(lq);
      return false;
    }
    if (esp_reset_reason() == ESP_RST_POWERON || mlogAkhir >= RAM_LOG_LEN) ramLogClear(); // init

    s_Bebas_Q = fq;  // memfungsikan produser

    LOG_RAW("\n\n=============== %s %s ===============\n", APP_NAME, APP_VER);
    LOG_INF("Setup RAM based log, size %u, starting from %u", RAM_LOG_LEN, mlogAkhir);
    wakeupResetReason();
    boardInfo();
    debugMemory("logSetup");
  }
  return true;
}

// Kembali ke true sekali setiap entri kembali ke dalam kolam renang bebas (misalnya semua antrian telah dicetak).
bool logFlush(uint32_t timeout_ms) {
  if (s_Bebas_Q == NULL) return true;
  TickType_t start = xTaskGetTickCount();
  TickType_t limit = pdMS_TO_TICKS(timeout_ms);
  while (uxQueueMessagesWaiting(s_Bebas_Q) < LOG_POOL_SIZE) {
    if ((TickType_t)(xTaskGetTickCount() - start) >= limit) return false;
    vTaskDelay(1);
  }
  return true;
}

void debugMemory(const char* pemanggil) {
  if (DEBUG_MEM) {
    LOG_RAW("%s > Free: heap %lu, block: %lu, min: %lu, pSRAM %lu\n", pemanggil, ESP.getFreeHeap(), ESP.getMaxAllocHeap(), ESP.getMinFreeHeap(), ESP.getFreePsram());
    delay(FLUSH_DELAY);
  }
}

void showProgress(const char* marker) {
  // tampilkan proges sebagai titik atau diberikan penanda karakter tunggal
  static uint8_t titikHitung = 0;
  uart_write_bytes(UART_NUM_0, marker, 1); // penanda kemajuan
  if (++titikHitung >= DOT_MAX) {
    titikHitung = 0;
    uart_write_bytes(UART_NUM_0, "\n", 1);
  }
}


/************** pemantauan tugas ***************/

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 1, 0)

static const char* getTaskStateString(eTaskState state) {
  // 
  switch (state) { 
    case eRunning: return "Running"; 
    case eReady: return "Ready"; 
    case eBlocked: return "Blocked"; 
    case eSuspended: return "Suspended"; 
    case eDeleted: return "Deleted"; 
    case eInvalid: return "Invalid"; 
    default: return "Unknown";
  }
}

static void statsTask(void *argumen) { 
  // Keluarkan statistik tugas real time secara berkala
  #define STATS_TASK_PRIO     10
  #define STATS_INTERVAL      30000 // Milidetik
  #define ARRAY_SIZE_OFFSET   40   // Naikkan bila terjadi ESP_ERR_INVALID_SIZE

  bool sekaliKhusus = *(bool*)argumen; 
  esp_err_t hasilBalik = ESP_OK;  
  TaskStatus_t *statistikLarik = NULL;
  UBaseType_t statistikLarikUkuranData;
  static configRUN_TIME_COUNTER_TYPE sebelumnyaJalanPencacah = 0;
  configRUN_TIME_COUNTER_TYPE jalanPencacah;
  
  do {
    delay(STATS_INTERVAL);

    do { // loop palsu untuk istirahat
      // Alokasi array untuk menyimpan keadaan tugas kini
      statistikLarikUkuranData = uxTaskGetNumberOfTasks() + ARRAY_SIZE_OFFSET;
      statistikLarik = (TaskStatus_t *)malloc(sizeof(TaskStatus_t) * statistikLarikUkuranData);
      if (statistikLarik == NULL) {
        hasilBalik = ESP_ERR_NO_MEM;
        break;
      }

      // Dapatkan keadaan tugas kini
      statistikLarikUkuranData = uxTaskGetSystemState(statistikLarik, statistikLarikUkuranData, &jalanPencacah);
      if (statistikLarikUkuranData == 0) {
        hasilBalik = ESP_ERR_INVALID_SIZE;
        break;
      }

      // Hitung total_elapse_time dalam satuan statistik waktu berjalan perioda jam
      if (jalanPencacah - sebelumnyaJalanPencacah == 0) {
        hasilBalik = ESP_ERR_INVALID_STATE;
        break;
      }

      LOG_RAW("\nTask stats interval %ds on %u cores\n", STATS_INTERVAL / 1000, CONFIG_FREERTOS_NUMBER_OF_CORES);
      LOG_RAW("\n| %-16s | %-10s | %-3s | %-4s | %-6s |\n", "Task name", "State", "Pri", "Core", "Core%");
      LOG_RAW("|------------------|------------|-----|------|--------|\n"); 
      // Cocokkan tugas dalam larik awal dengan larik akhir.
      for (int i = 0; i < statistikLarikUkuranData; i++) {
        float percentage_Waktu = ((float)statistikLarik[i].ulRunTimeCounter * 100.0f) / jalanPencacah;
        UBaseType_t coreId = statistikLarik[i].xCoreID;
        delay(5);
        LOG_RAW("| %-16s | %-10s | %3u | %4c | %5.1f%% |\n", 
          statistikLarik[i].pcTaskName, getTaskStateString(statistikLarik[i].eCurrentState), (int)statistikLarik[i].uxCurrentPriority, coreId == tskNO_AFFINITY ? '*' : '0' + (int)coreId, percentage_Waktu);
      }
      LOG_RAW("|------------------|------------|-----|------|--------|\n"); 
    } while (false);

    sebelumnyaJalanPencacah = jalanPencacah;
    free(statistikLarik);
    if (hasilBalik != ESP_OK) LOG_WRN("Failed to start task monitoring %s", espErrMsg(hasilBalik));
  } while (!sekaliKhusus);
  vTaskDelete(NULL);
}

void runTaskStats(bool _onceOnly) {
  // jalankan stat tugas pemantauan
  static bool sekaliKhusus = _onceOnly;
  // Ijinkan inti lain untuk menyelesaikan inisialisasi
  vTaskDelay(pdMS_TO_TICKS(100));
  // Buat dan mulai tugas statistik
  xTaskCreatePinnedToCore(statsTask, "statsTask", 4096, &sekaliKhusus, STATS_TASK_PRIO, NULL, tskNO_AFFINITY);
}
#endif

// Periksa statistik memori dan peringatan log bila batas rendah.
void checkMemory(const char* sumber) {
    // Baca nilai memori sekali untuk memastikan satu pembacaan yang konsisten.
    const uint32_t bebas_Heap  = ESP.getFreeHeap();
    const uint32_t maksimum_Alloc  = ESP.getMaxAllocHeap();
    const uint32_t minimum_Bebas   = ESP.getMinFreeHeap();
    const uint32_t bebas_Psram = ESP.getFreePsram();

    // Tentukan label sumber dengan aman untuk mencegah akses penunjuk kosong.
    const char* label = (sumber != nullptr && sumber[0] != '\0') ? sumber : "Setup";

    LOG_INF("%s Free: heap %lu, block: %lu, min: %lu, pSRAM %lu", 
            label, 
            static_cast<unsigned long>(bebas_Heap), 
            static_cast<unsigned long>(maksimum_Alloc), 
            static_cast<unsigned long>(minimum_Bebas), 
            static_cast<unsigned long>(bebas_Psram));

    // Catat peringatan jika tumpukan bebas berada di bawah batas.
    if (bebas_Heap < WARN_HEAP) {
        LOG_WRN("Free heap only %lu, min %lu", 
                static_cast<unsigned long>(bebas_Heap), 
                static_cast<unsigned long>(minimum_Bebas));
    }

    // Log peringatan jika blok maksimum dapat dialokasikan berada di bawah batas.
    if (maksimum_Alloc < WARN_ALLOC) {
        LOG_WRN("Max allocatable heap block is only %lu", 
                static_cast<unsigned long>(maksimum_Alloc));
    }

    // Jalankan statistik tugas bila sumber kosong dan debug diaktifkan.
    if ((sumber == nullptr || sumber[0] == '\0') && DEBUG_MEM) {
        runTaskStats();
    }
}

uint32_t checkStackUse(TaskHandle_t iniTugas, int indeksTugas) {
  // get minimum ukuran stack bebas untuk tugas sejak dimulai
  // askIdx digunakan untuk indeks minstack[] array
  static uint32_t tumpukanMinimum[20]; 
  uint32_t bebasTumpukan = 0;
  if (iniTugas != NULL) {
    bebasTumpukan = (uint32_t)uxTaskGetStackHighWaterMark(iniTugas);
    if (!tumpukanMinimum[indeksTugas]) {
      tumpukanMinimum[indeksTugas] = bebasTumpukan; // initialise
      LOG_INF("Task %s on core %d, initial stack space %lu", pcTaskGetTaskName(iniTugas), xPortGetCoreID(), bebasTumpukan);
    }
    if (bebasTumpukan < tumpukanMinimum[indeksTugas]) {
      tumpukanMinimum[indeksTugas] = bebasTumpukan;
      if (bebasTumpukan < MIN_STACK_FREE) LOG_WRN("Task %s on core %d, stack space only: %lu", pcTaskGetTaskName(iniTugas), xPortGetCoreID(), bebasTumpukan);
      else LOG_INF("Task %s on core %d, stack space reduced to %lu", pcTaskGetTaskName(iniTugas), xPortGetCoreID(), bebasTumpukan);
    }
  }
  return bebasTumpukan;
}

/************************ info sistem **************************/

#include <driver/gpio.h>
#include "esp32-hal-periman.h"

static void printGpioInfo() {
  // Berasal dari https://github.com/espressif/arduino-esp32/blob/master/cores/esp32/chip-debug-report.cpp
  LOG_RAW("Assigned GPIO Info:\n");
  for (uint8_t i = 0; i < SOC_GPIO_PIN_COUNT; i++) {
    if (!perimanPinIsValid(i)) continue;  //patok tidak valid
    peripheral_bus_type_t type = perimanGetPinBusType(i);
    if (type == ESP32_BUS_TYPE_INIT) continue;  //pin tidak digunakan

    char gpioInf[100];
    char* p = gpioInf;
#if defined(BOARD_HAS_PIN_REMAP)
    int dpin = gpioNumberToDigitalPin(i);
    if (dpin < 0) continue;  //pin tidak diekspor
    else p+= sprintf(p, "  D%-3d|%4u : ", dpin, i);
#else
    p+= sprintf(p, "  %4u : ", i);
#endif
    const char *extra_Jenis = perimanGetPinBusExtraType(i);
    if (extra_Jenis) p+= sprintf(p, "%s", extra_Jenis);
    else p+= sprintf(p, "%s", perimanGetTypeName(type));
    int8_t bus_NomorUrut = perimanGetPinBusNum(i);
    if (bus_NomorUrut != -1) p+= sprintf(p, "[%u]", bus_NomorUrut);

    int8_t bus_KanalData = perimanGetPinBusChannel(i);
    if (bus_KanalData != -1) p+= sprintf(p, "[%u]", bus_KanalData);
    *p = 0;
    delay(5);
    LOG_RAW("%s\n", gpioInf);
  }
}

// tampilkan peta partisi
const char* partitionTypeToStr(uint8_t type) {
  // Tipe peta pada string
  switch (type) {
    case ESP_PARTITION_TYPE_APP: return "APP";
    case ESP_PARTITION_TYPE_DATA: return "DATA";
    default: return "UNKNOWN";
  }
}

const char* partitionSubtypeToStr(uint8_t type, uint8_t subtype) {
  // Map subtype ke string berdasarkan tipe
  if (type == ESP_PARTITION_TYPE_APP) {
    switch (subtype) {
      case ESP_PARTITION_SUBTYPE_APP_FACTORY: return "Factory";
      case ESP_PARTITION_SUBTYPE_APP_OTA_0: return "OTA_0";
      case ESP_PARTITION_SUBTYPE_APP_OTA_1: return "OTA_1";
      case ESP_PARTITION_SUBTYPE_APP_OTA_2: return "OTA_2";
      case ESP_PARTITION_SUBTYPE_APP_OTA_3: return "OTA_3";
      case ESP_PARTITION_SUBTYPE_APP_OTA_4: return "OTA_4";
      case ESP_PARTITION_SUBTYPE_APP_OTA_5: return "OTA_5";
      default: return "App_Other";
    }
  } else if (type == ESP_PARTITION_TYPE_DATA) {
    switch (subtype) {
      case ESP_PARTITION_SUBTYPE_DATA_OTA: return "OTA_Data";
      case ESP_PARTITION_SUBTYPE_DATA_PHY: return "PHY";
      case ESP_PARTITION_SUBTYPE_DATA_NVS: return "NVS";
      case ESP_PARTITION_SUBTYPE_DATA_NVS_KEYS: return "NVS_Keys";
      case ESP_PARTITION_SUBTYPE_DATA_SPIFFS: return "SPIFFS";
      case ESP_PARTITION_SUBTYPE_DATA_FAT: return "FAT";
      default: return "Data_Other";
    }
  }
  return "Unknown";
}

static void printPartitionTable() {
  // tampilkan semua partisi
  delay(10);
  LOG_RAW("%-12s %-6s %-12s %-10s %-12s %-10s", "Partition", "Type", "Subtype", "Address", "Size", "Encrypted\n");
  LOG_RAW("-----------------------------------------------------------------\n");

  // Dapatkan iterator untuk semua partisi
  esp_partition_iterator_t iter = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, NULL);

  if (iter == NULL) {
    LOG_ERR("No partitions found");
    return;
  }

  // Memulai melalui semua partisi
  do {
    const esp_partition_t* bagian = esp_partition_get(iter);
    const char* jenisTeks = partitionTypeToStr(bagian->type);
    const char* subtypeTeks = partitionSubtypeToStr(bagian->type, bagian->subtype);
    const char* label = bagian->label;
    delay(5);
    LOG_RAW("%-12s %-6s %-12s 0x%08lX %-12s %-10s\n",
      label, jenisTeks, subtypeTeks, bagian->address, fmtSize(bagian->size), bagian->encrypted ? "Yes" : "No");
    iter = esp_partition_next(iter);
  } while (iter != NULL);

  // Iterator bebas
  esp_partition_iterator_release(iter);
}

void showSys() {
  // rincian sistem keluaran ke log web
  logLine();
  boardInfo();
  logLine();
  LOG_RAW("%s v%s, arduino-esp32 v%s\n", APP_NAME, APP_VER, ESP_ARDUINO_VERSION_STR);
#ifdef IS_ADBLOCKER
  // muncul waktu dan kondisi jam
  char tersambungWaktu[20];
  formatElapsedTime(tersambungWaktu, millis());
  time_t sekarangEpok = getEpoch();
  char jamSistemTeks[20];
  strftime(jamSistemTeks, sizeof(jamSistemTeks), "%Y-%m-%d %H:%M:%S", localtime(&sekarangEpok));
  LOG_RAW("Uptime %s (d-hh:mm:ss), clock %s %s (%s)\n", tersambungWaktu, jamSistemTeks, timezone, waktuSinkron ? "NTP synced" : "not NTP synced");
  dnsStats(); // Penhitungan DNS
#endif
  logLine();
  printPartitionTable();
  logLine();
  printGpioInfo();
  logLine();
  runTaskStats(true);
  logLine();
  //gpio_dump_io_configuration(stdout, SOC_GPIO_VALID_GPIO_MASK);
}

void showHWM(const char* msg) {
  uint32_t bebasTumpukan = (uint32_t)uxTaskGetStackHighWaterMark(NULL);
  LOG_DBG("%s: stack for task %s has min %lu bytes",  msg, pcTaskGetName(NULL), bebasTumpukan);
  delay(250);
}

