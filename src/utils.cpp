
// Utilitas umum untuk mendukung:
// - NTP dan waktu
// - base64 / pengkodean url
// - awal mula perangkat & tidur
// - fungsi string
// - Penangan LED
//
// s60sc 2021, 2023, 2025, 2026
// beberapa fungsi berdasarkan kode yang berkontribusi oleh gemi254

#include "appGlobals.h"

size_t peringatanPenyanggaUkuranData = 0;
size_t maksimumPeringatanTampunganUkuranData = 32 * 1024;
byte* alertBuffer = NULL; // buffer untuk gambar telegram / smtp alert
int bangunPin = -1; // jika bangunGunakan adalah benar
int bangunTingkat; // jika bangunGunakan adalah benar
bool bangunGunakan = false; // benar untuk memungkinkan aplikasi untuk tidur dan bangun
char* tampunganJson = NULL;
UBaseType_t STACK_MEM; // ijinkan beberapa stack tugas untuk menggunakan psram bila tersedia
RTC_DATA_ATTR uint32_t tersisaJumlahDetik = 0;
RTC_NOINIT_ATTR char turunTeganganStatusData;
uint32_t lelapTidurPewaktu = 0;
TaskHandle_t statusDataPeriksaPegangan = NULL;

#define xstr(s) str(s)
#define str(s) #s
const char* penyimpananJenis = xstr(STORAGE);

static void initBrownout();

/************************** NTP  **************************/

// Gunakan zona waktu POSIX dari https://raw.githubusercontent.com/nayarsystems/posix_tz_db/master/zones.csv
uint8_t jamAlarm = 1;

time_t getEpoch() {
  struct timeval tv;
  gettimeofday(&tv, NULL);
  return tv.tv_sec;
}

void dateFormat(char* masukTampungan, size_t masukTampunganPanjang, bool isFolder) {
  // bangun nama berkas dari tanggal/waktu
  time_t epokKini = getEpoch();
  if (isFolder) strftime(masukTampungan, masukTampunganPanjang, "/%Y%m%d", localtime(&epokKini));
  else strftime(masukTampungan, masukTampunganPanjang, "/%Y%m%d/%Y%m%d_%H%M%S", localtime(&epokKini));
}

static void showLocalTime(const char* waktuSrc) {
  time_t epokKini = getEpoch();
  char waktuFormat[20];
  strftime(waktuFormat, sizeof(waktuFormat), "%d/%m/%Y %H:%M:%S", localtime(&epokKini));
  LOG_INF("Got current time from %s: %s with tz: %s", waktuSrc, waktuFormat, timezone);
}

void syncToBrowser(uint32_t perambanUTC) {
  // Selaraskan ke jam peramban bila tidak selaras
  if (!waktuSinkron) {
    struct timeval tv;
    tv.tv_sec = perambanUTC;
    settimeofday(&tv, NULL);
    setenv("TZ", timezone, 1);
    tzset();
    showLocalTime("browser");
  }
}

void formatElapsedTime(char* waktuTeks, uint32_t waktuNilaiSingkat, bool nomorHari) {
  // waktu berlalu yang aplikasi telah berjalan
  uint32_t secs = waktuNilaiSingkat / 1000; //ubah milidetik ke detik
  uint32_t mins = secs / 60; //ubah detik ke menit
  uint32_t jumlahJam = mins / 60; //mengubah menit ke jam
  uint32_t days = jumlahJam / 24; //mengubah jam ke hari
  secs = secs - (mins * 60); //Kurangi detik yang diubah menjadi menit untuk menampilkan 59 detik maksimal
  mins = mins - (jumlahJam * 60); //Kurangi menit ke jam yang diubah untuk menampilkan maksimal 59 menit
  jumlahJam = jumlahJam - (days * 24); //Kurangi jam yang diubah menjadi hari untuk menampilkan 23 jam maksimal
  if (nomorHari) sprintf(waktuTeks, "%02lu:%02lu:%02lu", jumlahJam, mins, secs);
  else sprintf(waktuTeks, "%lu-%02lu:%02lu:%02lu", days, jumlahJam, mins, secs);
}

static time_t setAlarm(uint8_t jamAlarm) {
  // menghitung tanggal alarm di masa depan berdasarkan tanggal waktu kini
  // Pastikan zona waktu relevan diidentifikasi (baku GMT0)
  time_t epokKini = getEpoch();
  struct tm* timeinfo = localtime(&epokKini);
  // Tetapkan tanggal dan waktu alarm untuk jam berikutnya yang dipilih
  int berikutHariTunggal = 0; // mencoba hari yang sama kemudian hari berikutnya
  do {
    timeinfo->tm_mday += berikutHariTunggal;
    timeinfo->tm_hour = jamAlarm;
    timeinfo->tm_min = 0;
    timeinfo->tm_sec = 0;
    berikutHariTunggal = 1;
  } while (mktime(timeinfo) < epokKini);
  char masukTampungan[30];
  strftime(masukTampungan, sizeof(masukTampungan), "%d/%m/%Y %H:%M:%S", timeinfo);
  LOG_INF("Alarm scheduled at %s", masukTampungan);
  // kembali alarm waktu masa depan sebagai epoch detik
  return mktime(timeinfo);
}

bool checkAlarm() {
  // Periksa alarm harian dari appPing()
  static time_t rolloverEpok = 0;
  if (waktuSinkron && getEpoch() >= rolloverEpok) {
    // waktu alarm tercapai, kecuali panggilan pertama
    bool notInisialisasi = (rolloverEpok == 0) ? false : true;
    rolloverEpok = setAlarm(jamAlarm); // Atur waktu alarm berikutnya
    return notInisialisasi;
  }
  return false;
}

/****************** mingguan dijadwalkan dimulai kembali ******************/
// restart c. 02:00 setiap Selasa (waktu lokal per 'timezone' setting), untuk membersihkan apapun
// jangka panjang pecahan memori. Jika waktu NTP tidak pernah diperoleh, kembali ke sebuah
// Mulai ulang setelah tujuh hari berdasarkan millis().

#define RESTART_WDAY 2 // tm_wday pada struct tm memakai 0 untuk Minggu, 1 untuk Senin, 2 untuk Selasa, dst.
#define RESTART_HOUR 2 // 02:00
#define MIN_RESTART_GAP_SECS (24UL * 60 * 60) // Abaikan jadwal jika selang sejak mulai ulang terakhir lebih pendek dari nilai ini
#define FALLBACK_UPTIME_MS (7UL * 24 * 60 * 60 * 1000UL) // 7 hari berdasarkan millis() yang kembali ke nol setelah sekitar 49,7 hari

// jadwal terakhir waktu yang dijadwalkan dimulai (epoch secs), menjaga terhadap pengulangan yang dijalankan ulang disebabkan
// misalnya akibat kekeliruan jadwal berikutnya. ESP.restart() menginisialisasi ulang RTC_DATA_ATTR.
// (hanya bertahan dari tidur nyenyak), jadi RTC_NOINIT_ATTR + sebuah tanda validitas nomor ajaib adalah
// sebagai pengganti, mengikuti pola log dan deteksi kegagalan di utilsLog.cpp
// berisi data acak pada daya asli naik, yang terakhir Dijadwalkan Ulang penjaga terhadap
RTC_NOINIT_ATTR time_t terakhirScheduledMulaiUlangEpok;
RTC_NOINIT_ATTR uint32_t terakhirScheduledMulaiUlangValid;

static time_t nextWeeklyRestartEpoch(time_t dariEpok) {
  // Jadwal RESTART_WDAY berikut pada RESTART_HOUR, setelah waktu acuan
  struct tm timeinfo = *localtime(&dariEpok);
  int hariAhead = (RESTART_WDAY - timeinfo.tm_wday + 7) % 7;
  timeinfo.tm_mday += hariAhead;
  timeinfo.tm_hour = RESTART_HOUR;
  timeinfo.tm_min = 0;
  timeinfo.tm_sec = 0;
  timeinfo.tm_isdst = -1;
  time_t berikutEpok = mktime(&timeinfo);
  if (berikutEpok <= dariEpok) berikutEpok += 7UL * 24 * 60 * 60; // hari ini adalah hari start ulang tapi waktu telah berlalu
  return berikutEpok;
}

static void checkScheduledRestart() {
  // Periksa jadwal mingguan melalui statusCheckTask() dan gunakan waktu aktif jika NTP tidak tersedia
  static time_t berikutMulaiUlangEpok = 0;
  static bool cadanganSiaga = true;

  if (waktuSinkron) {
    time_t sekarangEpok = getEpoch();
    if (!berikutMulaiUlangEpok) {
      berikutMulaiUlangEpok = nextWeeklyRestartEpoch(sekarangEpok);
      char masukTampungan[30];
      strftime(masukTampungan, sizeof(masukTampungan), "%d/%m/%Y %H:%M:%S", localtime(&berikutMulaiUlangEpok));
      LOG_INF("Next scheduled weekly restart due: %s", masukTampungan);
    }
    if (sekarangEpok >= berikutMulaiUlangEpok) {
      bool nomorPriorMulaiUlang = (terakhirScheduledMulaiUlangValid != MAGIC_NUM);
      if (nomorPriorMulaiUlang || (sekarangEpok - terakhirScheduledMulaiUlangEpok) >= (time_t)MIN_RESTART_GAP_SECS) {
        terakhirScheduledMulaiUlangEpok = sekarangEpok;
        terakhirScheduledMulaiUlangValid = MAGIC_NUM;
        LOG_ALT("Weekly scheduled restart due (Tuesday %02u:00 %s)", RESTART_HOUR, timezone);
        doRestart("weekly scheduled restart");
      } else {
        LOG_WRN("Weekly scheduled restart due, but skipped as last restart was under 24 hrs ago");
        berikutMulaiUlangEpok = nextWeeklyRestartEpoch(sekarangEpok); // Jadwal ulang jadi ini tidak berulang setiap siklus
      }
    }
  } else if (cadanganSiaga && millis() >= FALLBACK_UPTIME_MS) {
    // Waktu NTP tidak pernah diperoleh - mundur ke uptime berbasis start ulang
    cadanganSiaga = false; // penjaga re-entry sampai reboot aktual terjadi
    LOG_ALT("Weekly scheduled restart fallback: 7 days uptime reached without NTP sync");
    doRestart("uptime fallback restart (no NTP sync)");
  }
}

/********************** fungsi misc ************************/

bool changeExtension(char* namaBerkas, const char* luarBaru) {
  // ganti ekstensi berkas asli dengan ekstensi yang diberikan (buffer harus cukup besar)
  size_t masukNamaPenunjuk = strlen(namaBerkas);
  // cari '.' sebelum teks ekstensi
  while (masukNamaPenunjuk > 0 && namaBerkas[masukNamaPenunjuk] != '.') masukNamaPenunjuk--;
  masukNamaPenunjuk++;
  size_t luarPanjang = strlen(luarBaru);
  memcpy(namaBerkas + masukNamaPenunjuk, luarBaru, luarPanjang);
  namaBerkas[masukNamaPenunjuk + luarPanjang] = 0;
  return (masukNamaPenunjuk > 1) ? true : false;
}

bool calcProgress(int kemajuanNilaiSingkat, int nilaiSingkatTotal, int persenLaporan, uint8_t &pcKemajuan) {
  // menghitung kemajuan persentase, hanya melaporkan kembali pada batas peratusReport
  uint8_t percentage = (kemajuanNilaiSingkat * 100) / nilaiSingkatTotal;
  if (percentage >= pcKemajuan + persenLaporan) {
    pcKemajuan = percentage;
    return true;
  } else return false;
}

bool urlEncode(const char* masukNilaiSingkat, char* tersandi, size_t ukuranDataMaksimum) {
  int tersandiPanjang = 0;
  char hexTabel[] = "0123456789ABCDEF";
  while (*masukNilaiSingkat) {
    if (isalnum(*masukNilaiSingkat) || strchr("$-_.+!*'(),:@~#", *masukNilaiSingkat)) {
      *tersandi++ = *masukNilaiSingkat;
      tersandiPanjang++;
    } else {
      tersandiPanjang += 3; 
      *tersandi++ = '%';
      *tersandi++ = hexTabel[(*masukNilaiSingkat) >> 4];
      *tersandi++ = hexTabel[*masukNilaiSingkat & 0xf];
    }
    if (tersandiPanjang >= ukuranDataMaksimum) return false;  // Penyangga overflow
    masukNilaiSingkat++;
  }
  *tersandi = 0;
  return true;
}

void urlDecode(char* masukNilaiSingkat) {
  // Teroptimasi: Tabel pencarian konstanta-waktu yang telah diaputkan (LUT) untuk menghilangkan bitwise generik
  // dan operasi aritmetik dalam loop panas, mengurangi CPU overhead selama hex decoding.
  static const uint8_t hexDecodeLUT[256] = {
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0, 0, 0, 0, 0, 0,
      0, 10, 11, 12, 13, 14, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 10, 11, 12, 13, 14, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
  };

  // ganti karakter terkode url di tempat
  char* bacaPenunjuk = masukNilaiSingkat;
  char* tulisPenunjuk = masukNilaiSingkat;
  while (*bacaPenunjuk) {
    if (*bacaPenunjuk == '%' && isxdigit((unsigned char)bacaPenunjuk[1]) && isxdigit((unsigned char)bacaPenunjuk[2])) {
      char h1 = bacaPenunjuk[1];
      char h2 = bacaPenunjuk[2];
      int v1 = hexDecodeLUT[(unsigned char)h1];
      int v2 = hexDecodeLUT[(unsigned char)h2];
      *tulisPenunjuk++ = (char)((v1 << 4) | v2);
      bacaPenunjuk += 3;
    } else if (*bacaPenunjuk == '+') {
      // + adalah ruang terkode dalam bentuk data
      *tulisPenunjuk++ = ' ';
      bacaPenunjuk++;
    } else {
      *tulisPenunjuk++ = *bacaPenunjuk++;
    }
  }
  *tulisPenunjuk = 0;
}

void listBuff (const uint8_t* b, size_t len) {
  // isi buffer keluaran sebagai hex, 16 bytes per baris
  if (!len || !b) LOG_WRN("Nothing to print");
  else {
    for (size_t i = 0; i < len; i += 16) {
      int linelen = (len - i) < 16 ? (len - i) : 16;
      for (size_t k = 0; k < linelen; k++) LOG_RAW(" %02x", b[i+k]);
      puts(" ");
    }
  }
}

size_t isSubArray(uint8_t* haystack, uint8_t* needle, size_t hUkuranData, size_t nUkuranData) {
  // cari subarray (needle) dalam array lain (haystack)
  size_t h = 0, n = 0; // Dua penunjuk untuk melintasi array
  // Antar kedua array secara bersamaan
  while (h < hUkuranData && n < nUkuranData) {
    // Jika elemen cocok, peningkatan kedua penunjuk
    if (haystack[h] == needle[n]) {
      h++;
      n++;
      // Jika pin benar-benar melintasi
      if (n == nUkuranData) return h; // Posisi akhir pin
    } else {
      // jika tidak, peningkatan h dan reset n
      h = h - n + 1;
      n = 0;
    }
  }
  return 0; // tidak ditemukan
}

void removeChar(char* s, char c) {
  // hapus karakter yang dinyatakan dari string
  int penulis = 0, pembaca = 0;
  while (s[pembaca]) {
    if (s[pembaca] != c) s[penulis++] = s[pembaca];
    pembaca++;       
  }
  s[penulis] = 0;
}

void replaceChar(char* s, char c, char r) {
  // ganti karakter yang dinyatakan dalam string
  int pembaca = 0;
  while (s[pembaca]) {
    if (s[pembaca] == c) s[pembaca] = r;
    pembaca++;
  }
}

char* fmtSize (uint64_t ukuranDataNilaiSingkat) {
  // ukuran format sesuai dengan besarnya
   // memutar buffer pool untuk mendukung hingga 4 panggilan per format string
  static char kembaliTeks[4][24];
  static uint8_t indeks = 0;
  char* buf = kembaliTeks[indeks++ & 3];
  if (ukuranDataNilaiSingkat < 50 * 1024) snprintf(buf, sizeof(kembaliTeks[0]), "%llu bytes", (unsigned long long)ukuranDataNilaiSingkat);
  else if (ukuranDataNilaiSingkat < ONEMEG) snprintf(buf, sizeof(kembaliTeks[0]), "%lluKB", (unsigned long long)(ukuranDataNilaiSingkat / 1024));
  else if (ukuranDataNilaiSingkat < ONEMEG * 1024) snprintf(buf, sizeof(kembaliTeks[0]), "%0.1fMB", (double)(ukuranDataNilaiSingkat) / ONEMEG);
  else snprintf(buf, sizeof(kembaliTeks[0]), "%0.1fGB", (double)(ukuranDataNilaiSingkat) / (ONEMEG * 1024));
  return buf;
}

char* trim(char* str) {
  // trim whitespace sekitar string
    char* start = str;
    char* end;
    // Trim memimpin whitespace
    while (*start && isspace((unsigned char)*start)) start++;
    if (*start == '\0') {
        *str = '\0';
        return str;
    }
    // Trim tertinggal whitespace
    end = start + strlen(start) - 1;
    while (end > start && isspace((unsigned char)*end)) end--;
    *(end + 1) = '\0';
    // Shift string kembali ke buffer asli bila diperlukan
    if (start != str) memmove(str, start, end - start + 2);
    return str;
}

char* toCase(char *s, bool keKecil) {
  // ubah string yang diberikan ke huruf lebih rendah atau atas
  for (char *p = s; *p; ++p) *p = keKecil ? (char)tolower((unsigned char)*p) : (char)toupper((unsigned char)*p);
  return s;
}

/********************** fungsi analog ************************/

uint16_t smoothAnalog(int analogPin, int sampelTotal) {
  // mendapatkan rata-rata nilai analog pin 
  uint32_t level = 0; 
  if (analogPin > 0) {
    for (int j = 0; j < sampelTotal; j++) level += analogRead(analogPin); 
    level /= sampelTotal;
  }
  return level;
}

void setupADC() {
  analogSetAttenuation(ADC_ATTEN);
  analogReadResolution(ADC_BITS);
}

float smoothSensor(float terbaruNilaiSingkat, float halusNilaiSingkat, float alpha) {
  // filter Rata-rata Pengembang Eksponensial sederhana 
  // dimana alfa diantara 0.0 (maksimalkan) dan 1.0 (tidak mulus)
  return (terbaruNilaiSingkat * alpha) + halusNilaiSingkat * (1.0f - alpha);
}

// sensor suhu chip onboard
#if CONFIG_IDF_TARGET_ESP32
extern "C" {
// Gunakan internal pada sensor suhu chip (jika ada)
uint8_t temprature_sens_read(); // sic
}
#elif CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32C3 || CONFIG_IDF_TARGET_ESP32S2 || CONFIG_IDF_TARGET_ESP32P4
#include "driver/temperature_sensor.h"
static temperature_sensor_handle_t sementara_Sensor = NULL;
#endif

static void prepInternalTemp() {
#if CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32C3 || CONFIG_IDF_TARGET_ESP32S2 || CONFIG_IDF_TARGET_ESP32P4
  // setup sensor internal
  temperature_sensor_config_t sementara_Sensor_Konfigurasi = TEMPERATURE_SENSOR_CONFIG_DEFAULT(20, 100);
  temperature_sensor_install(&sementara_Sensor_Konfigurasi, &sementara_Sensor);
  temperature_sensor_enable(sementara_Sensor);
#endif
}

float readInternalTemp() {
  float bulatSementara = NULL_TEMP;
#if CONFIG_IDF_TARGET_ESP32
  // ubah pada chip suhu mentah dalam F ke suhu Celsius
  bulatSementara = (temprature_sens_read() - 32) / 1.8f;  // nilai dari 55 berarti tidak ada
#elif CONFIG_IDF_TARGET_ESP32S2 || CONFIG_IDF_TARGET_ESP32C3 || CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32P4
    temperature_sensor_get_celsius(sementara_Sensor, &bulatSementara); 
#endif
  return bulatSementara;
}


/****************** base 64 ******************/

// Tabel Pencarian Base64 Optimal
// - constexpr: Dievaluasi pada waktu kompilasi, ditempatkan dalam .rodata (Flash), tidak ada penggunaan RAM.
// - uint8_t: Cocok dengan tipe penyangga tujuan yang tepat, mencegah konversi implisit.
// - 64: Ukuran tepat untuk 6-bit indikes (0-63). Tidak ada byte null-terminator yang terbuang.
constexpr uint8_t BASE64_LUT[64] = {
    'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M', 'N', 'O', 'P',
    'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z', 'a', 'b', 'c', 'd', 'e', 'f',
    'g', 'h', 'i', 'j', 'k', 'l', 'm', 'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v',
    'w', 'x', 'y', 'z', '0', '1', '2', '3', '4', '5', '6', '7', '8', '9', '+', '/'
};

const uint8_t* encode64chunk(const uint8_t* inp, size_t valid_Bita) {
  // Terima hingga tiga bita masukan dan hasilkan empat bita Base64.
  // valid_byte harus 1, 2, atau 3.
  const size_t hilang_Bita = 3 - valid_Bita;
  thread_local static uint8_t b64[4]; // Thread-local untuk mencegah kondisi ras
  uint32_t tampungan = 0; // Tahan sampai 3 byte sebagai bergeser 24 bit

  // Unrolled shift input ke buffer untuk kinerja maksimum
  if (valid_Bita > 0) {
    tampungan |= ((uint32_t)inp[0]) << 16;
  }
  if (valid_Bita > 1) {
    tampungan |= ((uint32_t)inp[1]) << 8;
  }
  if (valid_Bita > 2) {
    tampungan |= ((uint32_t)inp[2]);
  }

  // Unrolled 6-bit output ekstraksi dan pengkodean
  b64[0] = BASE64_LUT[(tampungan >> 18) & 0x3F];
  b64[1] = BASE64_LUT[(tampungan >> 12) & 0x3F];
  b64[2] = BASE64_LUT[(tampungan >> 6) & 0x3F];
  b64[3] = BASE64_LUT[tampungan & 0x3F];

  // Pengisi untuk potongan terakhir bila kurang dari 3 bita yang valid
  if (hilang_Bita > 0) {
    b64[3] = '=';
  }
  if (hilang_Bita > 1) {
    b64[2] = '=';
  }

  return b64;
}

const char* encode64(const char* inp) {
  // Pembantu ke base64 encode string hingga panjang 90 karakter.
  thread_local static char tersandi[121]; // Ruang terpisah tiap utas untuk ekspansi 4/3 dan penutup teks
  tersandi[0] = '\0';
  
  if (inp == nullptr) {
    return tersandi;
  }

  size_t len = strlen(inp);
  if (len > 90) {
    LOG_WRN("Input string too long: %zu chars", len);
    len = 90;
  }

  size_t keluarPanjang = 0;
  for (size_t i = 0; i < len; i += 3) {
    // Hitung byte yang valid untuk potongan ini (1, 2, atau 3)
    size_t valid_Bita = (len - i < 3) ? (len - i) : 3;
    
    // Salin 4 byte dari hasil potongan
    const uint8_t* chunk = encode64chunk((const uint8_t*)inp + i, valid_Bita);
    tersandi[keluarPanjang]     = (char)chunk[0];
    tersandi[keluarPanjang + 1] = (char)chunk[1];
    tersandi[keluarPanjang + 2] = (char)chunk[2];
    tersandi[keluarPanjang + 3] = (char)chunk[3];
    
    keluarPanjang += 4;
  }
  
  tersandi[keluarPanjang] = '\0';  
  return tersandi;
}


/********************* Driver Lampu LED **********************/

// Warna-lajang (anlogWrite), WS2812 / SK6812 (RgbLedWrit), 3-pin RGB (ledcWrites)
// DevStatus -> colour + blink, global perceptual brightness,
// Gunakan warna yang terlebar (Red, Kuning, Hijau, Cyan, Biru, Magenta) untuk negara-negara penting
// Untuk satu warna LED rata-rata merah/Green / Biru 85, Orange 98, Kuning 131, Lime 122, Cyan 170, Magenta 138, White 255.
//
// s60sc 2026

int lampuPinG = -1; // RGB3Pin saja (hijau)
int lampuPinB = -1; // RGB3Pin saja (biru)
int pinLampu; // pin untuk satu warna LED, WS2812, 3 warna merah RGB
uint8_t tingkatLampu; // kecerahan lampu pada papan yang dikenyangkan 
bool otomatisLampu = false; // jika benar bersama dengan piruse dan akselerometerGunakan, aktifkan lampu ketika PIR atau accelerometer diaktifkan pada malam hari
bool malamLampu; // jika benar, lampu menyala di malam hari (tidak digunakan)
int modeLampu; // bagaimana lampu digunakan
int jenisLampu = 0; // tipe lampu LED 
int lampuAktifHi; // dan apabila pelita di dinyalakan,

// Kelipatan dua dari durasi kedipan cepat
enum class Blink : uint8_t { Solid, Slow, Medium, Fast, Rapid, Count };
enum class Color : uint8_t {
  Red, Orange, Yellow, Lime, Green, Teal, Cyan, 
  Azure, Blue, Violet, Magenta, White, Count
};

// Tipe data
struct Rgb { uint8_t r, g, b; };

struct LedStyle {
  Color color;
  Blink blink;
};

TaskHandle_t ledPegangan = NULL;
static Brightness iniBright = (Brightness)tingkatLampu;
static LedType iniLedJenis = (LedType)jenisLampu;
static DevStatus iniStatusData = DevStatus::STARTING; // initial state  DevStatus enum must start with {READY, STARTING, FAILURE, ...
static const uint32_t pwmFrekuensiHz = 5000; // digunakan oleh RGB3Pin dan Mono
static constexpr uint32_t kTickMs = 125; // durasi berkedip cepat dalam ms
static bool inisialisasiLampu = false;

// Tabel predeclared 
constexpr Rgb kPalette[] = {
  // harus dalam urutan yang sama sebagai warna enum
    /* Red     */ {255,   0,   0},
    /* Orange  */ {255,  40,   0},
    /* Yellow  */ {255, 140,   0},
    /* Lime    */ {110, 255,   0},
    /* Green   */ {  0, 255,   0},
    /* Teal    */ {  0, 255,  80},
    /* Cyan    */ {  0, 255, 255},
    /* Azure   */ {  0, 100, 255},
    /* Blue    */ {  0,   0, 255},
    /* Violet  */ {120,   0, 255},
    /* Magenta */ {255,   0, 160},
    /* White   */ {255, 255, 255},
};
static_assert(std::size(kPalette) == static_cast<size_t>(Color::Count), "kPalette must have one entry per Color");

constexpr LedStyle kStyles[] = {
  // Nilai DevStatus diterapkan dalam urutan ini
  // entri pertama harus selalu putih padat jika negara bagian berbeda tidak digunakan
  {Color::White,  Blink::Solid},
  {Color::Cyan,   Blink::Medium},
  {Color::Red,    Blink::Rapid},
  {Color::Blue,   Blink::Medium}, 
  {Color::Green,  Blink::Solid},
  {Color::Yellow, Blink::Fast},
  {Color::Magenta, Blink::Slow},
};
static_assert(std::size(kStyles) >= static_cast<size_t>(DevStatus::Count), "LedStyle must have an entry in order of each devStatus");

// Perceived % -> scale, gamma 2.2: round(255 * p^2.2)
constexpr uint8_t kBrightnessSkala[] = { 0, 12, 55, 135, 255 };   // Off/Low/Medium/High/Full
static_assert(std::size(kBrightnessSkala) == static_cast<size_t>(Brightness::Count),
    "kBrightnessScale must have one entry per Brightness");

constexpr uint8_t kBlinkToggleKetukan[] = {
  0,   // Solid
  8,   // Lambat (toggle setiap 1000 ms)
  4,   // Sedang (toggle setiap 500 ms)
  2,   // Cepat (toggle setiap 250 ms)
  1    // Rapid (toggle setiap 125 ms)
};
static_assert(std::size(kBlinkToggleKetukan) == static_cast<size_t>(Blink::Count), "kBlinkToggleTicks must have one entry per Blink");

// Pencari bantuan 
constexpr const LedStyle& styleFor(DevStatus s) { return kStyles[static_cast<size_t>(s)]; }
constexpr Rgb rgbOf(Color c)                 { return kPalette[static_cast<size_t>(c)]; }

constexpr uint8_t scaleChannel(uint8_t kanal, uint8_t s) {
  return static_cast<uint8_t>((kanal * s + 127) / 255);
}

constexpr Rgb render(Color c, Brightness b) {
  const Rgb     p = rgbOf(c);
  const uint8_t s = kBrightnessSkala[static_cast<size_t>(b)];
  return { scaleChannel(p.r, s), scaleChannel(p.g, s), scaleChannel(p.b, s) };
}

// LED berwarna tunggal: rata-rata dari kanal (sudah menskalakan kecerahan)
constexpr uint8_t monoLevel(const Rgb& c) {
  return static_cast<uint8_t>((c.r + c.g + c.b) / 3);
}

static_assert(monoLevel({255, 255, 255}) == 255, "White must map to full level");

// Berbagi antara penelepon API dan leadtask (dijaga oleh m_mux)
portMUX_TYPE m_mux  = portMUX_INITIALIZER_UNLOCKED;
Rgb          m_AktifWarna     = {0, 0, 0};
uint8_t      m_ToggleKetukan = 0;  // 0 = solid
uint8_t      m_TickJumlahTotal   = 0;
bool         m_FaseAktif     = true;
bool         m_Perubahan      = false;   // ubah, redraw pada tick berikutnya

// Panggung keluaran: dipanggil dari leadedTask (atau leadedInit sebelum tugas dimulai)
void writeLed(const Rgb& c) {
  switch (iniLedJenis) {
    case LedType::WS2812:
      rgbLedWrite(pinLampu, c.r, c.g, c.b);
      break;
    case LedType::RGB3Pin: {
      const uint8_t r = lampuAktifHi ? 255 - c.r : c.r;
      const uint8_t g = lampuAktifHi ? 255 - c.g : c.g;
      const uint8_t b = lampuAktifHi ? 255 - c.b : c.b;
      ledcWrite(pinLampu, r);
      ledcWrite(lampuPinG, g);
      ledcWrite(lampuPinB, b);
      break;
    }
    case LedType::Mono: 
    default: {
      const uint8_t v = monoLevel(c);
      analogWrite(pinLampu, lampuAktifHi ? 255 - v : v);
      break;
    }
  }
}

void ledTask(void*) {
  TickType_t lastWake = xTaskGetTickCount();
  const TickType_t period = pdMS_TO_TICKS(kTickMs);

  while (true) {
    vTaskDelayUntil(&lastWake, period);
    bool jalankanTulis = false;
    Rgb  keluar;

    portENTER_CRITICAL(&m_mux);
    if (m_Perubahan) {  // status atau kecerahan baru
      m_Perubahan = false;
      jalankanTulis = true;
    } else if (m_ToggleKetukan != 0 && ++m_TickJumlahTotal >= m_ToggleKetukan) {
      m_TickJumlahTotal = 0;
      m_FaseAktif   = !m_FaseAktif;
      jalankanTulis     = true;
    }
    keluar = m_FaseAktif ? m_AktifWarna : Rgb{0, 0, 0};
    portEXIT_CRITICAL(&m_mux);

    if (jalankanTulis) writeLed(keluar);
  }
}

// Hitung ulang data tugas dari status dan kecerahan. Mulai kedipan dalam keadaan menyala.
void applyState() {
  const LedStyle& st = styleFor(iniStatusData);
  const Rgb     on = render(st.color, iniBright);
  const uint8_t tk = kBlinkToggleKetukan[static_cast<size_t>(st.blink)];

  portENTER_CRITICAL(&m_mux);
  m_AktifWarna     = on;
  m_ToggleKetukan = tk;
  m_TickJumlahTotal   = 0;
  m_FaseAktif     = true;
  m_Perubahan       = true;
  portEXIT_CRITICAL(&m_mux);
}

// Tata status perangkat: tingkat warna dan kedipan berasal dari tabel yang telah ditentukan sebelumnya.
static void updateStatusLed(DevStatus s) {
  iniStatusData = s;
  applyState();
}

static void setLedBrightness(Brightness b) {
  iniBright = b;
  applyState();
}

static void setupLamp() {
  // lampu setup LED sesuai dengan tipe
  if (!inisialisasiLampu) {
    char nilaiSingkat[12];
    bool lampuSetelanBerubah = false; // hanya menulis ulang konfigurasi.txt ketika nilai papan berbeda
#ifdef LED_GPIO_NUM
    lampuSetelanBerubah = (pinLampu != LED_GPIO_NUM);
    pinLampu = LED_GPIO_NUM;
    snprintf(nilaiSingkat, sizeof(nilaiSingkat), "%d", pinLampu);
#if !defined(STANDALONE)
    updateConfigVect("lampPin", nilaiSingkat);
#endif
#endif // LED_GPIO_NUM
#ifdef USE_WS2812
    if (jenisLampu != (int)LedType::WS2812) lampuSetelanBerubah = true;
    jenisLampu = (int)LedType::WS2812;
#else
    if (jenisLampu == 0) jenisLampu = (int)LedType::Mono;
#endif
    snprintf(nilaiSingkat, sizeof(nilaiSingkat), "%d", jenisLampu);
#if !defined(STANDALONE)
    updateConfigVect("lampType", nilaiSingkat);
#endif
    iniLedJenis = (LedType)jenisLampu;
    char teksLampu[16];
    if (pinLampu) {
      // setup perangkat keras
      switch (iniLedJenis) {
        case LedType::RGB3Pin:
          ledcAttach(pinLampu, pwmFrekuensiHz, 8);
          ledcAttach(lampuPinG, pwmFrekuensiHz, 8);
          ledcAttach(lampuPinB, pwmFrekuensiHz, 8);
          snprintf(teksLampu, sizeof(teksLampu), "RGB3Pin");
          break;
        case LedType::WS2812:
          // rgbLedWrite() menyiapkan RMT pada panggilan pertama
          snprintf(teksLampu, sizeof(teksLampu), "WS2812");
          break;
        case LedType::Mono:
        default:
          analogWriteResolution(pinLampu, 8);  // 8 bit
          analogWriteFrequency(pinLampu, pwmFrekuensiHz);
          snprintf(teksLampu, sizeof(teksLampu), "Mono");
          break;
      }
      applyState();
      m_Perubahan = false;
      writeLed(m_AktifWarna);  // keadaan awal
      if (ledPegangan == NULL) {
        if (xTaskCreateWithCaps(&ledTask, "ledTask", LED_STACK_SIZE, NULL, LED_PRI, &ledPegangan, STACK_MEM) != pdPASS) {
          LOG_ERR("Failed to create ledTask");
          return; // Jangan set lampin ke true jika pembuatan tugas gagal
        }
      }
      inisialisasiLampu = true;
      if (tingkatLampu > 0) setLedBrightness ((Brightness)tingkatLampu);
      // tampilkan status lampu selama startup jika mati
      else {
        Brightness b = (jenisLampu == (int)LedType::Mono) ? Brightness::High : Brightness::Low;
        setLedBrightness(b);
      }
 #ifdef LED_GPIO_NUM
      if (lampuSetelanBerubah) updateStatus("save", "0", true);
 #endif
      LOG_INF("%s LED available on pin %d", teksLampu, pinLampu);
    }
  } 
}

void setLamp(DevStatus s) {
  // kontrol status lampu
  if (pinLampu) {
    if (!inisialisasiLampu) setupLamp();
    if (inisialisasiLampu) updateStatusLed(s);
  }
}

void setLamp(uint8_t baruLampuTingkat) {
  // Atur kecerahan keseluruhan (perseptase skala)
  setLedBrightness((Brightness)baruLampuTingkat);
}

void twinkleLed(uint8_t ledPin, uint16_t jeda, uint8_t blinks) {
  // Lampu berkilat, untuk sejumlah kedipan, 
  //  dengan jeda yang diberikan dalam ms antara blinks
  bool ledKeadaan = true;
  for (int i=0; i<blinks*2; i++) {
    digitalWrite(ledPin, ledKeadaan);
    delay(jeda);
    ledKeadaan = !ledKeadaan;
  }
}

/****************** startup, kirim perangkat untuk tidur (cahaya atau dalam), start ulang ******************/

#include <esp_wifi.h>

void doRestart(const char* mulaiUlangTeks) {
  LOG_ALT("Controlled restart: %s", mulaiUlangTeks);
#ifdef ISCAM
  appShutdown();
#endif
#if INCLUDE_MQTT
  if (mqtt_Aktif) stopMqttClient();
#endif  
  resetCrashLoop();
  flush_log(true); // SD
  logFlush(500); // monitor
  delay(1000);
  ESP.restart();
}

static void sleepTimer(bool siklusAwal) {
  // pergi ke dalam tidur dalam untuk waktu didefinisikan
  // maksimum waktu tidur adalah c. 2 jam, sehingga beberapa siklus tidur dibutuhkan selama durasi yang panjang
  if (siklusAwal) tersisaJumlahDetik = lelapTidurPewaktu;
  if (tersisaJumlahDetik > 0) {
    uint32_t tidurSekarang = min(tersisaJumlahDetik, (uint32_t)3600); // gunakan 1 jam (3600 detik) sebagai durasi siklus tidur
    tersisaJumlahDetik -= tidurSekarang;
    esp_sleep_enable_timer_wakeup((uint64_t)tidurSekarang * 1000000ULL); // dalam detik mikro
    esp_deep_sleep_start();
  }
}

void goToSleep(bool lelapTidur) {
#if !CONFIG_IDF_TARGET_ESP32C3 && !CONFIG_IDF_TARGET_ESP32P4
  // jika tidur dalam, restart dengan reset
  // jika tidur ringan, restart dengan melanjutkan fungsi ini
  LOG_INF("Going into %s sleep", lelapTidur ? "deep" : "light");
  delay(100);
  if (lelapTidur) { 
    if (bangunPin >= 0) {
      // bangun pada pin rendah (0) atau tinggi (1)
      // perlu pin RTC dan dukungan pullup/down masukan
      // Tombol boot dapat digunakan sebagai peniti manual
      // Untuk menggunakan LDR atau TDR pada pin wake, hubungkan antara pin dan 3V3
      // menggunakan daya tarik internal resistor sebagai penembus tegangan
      // tetapi mungkin perlu menambahkan eksternal tarik ke bawah antara pin
      // dan GND untuk mengubah tingkat yang diperlukan untuk bangun
      pinMode(bangunPin, bangunTingkat == 0 ? INPUT_PULLUP : INPUT_PULLDOWN);
      esp_sleep_enable_ext0_wakeup((gpio_num_t)bangunPin, bangunTingkat);
      esp_deep_sleep_start();
    } else if (lelapTidurPewaktu) sleepTimer(true); // gunakan timer
    // tidak ada aksi jika tidak ada pin bangun atau timer
  } else {
    // tidur ringan
    esp_wifi_stop();
    // bangun pada pin yang dipilih
    if (bangunPin >= 0) gpio_wakeup_enable((gpio_num_t)bangunPin, bangunTingkat == 0 ? GPIO_INTR_LOW_LEVEL : GPIO_INTR_HIGH_LEVEL); 
    esp_light_sleep_start();
  }
  // tidur ringan restart di sini
  LOG_INF("Light sleep wakeup");
  if (jaringanMode != 1) esp_wifi_start();
#else
  LOG_WRN("This function not compatible with ESP32-C3");
#endif
}

static void statusCheckTask(void* parameter) {
  while (true) {
    // pemeriksaan status reguler
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    checkDataFiles(); // kembali sekaligus ketika dilakukan, retries unduhan gagal
    if (aplikasiPersiapanSelesai) doAppPing(waktuSinkron);
    checkScheduledRestart();
#if INCLUDE_MQTT
    if (mqtt_Aktif) startMqttClient();
#endif
  }
}

void runStatusCheck() {
  if (statusDataPeriksaPegangan) xTaskNotifyGive(statusDataPeriksaPegangan);
}

bool checkAppReady() {
  if (!DBG_ON) {
    esp_log_level_set("*", ESP_LOG_NONE); // suppress ESP_LOG_ERROR messages
    logReleaseEspLog();
  }
  // Aplikasi yang mengaturnya melalui appSetup() tetap mencoba secara berkala melalui doAppPing
  bool ok = !awalSistemKegagalan[0];
  if (ok) aplikasiPersiapanSelesai = true;
  if (!ok) LOG_WRN("%s", awalSistemKegagalan);
  ok ? setLamp(DevStatus::READY) : setLamp(DevStatus::FAILURE);
  return ok;
}

bool utilsStartup() {
  bool hasilOperasi = false;
  initBrownout();
  sleepTimer(false);
#if CONFIG_IDF_TARGET_ESP32S3 || CONFIG_IDF_TARGET_ESP32P4
  STACK_MEM = psramFound() ? MALLOC_CAP_SPIRAM : MALLOC_CAP_INTERNAL;
#else
  // ESP32 asli harus menggunakan internal memori untuk stacks
  STACK_MEM = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
#endif
  logSetup();
#ifdef NEED_PSRAM
  if (psramFound()) {
    if (ESP.getPsramSize() < MIN_PSRAM * ONEMEG) 
      snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "App needs at least %dMB PSRAM", MIN_PSRAM);
  } else snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Need PSRAM to be enabled");
  if (awalSistemKegagalan[0]) LOG_WRN("%s", awalSistemKegagalan);
#endif

  prepInternalTemp();
  if (tampunganJson == NULL) tampunganJson = psramFound() ? (char*)ps_malloc(JSON_BUFF_LEN) : (char*)malloc(JSON_BUFF_LEN);
  LOG_INF("Compiled with arduino-esp32 v%s", ESP_ARDUINO_VERSION_STR);
  // persiapkan penyimpanan
  hasilOperasi = startStorage();
  // Muat konfigurasi pengguna yang disimpan
  if (hasilOperasi) hasilOperasi = loadConfig();
  setupLamp();
  setLamp(DevStatus::STARTING);
#ifdef DEV_ONLY
  devSetup();
#endif
  if (statusDataPeriksaPegangan == NULL) {
    if (!strcmp(penyimpananJenis, "SD_MMC")) xTaskCreateWithCaps(&statusCheckTask, "statusCheckTask", STATUS_STACK_SIZE, NULL, STATUS_PRI, &statusDataPeriksaPegangan, STACK_MEM);
    else xTaskCreate(&statusCheckTask, "statusCheckTask", STATUS_STACK_SIZE, NULL, STATUS_PRI, &statusDataPeriksaPegangan); // tidak dapat menggunakan PSRAM sebagai konflik SPI dengan penyimpanan flash
  } 
  return hasilOperasi;
}

// menangkap perangkat lunak reset karena brownouts
//https://github.com/espressif/esp-idf/blob/master/components/esp_system/port/brownout.c

#if !CONFIG_IDF_TARGET_ESP32P4
#include "esp_private/system_internal.h"
#include "esp_private/rtc_ctrl.h"
#include "hal/brownout_ll.h"

#include "soc/rtc_periph.h"
#include "hal/brownout_hal.h"

#define BROWNOUT_DET_LVL 7

IRAM_ATTR static void notifyBrownout(void *argumen) {
  esp_cpu_stall(!xPortGetCoreID());  // Hentikan inti lainnya.
  esp_reset_reason_set_hint(ESP_RST_BROWNOUT);
  turunTeganganStatusData = 'B';
  esp_restart_noos(); // reboot kotor
}

static void initBrownout() {
  // Peringatan brownout hanya keluaran sekali untuk mencegah bootloop
  if (turunTeganganStatusData == 'R') LOG_WRN("Brownout warning previously notified");
  else if (turunTeganganStatusData == 'B') {
    LOG_WRN("Brownout occurred due to inadequate power supply");
    turunTeganganStatusData = 'R';
  } else {
    brownout_hal_config_t setelan = {
      .threshold = BROWNOUT_DET_LVL,
      .enabled = true,
      .reset_enabled = false,
      .flash_power_down = true,
      .rf_power_down = true,
    };
    brownout_hal_config(&setelan);
    brownout_ll_intr_clear();
    rtc_isr_register(notifyBrownout, NULL, RTC_CNTL_BROWN_OUT_INT_ENA_M, RTC_INTR_FLAG_IRAM);
    brownout_ll_intr_enable(true);
    turunTeganganStatusData = 0; 
  }
}
#else
static void initBrownout() {
  // ESP32-P4 memakai LP_ANA dan LP_SYS. Gunakan penanganan penurunan tegangan bawaan IDF.
  turunTeganganStatusData = 0;
}
#endif
