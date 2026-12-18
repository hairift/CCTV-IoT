/*
Konfigurasi disimpan di flash atau SD. Kata sandi disimpan di NVS.
loadConfig() membaca berkas ke dalam vektor lalu menerapkan nilainya.
statusHandler() mengirim status sebagai JSON ke peramban.
Perubahan dari peramban diterapkan melalui updateStatus() dan updateAppStatus().
saveConfigVect() menulis kembali vektor ke berkas.

Jenis kolom konfigurasi
A tombol aksi, B pilihan tunggal, C sakelar, D teks hanya baca,
L teks biner, N bilangan, R penggeser (R:min:maks:langkah),
S daftar pilihan (S:label1:label2), T teks yang dapat diubah,
X area teks yang tidak diperbarui oleh aplikasi.

s60sc 2022, 2024, 2026 dengan kontribusi PoloB12
*/

#include "appGlobals.h"
#include <charconv> // Urai bilangan dengan std::from_chars.

using Entry = std::vector<std::string>;
static std::vector<Entry> configs;
static Preferences prefs; 
static char idAplikasi[16];
static char variabel[FILE_NAME_LEN] = {0};
static char value[IN_FILE_NAME_LEN] = {0};
time_t epokKini = 0;

// vektor konfigurasi dibagikan oleh httpd (status JSON, simpan), statusCheckTask
// (kemajuan unduhan) dan tugas ping (IP eksternal). Pengurutan atau realokasi teks saat pembacaan
// dapat gagal. Mutex rekursif diperlukan saat buildJsonString() memanggil updateAppStatus() lalu updateConfigVect().
static SemaphoreHandle_t cfgMutex() {
  static SemaphoreHandle_t m = xSemaphoreCreateRecursiveMutex();
  return m;
}
struct CfgLock {
  CfgLock() { xSemaphoreTakeRecursive(cfgMutex(), portMAX_DELAY); }
  ~CfgLock() { xSemaphoreGiveRecursive(cfgMutex()); }
};

static inline bool isPassKey(const std::string& k) {
  return k.length() >= 5 && k.compare(k.length() - 5, 5, "_Pass") == 0;
}

/********************* fungsi Konfigurasi generik ****************************/

static bool getNextKeyVal() {
  // kembalikan kunci dan nilai berikutnya dari konfigurasi pada setiap panggilan dalam urutan kunci
  static int barisData = 0;
  if (barisData++ < configs.size()) {
    strncpy(variabel, configs[barisData - 1][0].c_str(), sizeof(variabel) - 1);
    strncpy(value, configs[barisData - 1][1].c_str(), sizeof(value) - 1); 
    return true;
  }
  // akhir dari vektor dicapai, reset
  barisData = 0;
  return false;
}

void showConfigVect() {
  for (const std::vector<std::string>& innerVector : configs) {
    // Cetak setiap elemen dari vektor dalam
    for (const std::string& element : innerVector) {
      LOG_RAW("%s,", element.c_str()); 
      delay(10);
    }
    logLine(); // Tambahkan baris baru setelah setiap vektor dalam
  }
}

void reloadConfigs() {
  while (getNextKeyVal()) updateStatus(variabel, value, false);
#if INCLUDE_MQTT
  if (mqtt_Aktif) {
    buildJsonString(1);
    mqttPublishPath("status", tampunganJson);
  }
#endif
}

static int getKeyPos(const std::string& thisKey) {
  // dapatkan lokasi dari kunci yang diberikan untuk mengambil elemen lain
  if (configs.empty()) return -1;
  auto kecil = std::lower_bound(configs.begin(), configs.end(), thisKey, [](
    const std::vector<std::string> &a, const std::string &b) { 
    return a[0] < b;}
  );
  int posisiKunci = std::distance(configs.begin(), kecil); 
  if (posisiKunci < configs.size() && thisKey == configs[posisiKunci][0]) return posisiKunci;
//  else LOG_VRB("Key %s not found", thisKey.c_str()); 
  return -1; // tidak ditemukan
}

bool updateConfigVect(const char* variabel, const char* value) {
  CfgLock lock;
  std::string thisKey(variabel);
  std::string thisVal(value);
  // Kata sandi hanya ada di NVS dan variabel terkait. Vektor yang dikirim oleh /status
  // memegang tanda bintang dari panjang yang sama - sandi Wi-Fi yang digunakan dalam respon /status
  if (isPassKey(thisKey)) thisVal.assign(thisVal.length(), '*');
  int posisiKunci = getKeyPos(thisKey);
  if (posisiKunci >= 0) {
    // nilai update kecuali hanya dibaca, eg tombol
    if (configs[posisiKunci][3] != "A") {
      if (psramFound()) heap_caps_malloc_extmem_enable(MIN_RAM); 
      configs[posisiKunci][1] = thisVal;
      if (psramFound()) heap_caps_malloc_extmem_enable(MAX_RAM);
    }
    return true;
  }
  return false; 
}

bool retrieveConfigVal(const char* variabel, char* value) {
  CfgLock lock;
  std::string thisKey(variabel);
  int posisiKunci = getKeyPos(thisKey);
  if (posisiKunci >= 0) {
    strcpy(value, configs[posisiKunci][1].c_str()); 
    return true;  
  } else {
    value[0] = 0; // string kosong
    LOG_WRN("Key %s not set", variabel);
  }
  return false; 
}

static bool loadVectItem(std::string_view kunciNilaiSingkatGrpKeteranganKolom) {
  // Kembali lebih awal bila masukan kosong untuk menghindari pemrosesan yang tidak perlu.
  if (kunciNilaiSingkatGrpKeteranganKolom.empty()) {
    return false;
  }

  constexpr size_t tokens = 5;
  std::array<std::string_view, tokens> views;
  
  size_t start = 0;
  size_t count = 0;
  
  // Urai token secara manual untuk menghindari alokasi heap oleh std::istringstream.
  for (size_t i = 0; i < kunciNilaiSingkatGrpKeteranganKolom.length() && count < tokens; ++i) {
    if (kunciNilaiSingkatGrpKeteranganKolom[i] == DELIM) {
      views[count++] = kunciNilaiSingkatGrpKeteranganKolom.substr(start, i - start);
      start = i + 1;
    }
  }
  
  // Tangkap token terakhir (kasus dengan lebih sedikit daripada 'token' delimiters).
  if (count < tokens) {
    views[count++] = kunciNilaiSingkatGrpKeteranganKolom.substr(start);
  }

  // Validate bahwa persis jumlah token yang diharapkan ditemukan.
  if (count != tokens) {
    LOG_ERR("Unable to parse config line, len %u", static_cast<unsigned int>(kunciNilaiSingkatGrpKeteranganKolom.length()));
    return false;
  }

  // Materialisasi tampilan ke string yang dimiliki untuk modifikasi dan penyimpanan.
  std::string t0(views[0]);
  std::string t1(views[1]);
  std::string t2(views[2]);
  std::string t3(views[3]);
  std::string t4(views[4]);

  // Hapus spasi dari tanda nilai bila tidak diijinkan.
  if (!ALLOW_SPACES) {
    t1.erase(std::remove(t1.begin(), t1.end(), ' '), t1.end());
  }

  // Hapus karakter CR yang tersisa di akhir label.
  if (!t4.empty() && t4.back() == '\r') {
    t4.pop_back();
  }

  // Maksimumkan batas kapasitas maksimum sebelum memasukkan untuk mencegah kelelahan tumpukan.
  if (configs.size() >= MAX_CONFIGS) {
    LOG_ERR("Config file entries: %u exceed max: %u", 
            static_cast<unsigned int>(configs.size() + 1), 
            static_cast<unsigned int>(MAX_CONFIGS));
    return false;
  }

  // Gunakan semantik untuk mentransfer kepemilikan dan menghindari salinan string berlebihan.
  configs.push_back({std::move(t0), std::move(t1), std::move(t2), std::move(t3), std::move(t4)});
  return true;
}

static void saveConfigVect();

static Entry splitRange(const char *b, const char *e) {
  Entry fields;
  const char *start = b;
  for (const char *p = b; p < e; ++p) {
    if (*p == DELIM) {
      fields.emplace_back(start, p);
      start = p + 1;
    }
  }
  fields.emplace_back(start, e);
  return fields;
}

static void stripWhitespace(std::string &s) {
  s.erase(std::remove_if(s.begin(), s.end(), [](unsigned char c) { return std::isspace(c); }), s.end());
}


static void mergeDefaultConfigs() {
  // bandingkan masukan yang ada dalam aplikasi bawaanConfig dengan vektor konfigurasi yang berisi konfigurasi.txt
  // masukan terbarukan yang sudah ada, tambahkan masukan baru, hapus masukan yang sudah usang
  CfgLock lock;
  if (psramFound()) heap_caps_malloc_extmem_enable(MIN_RAM);

  // Tandai entri lama yang sudah tidak digunakan.
  std::unordered_map<std::string, size_t> index;
  index.reserve(configs.size());
  for (size_t i = 0; i < configs.size(); ++i) index[configs[i][0]] = i;
  std::vector<bool> seen(configs.size(), false);

  const char *p = konfigurasiAplikasi;
  while (*p) {
    // membaca setiap baris aplikasi Config sebagai gilirannya
    const char *barisAkhir = p;
    while (*barisAkhir && *barisAkhir != '\n') ++barisAkhir;
    const char *b = p;
    const char *e = barisAkhir;
    while (b < e && std::isspace((unsigned char)*b)) ++b;
    while (e > b && std::isspace((unsigned char)*(e - 1))) --e;
    if (b < e) {
      // baris konfigurasiAplikasi yang valid
      Entry fields = splitRange(b, e);
      if (fields.size() >= 2) {
        auto it = index.find(fields[0]);
        if (it != index.end()) {
          // Kunci yang telah ada: menimpa semua ruas kecuali nilai yang ada
          Entry &lama = configs[it->second];
          if (lama.size() > 1 && !lama[1].empty()) fields[1] = std::move(lama[1]); // pertahankan nilai lama bila ada
          else if (!ALLOW_SPACES) stripWhitespace(fields[1]); // gunakan nilai baru jika tidak ada nilai lama didefinisikan
          lama = std::move(fields);
          seen[it->second] = true;
        } else {
          // Kunci baru - tambah
          if (!ALLOW_SPACES) stripWhitespace(fields[1]);
          std::string key = fields[0];            // salin sebelum pindah
          configs.push_back(std::move(fields));
          seen.push_back(true);
          index.emplace(std::move(key), configs.size() - 1);
        }
      }
    }
    p = *barisAkhir ? barisAkhir + 1 : barisAkhir;
  }

  // hapus entri yang sudah ditinggalkan
  size_t keluar = 0;
  for (size_t i = 0; i < configs.size(); ++i) {
    if (seen[i]) {
      if (keluar != i) configs[keluar] = std::move(configs[i]);
      ++keluar;
    }
  }
  configs.resize(keluar);
  configs.shrink_to_fit();

  // urutkan dan simpan vektor diperbarui ke berkas konfigurasi
  std::sort(configs.begin(), configs.end(), [] (
    const std::vector<std::string> &a, const std::vector<std::string> &b) {
    return a[0] < b[0];}
  );
  if (psramFound()) heap_caps_malloc_extmem_enable(MAX_RAM);
  saveConfigVect();
}

static void saveConfigVect() {
  CfgLock lock;
  File file = STORAGE.open(CONFIG_FILE_PATH, FILE_WRITE);
  char barisKonfigurasi[FILE_NAME_LEN + 101];
  int setelanHitung = 0;
  if (!file) LOG_WRN("Failed to save to configs file");
  else {
    sort(configs.begin(), configs.end());
    configs.erase(unique(configs.begin(), configs.end()), configs.end()); // hapus semua dups
    for (const auto& barisData: configs) {
      // berkas konfigurasi ulang dengan isi yang diperbarui
      if ((barisData[0].length() >= 5 && barisData[0].compare(barisData[0].length() - 5, 5, "_Pass") == 0))
        // ganti sandi dengan tanda bintang
        snprintf(barisKonfigurasi, FILE_NAME_LEN + 100, "%s%c%.*s%c%s%c%s%c%s\n", barisData[0].c_str(), DELIM, (int)barisData[1].length(), FILLSTAR, DELIM, barisData[2].c_str(), DELIM, barisData[3].c_str(), DELIM, barisData[4].c_str());
      else snprintf(barisKonfigurasi, FILE_NAME_LEN + 100, "%s%c%s%c%s%c%s%c%s\n", barisData[0].c_str(), DELIM, barisData[1].c_str(), DELIM, barisData[2].c_str(), DELIM, barisData[3].c_str(), DELIM, barisData[4].c_str());
      file.write((uint8_t*)barisKonfigurasi, strlen(barisKonfigurasi));
      setelanHitung++;
    }
    LOG_ALT("Config file saved %d entries", setelanHitung);
  }
  file.close();
}

static bool loadConfigVect() {
  // paksa vektor konfigurasi ke psram jika tersedia
  if (psramFound()) heap_caps_malloc_extmem_enable(MIN_RAM); 
  configs.reserve(MAX_CONFIGS);
  // ekstrak setiap baris konfigurasi dari berkas
  File file = STORAGE.open(CONFIG_FILE_PATH, FILE_READ);
  bool hasilOperasi = true;
  while (file.available()) {
    String konfigurasiBarisTeks = file.readStringUntil('\n');
    if (konfigurasiBarisTeks.length()) hasilOperasi = loadVectItem(konfigurasiBarisTeks.c_str());
    if (!hasilOperasi) break;
  } 
  // urutkan vektor per kunci (elemen 0 dalam baris)
  std::sort(configs.begin(), configs.end(), [] (
    const std::vector<std::string> &a, const std::vector<std::string> &b) {
    return a[0] < b[0];}
  );
  // kembalikan malloc ke default 
  if (psramFound()) heap_caps_malloc_extmem_enable(MAX_RAM);
  file.close();
  return true;
}

static bool savePrefs(bool retain = true) {
  // gunakan preferensi untuk kata sandi
  if (!prefs.begin(APP_NAME, false)) {  
    LOG_WRN("Failed to save preferences");
    return false;
  }
  if (!retain) { 
    prefs.clear(); 
    LOG_INF("Cleared preferences");
    return true;
  }
  prefs.putString("ST_SSID", ST_SSID);
  prefs.putString("ST_Pass", ST_Pass);
  prefs.putString("AP_Pass", AP_Pass); 
  prefs.putString("Auth_Pass", Auth_Pass); 
#if INCLUDE_FTP_HFS
  prefs.putString("FS_Pass", FS_Pass);
#endif
#if INCLUDE_SMTP
  prefs.putString("SMTP_Pass", SMTP_Pass);
#endif
#if INCLUDE_MQTT
  prefs.putString("mqtt_user_Pass", mqtt_Pengguna_Sandi);
#endif
#if INCLUDE_RTSP
  prefs.putString("RTSP_Pass", RTSP_Pass);
#endif
  prefs.end();
  LOG_INF("Saved preferences");
  return true;
}

static bool loadPrefs() {
  // gunakan preferensi untuk kata sandi
  if (!prefs.begin(APP_NAME, false)) {  
    savePrefs(); // jika prefs belum ada
    return false;
  }
  if (!strlen(ST_SSID)) {
     // panggilan pertama hanya setelah instal
    prefs.getString("ST_SSID", ST_SSID, MAX_PWD_LEN); // maksimum 15 karakter
    updateConfigVect("ST_SSID", ST_SSID);
  } 

  prefs.getString("ST_Pass", ST_Pass, MAX_PWD_LEN);
  updateConfigVect("ST_Pass", ST_Pass); // bertopeng tersimpan (lihat updateConfigVect)
  prefs.getString("AP_Pass", AP_Pass, MAX_PWD_LEN);
  prefs.getString("Auth_Pass", Auth_Pass, MAX_PWD_LEN); 
#if INCLUDE_FTP_HFS
  prefs.getString("FS_Pass", FS_Pass, MAX_PWD_LEN);
#endif
#if INCLUDE_SMTP
  prefs.getString("SMTP_Pass", SMTP_Pass, MAX_PWD_LEN);
#endif
#if INCLUDE_MQTT
  prefs.getString("mqtt_user_Pass", mqtt_Pengguna_Sandi, MAX_PWD_LEN);
#endif
#if INCLUDE_RTSP
  prefs.getString("RTSP_Pass", RTSP_Pass, MAX_PWD_LEN);
#endif
  prefs.end();
  return true;
}

// Tambahkan fungsi MurmurHash3 kompilasi untuk pergantian string aman.
static constexpr uint32_t murmur3_scramble(uint32_t k) {
    k *= 0xcc9e2d51u;
    k = (k << 15u) | (k >> 17u);
    k *= 0x1b873593u;
    return k;
}

static constexpr uint32_t murmur3_32(const char* str) {
    uint32_t h = 0x9747b28cu; // Biji standar
    uint32_t k = 0u;
    uint32_t len = 0u;
    
    // Hitung panjang string pada waktu kompilasi.
    while (str[len] != '\0') {
        len++;
    }

    uint32_t i = 0u;
    // Proses 4-byte blok.
    for (; i + 4u <= len; i += 4u) {
        k = (uint32_t)str[i] | ((uint32_t)str[i + 1u] << 8u) | 
            ((uint32_t)str[i + 2u] << 16u) | ((uint32_t)str[i + 3u] << 24u);
        h ^= murmur3_scramble(k);
        h = (h << 13u) | (h >> 19u);
        h = h * 5u + 0xe6546b64u;
    }

    // Proses sisa byte.
    k = 0u;
    uint32_t sisa = len & 3u;
    if (sisa >= 3u) k ^= (uint32_t)str[i + 2u] << 16u;
    if (sisa >= 2u) k ^= (uint32_t)str[i + 1u] << 8u;
    if (sisa >= 1u) {
        k ^= (uint32_t)str[i];
        k = murmur3_scramble(k);
        h ^= k;
    }

    // Nilai hash akhir campuran.
    h ^= len;
    h ^= h >> 16u;
    h *= 0x85ebca6bu;
    h ^= h >> 13u;
    h *= 0xc2b2ae35u;
    h ^= h >> 16u;

    return h;
}

void updateStatus(const char* variabel, const char* _value, bool dariPengguna) {
  // Dipanggil oleh controlHandler() saat pengguna mengubah pengaturan di peramban
  // atau oleh loadConfig() untuk menerapkan preferensi tersimpan
  
  // Pemrograman defensif: mencegah dereferensi penunjuk kosong
  if (variabel == nullptr || _value == nullptr) {
    return;
  }

  bool hasilOperasi = true;
  char value[IN_FILE_NAME_LEN];
  strncpy(value, _value, sizeof(value));
  value[sizeof(value) - 1] = '\0'; // DEFECT FIX: Pastikan null-terminasi

#if INCLUDE_MQTT
  if (mqtt_Aktif) {
    // +2 untuk '=' dan terminator null, mencegah potensi diam terpotong
    char tampungan[(IN_FILE_NAME_LEN * 2) + 2];
    snprintf(tampungan, sizeof(tampungan), "%s=%s", variabel, value);
    mqttPublishPath("state", tampungan);
  }
#endif

  int bulatNilaiSingkat = 0;
  const char* start = value;
  
  // Urai bilangan dengan std::from_chars.
  // Ini berhenti pada karakter pertama yang tidak valid atau akhir dari penyangga.
  std::from_chars(start, value + sizeof(value), bulatNilaiSingkat);

  // Hash waktu jalan dari nama variabel menentukan aksi.
  // Fungsi constexpr murmur3_32 menghitung nilai setiap cabang saat kompilasi.
  switch (murmur3_32(variabel)) {
    case murmur3_32("hostName"):
      strncpy(namaHost, value, MAX_HOST_LEN - 1);
      namaHost[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("ST_SSID"):
      strncpy(ST_SSID, value, MAX_HOST_LEN - 1);
      ST_SSID[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("ST_Pass"):
      if (value[0] != '*') {
        strncpy(ST_Pass, value, MAX_PWD_LEN - 1);
        ST_Pass[MAX_PWD_LEN - 1] = '\0';
      }
      break;
    case murmur3_32("ST_ip"):
      strncpy(ST_ip, value, MAX_IP_LEN - 1);
      ST_ip[MAX_IP_LEN - 1] = '\0';
      break;
    case murmur3_32("ST_gw"):
      strncpy(ST_gw, value, MAX_IP_LEN - 1);
      ST_gw[MAX_IP_LEN - 1] = '\0';
      break;
    case murmur3_32("ST_sn"):
      strncpy(ST_sn, value, MAX_IP_LEN - 1);
      ST_sn[MAX_IP_LEN - 1] = '\0';
      break;
    case murmur3_32("ST_ns1"):
      strncpy(ST_ns1, value, MAX_IP_LEN - 1);
      ST_ns1[MAX_IP_LEN - 1] = '\0';
      break;
    case murmur3_32("ST_ns2"):
      strncpy(ST_ns2, value, MAX_IP_LEN - 1);
      ST_ns2[MAX_IP_LEN - 1] = '\0';
      break;
    case murmur3_32("Auth_Name"):
      strncpy(Auth_Name, value, MAX_HOST_LEN - 1);
      Auth_Name[MAX_HOST_LEN - 1] = '\0';
      updateAuthCache(); // Segera perbarui kredensial cache
      break;
    case murmur3_32("Auth_Pass"):
      if (value[0] != '*') {
        strncpy(Auth_Pass, value, MAX_PWD_LEN - 1);
        Auth_Pass[MAX_PWD_LEN - 1] = '\0';
        updateAuthCache(); // Segera perbarui kredensial cache
      }
      break;
    case murmur3_32("AP_ip"):
      strncpy(AP_ip, value, MAX_IP_LEN - 1);
      AP_ip[MAX_IP_LEN - 1] = '\0';
      break;
    case murmur3_32("AP_gw"):
      strncpy(AP_gw, value, MAX_IP_LEN - 1);
      AP_gw[MAX_IP_LEN - 1] = '\0';
      break;
    case murmur3_32("AP_sn"):
      strncpy(AP_sn, value, MAX_IP_LEN - 1);
      AP_sn[MAX_IP_LEN - 1] = '\0';
      break;
    case murmur3_32("AP_SSID"):
      strncpy(AP_SSID, value, MAX_HOST_LEN - 1);
      AP_SSID[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("AP_Pass"):
      if (value[0] != '*') {
        strncpy(AP_Pass, value, MAX_PWD_LEN - 1);
        AP_Pass[MAX_PWD_LEN - 1] = '\0';
      }
      break;
    case murmur3_32("allowAP"):
      izinkanAP = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("useHttps"):
      gunakanHttps = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("useSecure"):
      gunakanAman = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("doGetExtIP"):
      jalankanAmbilLuarIP = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("netMode"):
      jaringanMode = bulatNilaiSingkat;
      break;
    case murmur3_32("ethCS"):
      ethCS = bulatNilaiSingkat;
      break;
    case murmur3_32("ethInt"):
      ethBulat = bulatNilaiSingkat;
      break;
    case murmur3_32("ethRst"):
      ethRst = bulatNilaiSingkat;
      break;
    case murmur3_32("ethSclk"):
      ethSclk = bulatNilaiSingkat;
      break;
    case murmur3_32("ethMiso"):
      ethMiso = bulatNilaiSingkat;
      break;
    case murmur3_32("ethMosi"):
      ethMosi = bulatNilaiSingkat;
      break;
    case murmur3_32("extIP"):
      strncpy(luarIP, value, MAX_IP_LEN - 1);
      luarIP[MAX_IP_LEN - 1] = '\0';
      break;

#if INCLUDE_TGRAM
    case murmur3_32("tgramUse"):
      tgramGunakan = (bulatNilaiSingkat != 0);
      if (tgramGunakan) {
#if INCLUDE_SMTP
        smtpGunakan = false;
#endif
        updateConfigVect("smtpUse", "0");
      }
      break;
    case murmur3_32("tgramToken"):
      strncpy(tgramToken, value, MAX_PWD_LEN - 1);
      tgramToken[MAX_PWD_LEN - 1] = '\0';
      break;
    case murmur3_32("tgramChatId"):
      strncpy(tgramChatId, value, MAX_IP_LEN - 1);
      tgramChatId[MAX_IP_LEN - 1] = '\0';
      break;
#endif

#if INCLUDE_FTP_HFS
    case murmur3_32("fsServer"):
      strncpy(fsPeladen, value, MAX_HOST_LEN - 1);
      fsPeladen[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("fsPort"):
      fsPort = bulatNilaiSingkat;
      break;
    case murmur3_32("ftpUser"):
      strncpy(ftpPengguna, value, MAX_HOST_LEN - 1);
      ftpPengguna[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("FS_Pass"):
      if (value[0] != '*') {
        strncpy(FS_Pass, value, MAX_PWD_LEN - 1);
        FS_Pass[MAX_PWD_LEN - 1] = '\0';
      }
      break;
    case murmur3_32("fsWd"):
      strncpy(fsWd, value, FILE_NAME_LEN - 1);
      fsWd[FILE_NAME_LEN - 1] = '\0';
      break;
    case murmur3_32("fsUse"):
      fsGunakan = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("autoUpload"):
      otomatisUnggah = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("deleteAfter"):
      hapusSetelah = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("useFtps"):
      gunakanFtps = (bulatNilaiSingkat != 0);
      break;
#endif

#if INCLUDE_SMTP
    case murmur3_32("smtpUse"):
      smtpGunakan = (bulatNilaiSingkat != 0);
      if (smtpGunakan) {
#if INCLUDE_TGRAM
        tgramGunakan = false;
#endif
        updateConfigVect("tgramUse", "0");
      }
      break;
    case murmur3_32("smtp_login"):
      strncpy(smtp_login, value, MAX_HOST_LEN - 1);
      smtp_login[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("smtp_server"):
      strncpy(smtp_Peladen, value, MAX_HOST_LEN - 1);
      smtp_Peladen[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("smtp_email"):
      strncpy(smtp_Surel, value, MAX_HOST_LEN - 1);
      smtp_Surel[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("SMTP_Pass"):
      if (value[0] != '*') {
        strncpy(SMTP_Pass, value, MAX_PWD_LEN - 1);
        SMTP_Pass[MAX_PWD_LEN - 1] = '\0';
      }
      break;
    case murmur3_32("smtp_port"):
      smtp_port = bulatNilaiSingkat;
      break;
    case murmur3_32("smtpMaxEmails"):
      maksimumPeringatan = bulatNilaiSingkat;
      break;
#endif

#if INCLUDE_MQTT
    case murmur3_32("mqtt_active"):
      mqtt_Aktif = (bulatNilaiSingkat != 0);
      if (!mqtt_Aktif) {
        stopMqttClient();
      }
      break;
    case murmur3_32("mqtt_broker"):
      strncpy(mqtt_Perantara, value, MAX_HOST_LEN - 1);
      mqtt_Perantara[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("mqtt_port"):
      // Kode asli kurang dijamin akan gagal.
      strncpy(mqtt_port, value, 5);
      mqtt_port[4] = '\0'; 
      break;
    case murmur3_32("mqtt_user"):
      strncpy(mqtt_Pengguna, value, MAX_HOST_LEN - 1);
      mqtt_Pengguna[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("mqtt_user_Pass"):
      if (value[0] != '*') {
        strncpy(mqtt_Pengguna_Sandi, value, MAX_PWD_LEN - 1);
        mqtt_Pengguna_Sandi[MAX_PWD_LEN - 1] = '\0';
      }
      break;
    case murmur3_32("mqtt_topic_prefix"):
      strncpy(mqtt_Topik_Awalan, value, (FILE_NAME_LEN / 2) - 1);
      mqtt_Topik_Awalan[(FILE_NAME_LEN / 2) - 1] = '\0';
      break;
#endif

#if INCLUDE_RTSP
    case murmur3_32("RTSP_Name"):
      strncpy(RTSP_Name, value, MAX_HOST_LEN - 1);
      RTSP_Name[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("RTSP_Pass"):
      if (value[0] != '*') {
        strncpy(RTSP_Pass, value, MAX_PWD_LEN - 1);
        RTSP_Pass[MAX_PWD_LEN - 1] = '\0';
      }
      break;
    case murmur3_32("rtsp00Video"):
      rtspVideo = gambarSiaran = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("rtsp01Audio"):
      audioRtsp = suaraSiaran = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("rtsp02Subtitles"):
      takarirRtsp = srtSiaran = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("rtsp03Port"):
      rtspPort = bulatNilaiSingkat;
      break;
    case murmur3_32("rtsp04VideoPort"):
      rtpVideoPort = bulatNilaiSingkat;
      break;
    case murmur3_32("rtsp05AudioPort"):
      rtpAudioPort = bulatNilaiSingkat;
      break;
    case murmur3_32("rtsp06SubtitlesPort"):
      rtpSubtitlesPort = bulatNilaiSingkat;
      break;
    case murmur3_32("rtsp07Ip"):
      strncpy(RTP_ip, value, MAX_IP_LEN - 1);
      RTP_ip[MAX_IP_LEN - 1] = '\0';
      break;
    case murmur3_32("rtsp08MaxC"):
      rtspMaksimumKlienTotal = bulatNilaiSingkat;
      break;
    case murmur3_32("rtsp09TTL"):
      rtpTTL = bulatNilaiSingkat;
      break;
#endif

    // Pengaturan lain
    case murmur3_32("clockUTC"):
      syncToBrowser((uint32_t)bulatNilaiSingkat);
      break;
    case murmur3_32("timezone"):
      strncpy(timezone, value, FILE_NAME_LEN - 1);
      timezone[FILE_NAME_LEN - 1] = '\0';
      break;
    case murmur3_32("ntpServer"):
      strncpy(ntpPeladen, value, FILE_NAME_LEN - 1);
      ntpPeladen[FILE_NAME_LEN - 1] = '\0';
      break;
    case murmur3_32("alarmHour"):
      jamAlarm = (uint8_t)bulatNilaiSingkat;
      break;
    case murmur3_32("sdMinCardFreeSpace"):
      sdMinimumKartuBebasRuang = bulatNilaiSingkat;
      break;
    case murmur3_32("sdFreeSpaceMode"):
      sdBebasRuangMode = bulatNilaiSingkat;
      break;
    case murmur3_32("responseTimeoutSecs"):
      responsBatasWaktuDetik = bulatNilaiSingkat;
      break;
    case murmur3_32("wifiTimeoutSecs"):
      wifiBatasWaktuDetik = bulatNilaiSingkat;
      break;
    case murmur3_32("wifiPower"):
      dayaWifi = (bool)bulatNilaiSingkat;
      break;
    case murmur3_32("usePing"):
      gunakanPing = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("dbgVerbose"):
      dbgVerbose = (bulatNilaiSingkat != 0);
      Serial.setDebugOutput(dbgVerbose);
      break;
    case murmur3_32("logType"):
      jenisLog = bulatNilaiSingkat;
      remote_log_init();
      break;
    case murmur3_32("sdLog"):
      sdLog = (bulatNilaiSingkat != 0);
      remote_log_init();
      break;
    case murmur3_32("refreshVal"):
      segarkanNilaiSingkat = bulatNilaiSingkat;
      break;
    case murmur3_32("formatIfMountFailed"):
      formatIfKaitkanGagal = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("resetLog"):
      reset_log();
      break;
    case murmur3_32("clear"):
      savePrefs(false); // /kontrol?jelas=1
      break;
    case murmur3_32("deldata"):
      if (bulatNilaiSingkat != 0) {
        deleteFolderOrFile(DATA_DIR); // seluruh folder
      } else {
        // berkas yang ditentukan secara manual, eg kontrol?deldata=favicon.ico
        char delBerkas[FILE_NAME_LEN];
        int dlen = snprintf(delBerkas, FILE_NAME_LEN, "%s/%s", DATA_DIR, value);
        // DEFECT FIX: snprintf mengembalikan panjang dari termasuk null terminator. 
        // Jika panjang mencapai FILE_NAME_LEN, teks terpotong tanpa penutup NUL.
        if (dlen >= FILE_NAME_LEN) {
          LOG_WRN("File name %s too long", value);
        } else {
          deleteFolderOrFile(delBerkas);
        }
      }
      // Perilaku asli yang dijaga: dijalankan ulang terjadi tanpa peduli peringatan potong
      doRestart("user requested restart after data deletion");
      break;
    case murmur3_32("showsys"):
      showSys();
      break;
    case murmur3_32("save"):
      if (bulatNilaiSingkat != 0) {
        savePrefs();
      }
      saveConfigVect();
      break;

    default:
      hasilOperasi = updateAppStatus(variabel, value, dariPengguna);
      if (!hasilOperasi) {
        if (dariPengguna) {
          updateConfigVect(variabel, value); // dalam nilai case sebelumnya diset dalam kondisi kompilasi berbeda
          LOG_WRN("Unable to use %s as required cpp file not included", variabel);
        } else {
          LOG_VRB("Unrecognised config: %s", variabel);
        }
      }
      break;
  }

  if (hasilOperasi) {
    updateConfigVect(variabel, value);
  }
}

// JSON dibangun dengan batas dan melarikan diri. Pelari tak terbatas dari ~60 pengguna yang diberikan
// nilai (dan kutipan di dalamnya) dapat menyerbu 4 penyangga KB atau menghasilkan JSON yang tidak valid.
static char* jsonEsc(char* p, char* end, const char* s) {
  while (*s && p < end - 6) {
    unsigned char c = (unsigned char)*s++;
    if (c == '"' || c == '\\') { *p++ = '\\'; *p++ = (char)c; }
    else if (c < 0x20) p += snprintf(p, end - p, "\\u%04x", c);
    else *p++ = (char)c;
  }
  return p;
}

static char* jsonFmt(char* p, char* end, const char* fmt, ...) {
  if (p >= end) return end;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(p, end - p, fmt, ap);
  va_end(ap);
  if (n < 0) return p;
  return (n >= end - p) ? end : p + n;
}

static char* jsonPair(char* p, char* end, const char* key, const char* nilaiSingkat) {
  p = jsonFmt(p, end, "\"%s\":\"", key);
  p = jsonEsc(p, end, nilaiSingkat);
  return jsonFmt(p, end, "\",");
}

void buildJsonString(uint8_t filter) {
  // statusHandler() meminta status terkini dalam bentuk JSON untuk peramban
  CfgLock lock;
  char* p = tampunganJson;
  char* end = tampunganJson + JSON_BUFF_LEN - 2; // Sisakan ruang bagi kurung kurawal penutup dan NUL
  *p++ = '{';
  if (filter < 2) {
    // buat string json untuk penyegaran halaman utama
    p = buildAppJsonString((bool)filter);
    p = jsonFmt(p, end, "\"cfgGroup\":\"-1\",");
    // kaki umum
    epokKini = getEpoch();
    p = jsonFmt(p, end, "\"clockUTC\":\"%lu\",", (uint32_t)epokKini);
    char waktuTampungan[20];
    strftime(waktuTampungan, 20, "%Y-%m-%d %H:%M:%S", localtime(&epokKini));
    p = jsonFmt(p, end, "\"clock\":\"%s\",", waktuTampungan);
    formatElapsedTime(waktuTampungan, millis()); // rolls over setelah 49,7 hari karena uint32 maksimal
    p = jsonFmt(p, end, "\"up_time\":\"%s\",", waktuTampungan);
    p = jsonFmt(p, end, "\"free_heap\":\"%s\",", fmtSize(ESP.getFreeHeap()));
    p = jsonFmt(p, end, "\"wifi_rssi\":\"%i dBm\",", netRSSI() );
    if (!filter) {
      // populasi bagian pertama dari string json dari konfigurasi vect
      for (const auto& barisData : configs)
        if (!isPassKey(barisData[0])) p = jsonPair(p, end, barisData[0].c_str(), barisData[1].c_str());
      p = jsonFmt(p, end, "\"logType\":\"%d\",", jenisLog);
      // sandi tersimpan dalam prefs pada NVS
      p = jsonFmt(p, end, "\"ST_Pass\":\"%.*s\",", strlen(ST_Pass), FILLSTAR);
      p = jsonFmt(p, end, "\"AP_Pass\":\"%.*s\",", strlen(AP_Pass), FILLSTAR);
      p = jsonFmt(p, end, "\"Auth_Pass\":\"%.*s\",", strlen(Auth_Pass), FILLSTAR);
#if INCLUDE_FTP_HFS
      p = jsonFmt(p, end, "\"FS_Pass\":\"%.*s\",", strlen(FS_Pass), FILLSTAR);
#endif
#if INCLUDE_SMTP
      p = jsonFmt(p, end, "\"SMTP_Pass\":\"%.*s\",", strlen(SMTP_Pass), FILLSTAR);
#endif
#if INCLUDE_MQTT
      p = jsonFmt(p, end, "\"mqtt_user_Pass\":\"%.*s\",", strlen(mqtt_Pengguna_Sandi), FILLSTAR);
#endif
#if INCLUDE_RTSP
      p = jsonFmt(p, end, "\"RTSP_Pass\":\"%.*s\",", strlen(RTSP_Pass), FILLSTAR);
#endif
      // konstanta sesi
      p = jsonFmt(p, end, "\"fw_version\":\"%s\",", APP_VER);
      p = jsonFmt(p, end, "\"macAddressEfuse\":\"%012llX\",", ESP.getEfuseMac() );
      p = jsonFmt(p, end, "\"macAddressWiFi\":\"%s\",", netMacAddress() );
      p = jsonFmt(p, end, "\"extIP\":\"%s\",", luarIP);
      p = jsonFmt(p, end, "\"httpPort\":\"%u\",", HTTP_PORT);
      p = jsonFmt(p, end, "\"httpsPort\":\"%u\",", HTTPS_PORT);
      p = jsonFmt(p, end, "\"ip\":\"%s\",", formatIPstr());
    }
  } else {
    // bangun string json untuk grup konfigurasi yang diminta
    updateAppStatus("custom", "");
    uint8_t setelanKelompok = filter - 10; // nomor filter panjang dari string query url, jumlah grup konfigurasi adalah panjang string - 10
    p = jsonFmt(p, end, "\"cfgGroup\":\"%u\",", setelanKelompok);
    for (const auto& barisData : configs) {
      if (atoi(barisData[2].c_str()) == setelanKelompok) {
        // untuk setiap item konfigurasi, daftar - kunci:nilai, kunci:label teks, kunci;tipe identifier
        std::string nilaiSingkat = isPassKey(barisData[0]) ? std::string(barisData[1].length(), '*') : barisData[1];
        p = jsonPair(p, end, barisData[0].c_str(), nilaiSingkat.c_str());
        p = jsonFmt(p, end, "\"lab%s\":\"", barisData[0].c_str());
        p = jsonEsc(p, end, barisData[4].c_str());
        p = jsonFmt(p, end, "\",\"typ%s\":\"", barisData[0].c_str());
        p = jsonEsc(p, end, barisData[3].c_str());
        p = jsonFmt(p, end, "\",");
      }
    }
  }
  if (p >= end) LOG_ERR("jsonBuff full, status truncated");
  if (p > tampunganJson + 1 && *(p - 1) == ',') p--; // overwrite final koma
  *p++ = '}';
  *p = 0;
}

void initStatus(int setelanKelompok, int tundaNilaiSingkat) {
  // update status aplikasi untuk grup konfigurasi yang diberikan
  for (const auto& barisData : configs) {
    if (atoi(barisData[2].c_str()) == setelanKelompok) updateAppStatus(barisData[0].c_str(), barisData[1].c_str());
    delay(tundaNilaiSingkat);
  }
}

static bool generatedDefaults() {
  // tambah daerah yang dihasilkan tidak dalam konfigurasiAplikasi
  File file = STORAGE.open(CONFIG_FILE_PATH, FILE_APPEND);
  if (file) {
    sprintf(namaHost, "%s_%012llX", APP_NAME, ESP.getEfuseMac());
    char setelan[100];
    sprintf(setelan, "appId~%s~99~T~na\n", APP_NAME);
    file.write((uint8_t*)setelan, strlen(setelan));
    sprintf(setelan, "hostName~%s~%d~T~Device host name\n", namaHost, HOSTNAME_GRP);
    file.write((uint8_t*)setelan, strlen(setelan));
    sprintf(setelan, "AP_SSID~%s~0~T~AP SSID name\n", namaHost);
    file.write((uint8_t*)setelan, strlen(setelan));
    sprintf(setelan, "cfgVer~%u~99~T~na\n", CFG_VER);
    file.write((uint8_t*)setelan, strlen(setelan));
    file.close();
    return true;
  } else LOG_WRN("Failed to update file %s", CONFIG_FILE_PATH);
  return false;
}

static bool checkConfigFile() {
  // ada berkas konfigurasi cek
  File file;
  if (!STORAGE.exists(CONFIG_FILE_PATH)) {
    // Buat berkas baru dari konfigurasi bawaan aplikasi
    file = STORAGE.open(CONFIG_FILE_PATH, FILE_WRITE);
    if (file) {
      // terapkan awal baku
      uint8_t* p = (uint8_t*)konfigurasiAplikasi;
      int setelanPanjang = strlen(konfigurasiAplikasi);
      while (setelanPanjang > 0) {
        int keTulis = min(512, setelanPanjang);
        file.write(p, keTulis);
        p += keTulis;
        setelanPanjang -= keTulis;
      }
      file.close();
      // tambahkan data yang dihasilkan
      if (generatedDefaults()) {
        LOG_INF("Created %s from local store", CONFIG_FILE_PATH);
        return true;
      } 
    }
    LOG_WRN("Failed to create file %s", CONFIG_FILE_PATH);
    return false;
  }

  // berkas ada, periksa bila valid
  bool baikBerkas = true;
  file = STORAGE.open(CONFIG_FILE_PATH, FILE_READ);
  if (!file || !file.size()) {
    LOG_WRN("Failed to load file %s", CONFIG_FILE_PATH);
    baikBerkas = false;
  } else {
    // periksa isi berkas yang valid
    loadConfigVect();
    delay(100);
    retrieveConfigVal("appId", idAplikasi);

    if (strcmp(idAplikasi, APP_NAME)) {
      // Bersihkan penyimpanan bila berkas konfigurasi bagi aplikasi lain
      LOG_WRN("Delete invalid %s, expected %s, got %s", CONFIG_FILE_PATH, APP_NAME, idAplikasi);
      savePrefs(false);
      baikBerkas = false;
    }
    if (baikBerkas) {
      if (!retrieveConfigVal("cfgVer", idAplikasi)) {
        baikBerkas = false; // berkas konfigurasi usang
        LOG_WRN("Delete obsolete %s", CONFIG_FILE_PATH);
      } else if (atoi(idAplikasi) != CFG_VER) {
        // Berkas konfigurasi usang, perbarui
        mergeDefaultConfigs();
        saveConfigVect();
        generatedDefaults();
        LOG_INF("Updated old %s", CONFIG_FILE_PATH);
      }
    }
    configs.clear();
  }
  file.close();
  if (!baikBerkas) {
#ifdef IS_ADBLOCKER
    // jaga daftar custom block/allow pengguna tetap berada di konfigurasi ulang
    if (STORAGE.exists(CUSTOM_FILE_PATH)) STORAGE.rename(CUSTOM_FILE_PATH, CUSTOM_FILE_NAME);
#endif
    deleteFolderOrFile(DATA_DIR);
    STORAGE.mkdir(DATA_DIR);
#ifdef IS_ADBLOCKER
    if (STORAGE.exists(CUSTOM_FILE_NAME)) {
      STORAGE.rename(CUSTOM_FILE_NAME, CUSTOM_FILE_PATH);
      LOG_INF("Kept %s across config reset", CUSTOM_FILE_PATH);
    }
#endif
  }
  return baikBerkas;
}

bool loadConfig() {
  // dipanggil pada startup
  LOG_INF("Load config");
  bool hasilOperasi = checkConfigFile();
  if (!hasilOperasi) hasilOperasi = checkConfigFile(); // ke recreate berkas jika dihapus pada panggilan pertama
  if (hasilOperasi) {
    loadConfigVect();
    //showConfigVect();
    loadPrefs(); // overwrites masukan apapun yang berhubungan dalam konfigurasi
    // variabel load dari vektor konfigurasi tersimpan
    reloadConfigs();
#if INCLUDE_CERTS
    loadCerts();
#else
    if (gunakanHttps) {
      LOG_WRN("Need to compile with INCLUDE_CERTS true to use HTTPS");
      gunakanHttps = false;
    }
#endif
    debugMemory("loadConfig");
    return true;
  }
  // tidak ada berkas konfigurasi
  snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "No file: %s", CONFIG_FILE_PATH);
  return false;
}
