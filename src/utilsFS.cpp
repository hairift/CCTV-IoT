// Tujuan umum kartu SD dan utilitas penyimpanan flash
//
// Kartu dapat diakses menggunakan 1 data bit atau 4 bit data (jika diijinkan oleh papan)
// 4 bagian data berpotensi lebih cepat pada ESP32S3 (digantung pada spesifikasi kartu) 
// tapi membutuhkan 3 peniti tambahan
/* The following #defines must be declared under the relevant camera entry in camera_pins.h
   1 bit 4 bit        
   SD_MMC_CMD  SD_MMC_CMD  
   SD_MMC_CLK  SD_MMC_CLK   
   SD_MMC_D0   SD_MMC_D0    
               SD_MMC_D1     
               SD_MMC_D2    
               SD_MMC_D3    
*/
// s60sc 2021, 2022, 2025

#include "appGlobals.h"
#include "ff.h"
#include "vfs_fat_internal.h"

// Pilih sistem berkas melalui makro STORAGE
// - SD_MMC, LittleFS,FFFat,SpiffS

// Pengaturan penyimpanan
int sdMinimumKartuBebasRuang = 100; // Jumlah minimum kartu gratis Megabytes sebelum aksi SdFreeSpaceMode diaktifkan
int sdBebasRuangMode = 1; // 0 - Tidak Ada Cek, 1 - Hapus dir tertua, 2 - Unggah dir lama ke FTP/HFS dan kemudian hapus di SD 
bool formatIfKaitkanGagal = true; // Format otomatis sistem berkas bila kait gagal. Tata ke false untuk tidak format otomatis.
static bool gunakan1BitMode = true;
#if (!CONFIG_IDF_TARGET_ESP32C3 && !CONFIG_IDF_TARGET_ESP32S2)
static int sdmmcFrekuensi = BOARD_MAX_SDMMC_FREQ; // kecepatan SD_MMC baku spesifik papan
#endif

enum fsInd {SDMMC, LITTLEFS, SPIFFSS, FATFSS, TBD};
static fsInd iniFS = TBD; 
static const char* fsJenisTotal[] = {"SD_MMC", "LittleFS", "SPIFFS", "FatFS", "TBD"};
static const char* fsPaths[] = {"/sdcard", "/littlefs", "/spiffs", "/ffat", "/tbd"};

// simpan daftar terurut dari nama berkas/folder dalam urutan pertama terbaru
static std::vector<std::string> vecBerkas;
static auto direktoriSaatIni = "/~current";
static auto terdahuluDirektori = "/~previous";


static void infoSD() {
#if (!CONFIG_IDF_TARGET_ESP32C3 && !CONFIG_IDF_TARGET_ESP32S2)
  uint8_t cardType = SD_MMC.cardType();
  if (cardType == CARD_NONE) LOG_WRN("No SD card attached");
  else {
    char jenisTeks[8] = "UNKNOWN";
    if (cardType == CARD_MMC) strcpy(jenisTeks, "MMC");
    else if (cardType == CARD_SD) strcpy(jenisTeks, "SDSC");
    else if (cardType == CARD_SDHC) strcpy(jenisTeks, "SDHC");
    LOG_INF("SD card type %s, Size: %s, using %d bit mode @ %uMHz", jenisTeks, fmtSize(SD_MMC.cardSize()), gunakan1BitMode ? 1 : 4, sdmmcFrekuensi / 1000);
  }
#endif
}

static bool prepSD_MMC() {
  bool hasilOperasi = false;
#if (!CONFIG_IDF_TARGET_ESP32C3 && !CONFIG_IDF_TARGET_ESP32S2)
  if (psramFound()) heap_caps_malloc_extmem_enable(MIN_RAM); // jumlah kecil untuk memaksa vektor ke psram
  vecBerkas.reserve(1000);
  if (psramFound()) heap_caps_malloc_extmem_enable(MAX_RAM);
#if CONFIG_IDF_TARGET_ESP32S3
#if !defined(SD_MMC_CLK)
  LOG_WRN("SD card pins not defined");
  return false;
#else
 #if defined(SD_MMC_D1)
  // asumsikan mode 4 bit
  SD_MMC.setPins(SD_MMC_CLK, SD_MMC_CMD, SD_MMC_D0, SD_MMC_D1, SD_MMC_D2, SD_MMC_D3);
  gunakan1BitMode = false;
 #else
  // asumsikan mode 1 bit
  SD_MMC.setPins(SD_MMC_CLK, SD_MMC_CMD, SD_MMC_D0);
 #endif
#endif
#endif
  
  hasilOperasi = SD_MMC.begin("/sdcard", gunakan1BitMode, formatIfKaitkanGagal, sdmmcFrekuensi);
#if defined(CAMERA_MODEL_AI_THINKER)
  pinMode(4, OUTPUT);
  digitalWrite(4, 0); // Matikan lampu sepenuhnya karena SD_MMC tetap menginisialisasi pin 4 pada mode satu jalur
#endif 
  if (hasilOperasi) {
    STORAGE.mkdir(DATA_DIR);
    infoSD();
  } else LOG_WRN("SD card mount failed");
#endif
  return hasilOperasi;
}

static void fileModifiedDate(const char* namaBerkas, char* timebuf, size_t buflen) {
  // kembalikan berkas tanggal terakhir diubah
  timebuf[0] = 0;
  struct stat st;
  if (stat(namaBerkas, &st) == 0) {
    struct tm tm;
    gmtime_r(&st.st_mtime, &tm);
    strftime(timebuf, buflen, "%d %b %Y %H:%M:%S", &tm);
  } else LOG_WRN("%s not found\n", namaBerkas);
}

static void listFolder(const char* akarDirektori) { 
  // tampilkan isi dari folder
  LOG_INF("Sketch size %s", fmtSize(ESP.getSketchSize()));    
  File akar = STORAGE.open(akarDirektori);
  File file = akar.openNextFile();
  char fJalur[FILE_NAME_LEN];
  char timebuf[30] = {0};
  while (file) {
    sprintf(fJalur, "%s%s", fsPaths[iniFS], file.path());
    fileModifiedDate(fJalur, timebuf, sizeof(timebuf));
    LOG_INF("File: %s, size: %s, Date: %s", file.path(), fmtSize(file.size()), timebuf);
    file = akar.openNextFile();
  }
  char totalBytes[20];
  strcpy(totalBytes, fmtSize(STORAGE.totalBytes()));
  LOG_INF("%s: %s used of %s", fsJenisTotal[iniFS], fmtSize(STORAGE.usedBytes()), totalBytes);
}

bool startStorage() {
  // mulai perangkat penyimpanan yang diperlukan (kartu SD atau sistem berkas flash)
  bool hasilOperasi = false;

#if (!CONFIG_IDF_TARGET_ESP32C3 && !CONFIG_IDF_TARGET_ESP32S2)
  if ((void*)&STORAGE == (void*)&SD_MMC) {
  	iniFS = SDMMC;
    // Menyerah pada penjadwalan untuk mencegah tenggat waktu pengawasan Task sebelum operasi lambat
    vTaskDelay(pdMS_TO_TICKS(1));
    hasilOperasi = prepSD_MMC();
    if (hasilOperasi) listFolder(DATA_DIR);
    else snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Check SD card inserted");
    debugMemory("startStorage");
    return hasilOperasi; 
  }
#endif

  // Salah satu SPIFFS, LittleFS, FatFS
  if (iniFS == TBD) {
#ifdef _SPIFFS_H_
    if ((void*)&STORAGE == (void*)&SPIFFS) {
      iniFS = SPIFFSS;
      // Menyerah pada penjadwalan untuk mencegah tenggat waktu pengawasan Task sebelum operasi lambat
      vTaskDelay(pdMS_TO_TICKS(1));
      hasilOperasi = SPIFFS.begin(formatIfKaitkanGagal);
    }
#endif
#ifdef _LITTLEFS_H_
    if ((void*)&STORAGE == (void*)&LittleFS) {
      iniFS = LITTLEFS;
      // Menyerah pada penjadwalan untuk mencegah tenggat waktu pengawasan Task sebelum operasi lambat
      vTaskDelay(pdMS_TO_TICKS(1));
      hasilOperasi = LittleFS.begin(formatIfKaitkanGagal);
      // membuat folder data jika tidak ada
      if (hasilOperasi) LittleFS.mkdir(DATA_DIR);
    }
#endif
#ifdef _FATFS_H_
    if ((void*)&STORAGE == (void*)&FFat) {
      iniFS = FATFSS;
      // Menyerah pada penjadwalan untuk mencegah tenggat waktu pengawasan Task sebelum operasi lambat
      vTaskDelay(pdMS_TO_TICKS(1));
      hasilOperasi = FFat.begin(formatIfKaitkanGagal);
      // membuat folder data jika tidak ada
      if (hasilOperasi && !FFat.exists(DATA_DIR)) FFat.mkdir(DATA_DIR);
    }
#endif
  }

  if (hasilOperasi) {
    // tampilkan rincian berkas pada sistem berkas
    const char* akarDirektori = (iniFS == LITTLEFS) ? DATA_DIR : "/";
    listFolder(akarDirektori);
  } else {
    const char* fsNama = (iniFS >= SDMMC && iniFS < TBD) ? fsJenisTotal[iniFS] : "Unknown";
    snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Failed to mount %s", fsNama);  
    dataDaftarBerkasDiperiksa = true; // nonaktifkan setupAsist sebagai bukan sistem berkas
  }

  debugMemory("startStorage");
  return hasilOperasi;
}

static void getOldestDir(char* terlamaDirektori) {
  // get folder tertua dengan nama tanggalnya
  File akar = STORAGE.open("/");
  File file = akar.openNextFile();
  if (file) strcpy(terlamaDirektori, file.path()); // inisialisasikan DIR tertua
  while (file) {
    if (file.isDirectory() && strstr(file.name(), "System") == NULL // abaikan Sys Vol Info
        && strstr(DATA_DIR, file.name()) == NULL) { // abaikan folder data
      if (strcmp(terlamaDirektori, file.path()) > 0) strcpy(terlamaDirektori, file.path()); 
    }
    file = akar.openNextFile();
  }
}

void inline getFileDate(File& file, char* dateBerkas) {
  // get tanggal tulis terakhir dari berkas sebagai string
  time_t tulisWaktu = file.getLastWrite();
  struct tm lt;
  localtime_r(&tulisWaktu, &lt);
  strftime(dateBerkas, strlen(dateBerkas), "%Y-%m-%d %H:%M:%S", &lt);
}

bool checkFreeStorage() { 
  // Periksa ruang yang cukup pada penyimpanan
  bool hasilOperasi = false;
  size_t bebasUkuranData = (size_t)((STORAGE.totalBytes() - STORAGE.usedBytes()) / ONEMEG);
  if (!sdBebasRuangMode && bebasUkuranData < sdMinimumKartuBebasRuang) 
    LOG_WRN("Space left %uMB is less than minimum %uMB", bebasUkuranData, sdMinimumKartuBebasRuang);
  else {
    // hapus untuk membuat ruang
    while (bebasUkuranData < sdMinimumKartuBebasRuang) {
      char terlamaDirektori[FILE_NAME_LEN] = {0};
      getOldestDir(terlamaDirektori);
      LOG_WRN("Deleting oldest folder: %s %s", terlamaDirektori, sdBebasRuangMode == 2 ? "after uploading" : "");
#if INCLUDE_FTP_HFS
      if (sdBebasRuangMode == 2) fsStartTransfer(terlamaDirektori); // transfer dan kemudian hapus folder tertua
#endif
      deleteFolderOrFile(terlamaDirektori);
      bebasUkuranData = (size_t)((STORAGE.totalBytes() - STORAGE.usedBytes()) / ONEMEG);
    }
    LOG_INF("Storage free space: %s", fmtSize(STORAGE.totalBytes() - STORAGE.usedBytes()));
    hasilOperasi = true;
  }
  return hasilOperasi;
} 

void setFolderName(const char* namaFile, char* namaBerkas, size_t berkasNamaUkuranData) {
  // Pilih folder saat ini atau sebelumnya 
  char bagianNama[FILE_NAME_LEN];
  if (strchr(namaFile, '~') != NULL) {
    if (!strcmp(namaFile, direktoriSaatIni)) {
      dateFormat(bagianNama, sizeof(bagianNama), true);
      snprintf(namaBerkas, berkasNamaUkuranData, "%s", bagianNama);
      LOG_INF("Current directory set to %s", namaBerkas);
    }
    else if (!strcmp(namaFile, terdahuluDirektori)) {
      struct timeval tv;
      gettimeofday(&tv, NULL);
      struct tm* tm = localtime(&tv.tv_sec);
      tm->tm_mday -= 1;
      time_t prev = mktime(tm);
      strftime(bagianNama, sizeof(bagianNama), "/%Y%m%d", localtime(&prev));
      snprintf(namaBerkas, berkasNamaUkuranData, "%s", bagianNama);
      LOG_INF("Previous directory set to %s", namaBerkas);
    } else namaBerkas[0] = 0;
  } else snprintf(namaBerkas, berkasNamaUkuranData, "%s", namaFile);
}

bool listDir(const char* namaFile, char* tampunganJson, size_t jsonTampunganPanjang, const char* extension) {
  // baik daftar folder hari dalam root, atau berkas dalam folder sehari
  bool hasExtension = false;
  char bagianJson[200]; // digunakan untuk membangun buffer halaman SD json
  bool nomorEntri = true;
  char namaBerkas[FILE_NAME_LEN];
  setFolderName(namaFile, namaBerkas, sizeof(namaBerkas));

  // memeriksa apakah folder atau berkas
  if (strstr(namaBerkas, extension) != NULL) {
    // tipe berkas yang diperlukan yang dipilih
    hasExtension = true;
    nomorEntri = true; 
    strcpy(tampunganJson, "{}");     
  } else {
    // abaikan awalan '/' jika bukan satu-satunya karakter
    bool kembaliDirs = strlen(namaBerkas) > 1 ? (strchr(namaBerkas+1, '/') == NULL ? false : true) : true; 
    // buka folder yang relevan ke isi daftar
    File akar = STORAGE.open(namaBerkas);
    if (namaBerkas[0]) {
      if (!akar) LOG_WRN("Failed to open directory %s", namaBerkas);
      else if (!akar.isDirectory()) LOG_WRN("Not a directory %s", namaBerkas);
      LOG_VRB("Retrieving %s in %s", kembaliDirs ? "folders" : "files", namaBerkas);
    }
    
    // bangun daftar opsi yang relevan
    strcpy(tampunganJson, kembaliDirs ? "{" : "{\"/\":\".. [ Up ]\",");            
    File file = akar.openNextFile();
    if (psramFound()) heap_caps_malloc_extmem_enable(MIN_RAM); // jumlah kecil untuk memaksa vektor ke psram
    while (file) {
      if (kembaliDirs && file.isDirectory() && strstr(DATA_DIR, file.name()) == NULL) {  
        // membuat daftar folder, abaikan folder data
        sprintf(bagianJson, "\"%s\":\"%s\",", file.path(), file.name());
        vecBerkas.push_back(std::string(bagianJson));
        nomorEntri = false;
      }
      if (!kembaliDirs && !file.isDirectory()) {
        // buat daftar berkas
        if (strstr(file.name(), extension) != NULL) {
          sprintf(bagianJson, "\"%s\":\"%s %s\",", file.path(), file.name(), fmtSize(file.size()));
          vecBerkas.push_back(std::string(bagianJson));
          nomorEntri = false;
        }
      }
      file = akar.openNextFile();
    }
    if (psramFound()) heap_caps_malloc_extmem_enable(MAX_RAM);
  }
  
  if (nomorEntri && !hasExtension) sprintf(tampunganJson, "{\"/\":\"List folders\",\"%s\":\"Go to current (today)\",\"%s\":\"Go to previous (yesterday)\"}", direktoriSaatIni, terdahuluDirektori);
  else {
    // membuat isi string json
    sort(vecBerkas.begin(), vecBerkas.end(), std::greater<std::string>());
    size_t buffLen = strlen(tampunganJson);
    for (const auto& fileInfo : vecBerkas) {
      size_t infoPanjang = fileInfo.length();
      if (buffLen + infoPanjang < jsonTampunganPanjang) {
        snprintf(tampunganJson + buffLen, jsonTampunganPanjang - buffLen, "%s", fileInfo.c_str());
        buffLen += infoPanjang;
      } else {
        LOG_WRN("Too many folders/files to list %u+%u in %u bytes", buffLen, infoPanjang, jsonTampunganPanjang);
        break;
      }
    }
    tampunganJson[buffLen - 1] = '}'; // kehilangan koma trailing
  }
  vecBerkas.clear();
  return hasExtension;
}

static void deleteOthers(const char* dasarBerkas) {
#ifdef ISCAM
  // hapus berkas csv dan srt yang berhubungan bila ada
  char otherHapusNama[FILE_NAME_LEN];
  strcpy(otherHapusNama, dasarBerkas);
  changeExtension(otherHapusNama, CSV_EXT);
  if (STORAGE.remove(otherHapusNama)) LOG_INF("File %s deleted", otherHapusNama);
  changeExtension(otherHapusNama, SRT_EXT);
  if (STORAGE.remove(otherHapusNama)) LOG_INF("File %s deleted", otherHapusNama);
#endif  
}

void deleteFolderOrFile(const char* hapusIni) {
  // hapus berkas atau folder yang diberikan, kecuali folder yang disimpan
  char namaBerkas[FILE_NAME_LEN];
  setFolderName(hapusIni, namaBerkas, sizeof(namaBerkas));
  File df = STORAGE.open(namaBerkas);
  if (!df) {
    LOG_WRN("Failed to open %s", namaBerkas);
    return;
  }
  if (df.isDirectory() && (strstr(namaBerkas, "System") != NULL)) {
    df.close();   
    LOG_WRN("Deletion of %s not permitted", namaBerkas);
    delay(1000); // mengurangi thrashing pada kesalahan yang sama
    return;
  }  
  LOG_INF("Deleting : %s", namaBerkas);
  // Kosongkan folder yang bernama terlebih dahulu
  if (df.isDirectory() || (iniFS == SPIFFSS && strstr("/", namaBerkas) != NULL)) {
    LOG_INF("Folder %s contents", namaBerkas);
    File file = df.openNextFile();
    while (file) {
      char filepath[FILE_NAME_LEN];
      snprintf(filepath, sizeof(filepath), "%s", file.path());
      if (file.isDirectory()) LOG_INF("  DIR : %s", filepath);
      else {
        size_t fUkuranData = file.size();
        file.close();
        LOG_INF("  FILE : %s Size : %s %sdeleted", filepath, fmtSize(fUkuranData), STORAGE.remove(filepath) ? "" : "not ");
        deleteOthers(filepath);
      }
      file = df.openNextFile();
    }
    // Hapus folder
    if (df.isDirectory()) LOG_ALT("Folder %s %sdeleted", namaBerkas, STORAGE.rmdir(namaBerkas) ? "" : "not ");
    else df.close();
  } else {
    // hapus berkas individu
    df.close();
    LOG_ALT("File %s %sdeleted", hapusIni, STORAGE.remove(hapusIni) ? "" : "not ");  //Hapus berkas
    deleteOthers(hapusIni);
  }
}

/************** tarball tidak dikompresi **************/

#define BLOCKSIZE 512

static esp_err_t writeHeader(File& masukBerkas, httpd_req_t* req) {  
  char tarKepala[BLOCKSIZE] = {0}; // 512 bytes tar header
  strncpy(tarKepala, masukBerkas.name(), 99); // nama berkas
  sprintf(tarKepala + 100, "0000666"); // ijin berkas disimpan sebagai nomor oktal ascii
  sprintf(tarKepala + 124, "%011o", masukBerkas.size()); // panjang dari berkas dalam byte sebagai 6 digit nomor oktal ascii
  memcpy(tarKepala + 148, "        ", 8); // init sebagai 8 spasi untuk calc checksum
  tarKepala[156] = '0'; // tipe masukan - 0 untuk berkas biasa
  strcpy(tarKepala + 257, "ustar"); // magic
  memcpy(tarKepala + 263, "00", 2); // versi sebagai dua 0 digit

  // Hitung dan set checksum
  uint32_t checksum = 0;
  for (const auto& kanal : tarKepala) checksum += kanal;
  sprintf(tarKepala + 148, "%06lo ", checksum); // enam digit nomor oktal dengan nol memimpin diikuti oleh NUL dan kemudian ruang.
  return httpd_resp_send_chunk(req, tarKepala, BLOCKSIZE);
}

esp_err_t downloadFile(File& df, httpd_req_t* req) {
  // unduh berkas sebagai lampiran, nama berkas yang diperlukan dalam Nama Berkas
  // setup unduh header, buat berkas zip bila diperlukan, dan unduh berkas
  esp_err_t hasilOperasi = ESP_OK;
  bool perluZip = false;
  char downloadNama[IN_FILE_NAME_LEN];
  snprintf(downloadNama, sizeof(downloadNama), "%s", df.name());
  size_t downloadUkuranData = df.size();
  char fsSimpanDataJalur[IN_FILE_NAME_LEN];
  snprintf(fsSimpanDataJalur, sizeof(fsSimpanDataJalur), "%s", masukBerkasNama);
#ifdef ISCAM
  changeExtension(fsSimpanDataJalur, CSV_EXT);
  
  // periksa apakah ada berkas ancillary
  perluZip = STORAGE.exists(fsSimpanDataJalur);
  const char* ekstensi[3] = {AVI_EXT, CSV_EXT, SRT_EXT};
  if (perluZip) {
    // berkas ancillary, menghitung ukuran total untuk header http
    downloadUkuranData = 0;
    for (const auto& ext : ekstensi) {
      changeExtension(fsSimpanDataJalur, ext);
      File masukBerkas = STORAGE.open(fsSimpanDataJalur, FILE_READ);
      if (masukBerkas) {
        // bulatkan ukuran berkas ke batas 512 byte dan tambahkan ukuran header
        downloadUkuranData += (((masukBerkas.size() + BLOCKSIZE - 1) / BLOCKSIZE) * BLOCKSIZE) + BLOCKSIZE;
        strcpy(downloadNama, masukBerkas.name());
        masukBerkas.close();
      }
    }
    downloadUkuranData += BLOCKSIZE * 2; // akhir dari penanda tarball
    changeExtension(downloadNama, "zip"); 
  } 
#endif 

  // buat header http
  LOG_INF("Download file: %s, size: %s", downloadNama, fmtSize(downloadUkuranData));
  httpd_resp_set_type(req, "application/octet-stream");
  // nilai daerah header harus tetap valid sampai pengiriman pertama
  char isiDisp[IN_FILE_NAME_LEN + 50];
  snprintf(isiDisp, sizeof(isiDisp) - 1, "attachment; filename=%s", downloadNama);
  httpd_resp_set_hdr(req, "Content-Disposition", isiDisp);
  char isiUkuran[10];
  snprintf(isiUkuran, sizeof(isiUkuran) - 1, "%zu", downloadUkuranData);
  httpd_resp_set_hdr(req, "Content-Length", isiUkuran);

  if (perluZip) {
#ifdef ISCAM
    // berkas avi paket dan berkas ancillary ke tarball tidak terkompresi
    for (const auto& ext : ekstensi) {
      changeExtension(fsSimpanDataJalur, ext);
      File masukBerkas = STORAGE.open(fsSimpanDataJalur, FILE_READ);
      if (masukBerkas) {
        hasilOperasi = writeHeader(masukBerkas, req);
        if (hasilOperasi == ESP_OK) hasilOperasi = sendChunks(masukBerkas, req, false);
        if (hasilOperasi == ESP_OK) {
          // tulis akhir dari berkas isian
          size_t tersisaBita = masukBerkas.size() % BLOCKSIZE;
          if (tersisaBita) {
            char nolBlok[BLOCKSIZE - tersisaBita] = {};
            hasilOperasi = httpd_resp_send_chunk(req, nolBlok, sizeof(nolBlok));
          }
          masukBerkas.close();
        }
      }
    }

    // Tulis dua blok penuh dengan nol untuk menandai akhir arsip
    char nolBlok[BLOCKSIZE] = {};
    hasilOperasi = httpd_resp_send_chunk(req, nolBlok, BLOCKSIZE);
    hasilOperasi = httpd_resp_send_chunk(req, nolBlok, BLOCKSIZE);
    hasilOperasi = httpd_resp_sendstr_chunk(req, NULL);
#endif
  } else hasilOperasi = sendChunks(df, req); // kirim AVI
  return hasilOperasi;
}

bool formatSDcard() {
  // format kartu SD, menghapus isi yang ada
  // dapat mengambil beberapa waktu untuk menyelesaikan
  // Alamat untuk memformat kartu SD adalah <cam ip>/control?formatsd=1
  LOG_INF("Format the SD card, wait ...");
  char drv[3] = {'0', ':', 0};
  const size_t workbuf_UkuranData = 4096;
  void* workbuf = NULL;
  size_t allocation_Unit_UkuranData = 4 * 1024;
  int sector_UkuranData_Bawaan = 512;

  workbuf = ff_memalloc(workbuf_UkuranData);
  if (workbuf == NULL) {
    LOG_ERR("workbuf memory not allocated");
    return false;
  }

  size_t alloc_Unit_UkuranData = esp_vfs_fat_get_allocation_unit_size(
      sector_UkuranData_Bawaan, allocation_Unit_UkuranData);
  const MKFS_PARM opt = {(BYTE)FM_ANY, 0, 0, 0, alloc_Unit_UkuranData};
  FRESULT hasilOperasi = f_mkfs(drv, &opt, workbuf, workbuf_UkuranData);
  ff_memfree(workbuf);
  if (hasilOperasi != FR_OK) LOG_ERR("SD card format failed");
  else LOG_INF("SD card formatted with alloc unit size %d", alloc_Unit_UkuranData);
  return hasilOperasi != FR_OK ? false : true;
}
