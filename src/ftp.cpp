// Unggah isi SD atau SPIFFS ke server jauh menggunakan FTP atau HTTPS
// 
// s60sc 2022, 2023

#include "appGlobals.h"

#if INCLUDE_FTP_HFS

// Params server berkas (FTP atau HTTPS), setup melalui halaman web
char fsPeladen[MAX_HOST_LEN];
uint16_t fsPort = 21;
char FS_Pass[MAX_PWD_LEN]; // Sandi FTP atau kode sandi HTTPS
char fsWd[FILE_NAME_LEN]; 

static bool unggahMasukKemajuan = false;
uint8_t persenTermuat = 0;
TaskHandle_t fsPegangan = NULL;
static char storedJalurNama[FILE_NAME_LEN];
static char jalurDirektoriBerkas[FILE_NAME_LEN];
static byte* fsPotongan;
bool hapusSetelah = false; // hapus otomatis setelah upload
bool otomatisUnggah = false;  // Otomatis mengunggah setiap berkas yang dibuat ke server berkas remote
bool fsGunakan = false; // FTP jika salah, HTTPS jika benar


/******************** HTTPS ********************/

// Unggah berkas dari berkas dari penyimpanan lokal ke server berkas HTTPS jauh
// Membutuhkan ruang tumpukan signifikan karena TLS.
// Setiap berkas POST memiliki format berikut, di mana nilai berikut diturunkan 
// dari halaman web:
//   Host: Server FS
//   port: FS port
//   passcode: FS password
//   pathname: FS root dir + hari folder/berkas yang dipilih
/*
POST /upload HTTP/1.1
Host: 192.168.1.135
Content-Length: 2412358
Content-Type: multipart/form-data; boundary=123456789000000000000987654321

--123456789000000000000987654321
Content-disposition: form-data; name="json"
Content-Type: "aplikasi/json"

{"pathname":"/FS/root/dir/20231119/20231119_140513_SVGA_20_6_120.avi","passcode":"abcd1234"}
--123456789000000000000987654321
Content-disposition: form-data; name="file"; filename="20231119_140513_SVGA_20_6_120.avi"
Content-Type: "aplikasi/octet-stream"

<isi berkas>
--123456789000000000000987654321
*/

#define CONTENT_TYPE "Content-Type: \"%s\"\r\n\r\n"
#define POST_HDR "POST /%s HTTP/1.1\r\nHost: %s\r\nContent-Length: %u\r\n" CONTENT_TYPE
#define MULTI_TYPE "multipart/form-data; boundary=" BOUNDARY_VAL
#define JSON_TYPE "application/json"
#define BIN_TYPE "application/octet-stream"
#define FORM_DATA "--" BOUNDARY_VAL "\r\nContent-disposition: form-data; name=\"%s%s\"\r\n" CONTENT_TYPE 
#define END_BOUNDARY "\r\n--" BOUNDARY_VAL "--\r\n"
#define FILE_NAME "file\"; filename=\""
#define JSON_DATA "{\"pathname\":\"%s%s/%s\",\"passcode\":\"%s\"}"
#define FORM_OFFSET 256 // Ofset data formulir dalam penyangga FTP

NetworkClientSecure hclient;
char* fsTampungan;

static void postHeader(const char* tmethod, const char* isiJenis, bool apakahBerkas, 
  size_t ukuranDataBerkas, const char* namaBerkas) {
  // buat http post header
  char* p = fsTampungan + FORM_OFFSET; // tinggalkan ruang untuk data permintaan http
  if (apakahBerkas) {
    p += sprintf(p, FORM_DATA, "json", "", JSON_TYPE);
    // fsBuff awalnya berisi nama folder
    p += sprintf(p, JSON_DATA, fsWd, jalurDirektoriBerkas, namaBerkas, FS_Pass);
    p += sprintf(p, "\r\n" FORM_DATA, FILE_NAME, namaBerkas, BIN_TYPE); 
  } // Jika tidak, data JSON sudah dimuat oleh hfsCreateFolder()
  size_t formPanjang = strlen(fsTampungan + FORM_OFFSET);
  // buat header permintaan http
  p = fsTampungan;
  if (apakahBerkas) ukuranDataBerkas += formPanjang + strlen(END_BOUNDARY);
  p += sprintf(p, POST_HDR, tmethod, fsPeladen, ukuranDataBerkas, apakahBerkas ? MULTI_TYPE : JSON_TYPE);
  size_t permintaanPanjang = strlen(fsTampungan);
  // permintaan konkaten dan bentuk data
  if (formPanjang) {
    memmove(fsPotongan + permintaanPanjang, fsPotongan + FORM_OFFSET, formPanjang);
    fsPotongan[permintaanPanjang + formPanjang] = 0;
  }
  hclient.print(fsTampungan); // http header
}

static bool hfsStoreFile(File &fh) {
  // Unggah berkas individu ke server HTTPS
  // tolak bila folder atau bukan tipe berkas yang valid
#ifdef ISCAM
  if (!strstr(fh.name(), AVI_EXT) && !strstr(fh.name(), CSV_EXT) && !strstr(fh.name(), SRT_EXT)) return false; 
#else
  if (!strstr(fh.name(), FILE_EXT)) return false; 
#endif
  LOG_INF("Upload file: %s, size: %s", fh.name(), fmtSize(fh.size()));    

  // preparp header POST dan kirim berkas ke server HTTPS
  postHeader("upload", BIN_TYPE, true, fh.size(), fh.name());
  // upload isi berkas dalam potongan
  uint8_t persenTermuat = 0;
  size_t chunksize = 0, terkirimTotal = 0;
  while ((chunksize = fh.read((uint8_t*)fsPotongan, CHUNKSIZE))) {
    hclient.write((uint8_t*)fsPotongan, chunksize);
    terkirimTotal += chunksize;
    if (calcProgress(terkirimTotal, fh.size(), 5, persenTermuat)) {
      LOG_CMD("#P%u", persenTermuat);
      LOG_INF("Uploaded %u%%", persenTermuat); 
    }
  }
  persenTermuat = 100;
  LOG_CMD("#P0");
  hclient.println(END_BOUNDARY);
  return true;
}

/******************** FTP ********************/

// Kontrol FTP
bool gunakanFtps = false;
char ftpPengguna[MAX_HOST_LEN];
static char rspWadah[256]; // Penyangga respon Ftp
static char respKodeRx[4]; // Ftp response code
#define NO_CHECK "999"

// Klien WiFi
NetworkClient rclient;
NetworkClient dclient;

static bool sendFtpCommand(const char* perintah, const char* param, const char* respKode, const char* respKode2 = NO_CHECK) {
  // bangun dan kirim perintah ftp
  if (perintah[0]) {
    rclient.print(perintah);
    rclient.println(param);
  }
  LOG_VRB("Sent cmd: %s%s", perintah, param);
  
  // tunggu respon server ftp
  uint32_t start = millis();
  while (!rclient.available() && millis() < start + (responsBatasWaktuDetik * 1000)) delay(1);
  if (!rclient.available()) {
    LOG_WRN("FTP server response timeout");
    return false;
  }
  // baca dalam balasan kode dan pesan
  rclient.read((uint8_t*)respKodeRx, 3); 
  respKodeRx[3] = 0; // terminator
  int readLen = rclient.read((uint8_t*)rspWadah, 255);
  if (readLen >= 0) rspWadah[readLen] = 0;
  uint8_t dumpWadah[64];
  while (rclient.available()) rclient.read(dumpWadah, sizeof(dumpWadah)); // bin sisa respon

  // periksa kode respon dengan diduga
  LOG_VRB("Rx code: %s, resp: %s", respKodeRx, rspWadah);
  if (strcmp(respKode, NO_CHECK) == 0) return true; // kode respon tidak diperiksa
  if (strcmp(respKodeRx, respKode) != 0) {
    if (strcmp(respKodeRx, respKode2) != 0) {
      // kode respon tidak benar
      LOG_ERR("Command %s got wrong response: %s %s", perintah, respKodeRx, rspWadah);
      return false;
    }
  }
  return true;
}

static bool ftpConnect() {
  // Hubungkan ke ftp atau ftps
  if (rclient.connect(fsPeladen, fsPort)) {LOG_VRB("FTP connected at %s:%u", fsPeladen, fsPort);}
  else {
    LOG_WRN("Error opening ftp connection to %s:%u", fsPeladen, fsPort);
    return false;
  }
  if (!sendFtpCommand("", "", "220")) return false;
  if (gunakanFtps) {
    if (sendFtpCommand("AUTH ", "TLS", "234")) {
      /* NOT IMPLEMENTED */
    } else LOG_WRN("FTPS not available");
  }
  if (!sendFtpCommand("USER ", ftpPengguna, "331")) return false;
  if (!sendFtpCommand("PASS ", FS_Pass, "230")) return false;
  // ganti ke folder yang diberikan
  if (!sendFtpCommand("CWD ", fsWd, "250")) return false;
  if (!sendFtpCommand("Type I", "", "200")) return false;
  return true;
}

static void ftpDisconnect() {
  // Putus dari server ftp
  rclient.println("QUIT");
  dclient.stop();
  rclient.stop();
}

static bool ftpCreateFolder(const char* namaDirektoriBerkas) {
  // membuat folder jika tidak ada kemudian ganti ke itu
  LOG_VRB("Check for folder %s", namaDirektoriBerkas);
  sendFtpCommand("CWD ", namaDirektoriBerkas, NO_CHECK); 
  if (strcmp(respKodeRx, "550") == 0) {
    // folder tidak ada, membuatnya
    if (!sendFtpCommand("MKD ", namaDirektoriBerkas, "257")) return false;
    //sendFtpCommand("SITE CHMOD 755 ", folderName, "200", "550"); // unix only
    if (!sendFtpCommand("CWD ", namaDirektoriBerkas, "250")) return false;         
  }
  return true;
}

static bool openDataPort() {
  // Siapkan port pengiriman data
  if (!sendFtpCommand("PASV", "", "227")) return false;
  // memperoleh nomor port data
  char* p = strchr(rspWadah, '('); // lewati teks inisial
  int p1, p2;   
  int daftar = sscanf(p, "(%*d,%*d,%*d,%*d,%d,%d)", &p1, &p2);
  if (daftar != 2) {
    LOG_ERR("Failed to parse data port");
    return false;
  }
  int dataPort = (p1 << 8) + p2;
  
  // Hubungkan ke port data
  LOG_VRB("Data port: %i", dataPort);
  if (!dclient.connect(fsPeladen, dataPort)) {
    LOG_WRN("Data connection failed");   
    return false;
  }
  return true;
}

static bool ftpStoreFile(File &fh) {
  // Unggah berkas individu ke folder kini, timpa berkas yang telah ada 
  // tolak bila folder, atau bukan tipe berkas yang valid
#ifdef ISCAM
  if (!strstr(fh.name(), AVI_EXT) && !strstr(fh.name(), CSV_EXT) && !strstr(fh.name(), SRT_EXT)) return false; 
#else
  if (!strstr(fh.name(), FILE_EXT)) return false; 
#endif
  char ftpSimpanDataNama[FILE_NAME_LEN];
  strcpy(ftpSimpanDataNama, fh.name());
  size_t ukuranDataBerkas = fh.size();
  LOG_INF("Upload file: %s, size: %s", ftpSimpanDataNama, fmtSize(ukuranDataBerkas));    

  // buka koneksi data
  openDataPort();
  uint32_t tulisBita = 0; 
  uint32_t unggahAwal = millis();
  size_t readLen, writeLen;
  if (!sendFtpCommand("STOR ", ftpSimpanDataNama, "150", "125")) return false;
  do {
    // upload berkas dalam potongan
    readLen = fh.read(fsPotongan, CHUNKSIZE);  
    if (readLen) {
      writeLen = dclient.write((const uint8_t*)fsPotongan, readLen);
      tulisBita += writeLen;
      if (writeLen == 0) {
        LOG_WRN("Upload file to ftp failed");
        return false;
      }
      if (calcProgress(tulisBita, ukuranDataBerkas, 5, persenTermuat)) {
        LOG_CMD("#P%u", persenTermuat);
        LOG_INF("Uploaded %u%%", persenTermuat);
      }
    }
  } while (readLen > 0);
  dclient.stop();
  persenTermuat = 100;
  LOG_CMD("#P0");
  bool hasilOperasi = sendFtpCommand("", "", "226");
  if (hasilOperasi) {
    LOG_ALT("Uploaded %s in %lu sec", fmtSize(tulisBita), (millis() - unggahAwal) / 1000);
    //sendFtpCommand("SITE CHMOD 644 ", ftpSaveName, "200", "550"); // unix only
  } else LOG_WRN("File transfer not successful");
  return hasilOperasi;
}


/******************** Common ********************/

static bool getFolderName(const char* namaDirektoriBerkas) {
  // ekstrak nama folder dari nama lokasi
  strcpy(jalurDirektoriBerkas, namaDirektoriBerkas); 
  int pos = 1; // lewati 1/'
  // mendapatkan setiap nama folder dalam urutan
  bool hasilOperasi = true;
  for (char* p = strchr(jalurDirektoriBerkas, '/'); (p = strchr(++p, '/')) != NULL; pos = p + 1 - jalurDirektoriBerkas) {
    *p = 0; // terminator
    if (!fsGunakan) hasilOperasi = ftpCreateFolder(jalurDirektoriBerkas + pos);
  }
  return hasilOperasi;
}

static bool uploadFolderOrFileFs(const char* berkasOrDirektoriBerkas) {
  // Unggah satu berkas atau seluruh folder menggunakan server FTP atau HTTPS
  // folder diunggah oleh berkas
  fsTampungan = (char*)fsPotongan;
  bool hasilOperasi = fsGunakan ? remoteServerConnect(hclient, fsPeladen, fsPort, FSFTP) : ftpConnect();

  if (!hasilOperasi) {
    LOG_WRN("Unable to connect to %s server", fsGunakan ? "HTTPS" : "FTP");
    return false;
  }
  hasilOperasi = false;
  const int simpanDataSegarkanNilaiSingkat = segarkanNilaiSingkat;
  segarkanNilaiSingkat = 1;
  File akar = STORAGE.open(berkasOrDirektoriBerkas);
  if (!akar.isDirectory()) {
    // Unggah satu berkas 
    char fsSimpanDataNama[FILE_NAME_LEN];
    strcpy(fsSimpanDataNama, akar.path());
    if (getFolderName(akar.path())) hasilOperasi = fsGunakan ? hfsStoreFile(akar) : ftpStoreFile(akar); 
#ifdef ISCAM
    // upload berkas ssv dan srt yang berhubungan bila ada
    if (hasilOperasi) {
      changeExtension(fsSimpanDataNama, CSV_EXT);
      if (STORAGE.exists(fsSimpanDataNama)) {
        File csv = STORAGE.open(fsSimpanDataNama);
        hasilOperasi = fsGunakan ? hfsStoreFile(csv) : ftpStoreFile(csv);
        csv.close();
      }
      changeExtension(fsSimpanDataNama, SRT_EXT);
      if (STORAGE.exists(fsSimpanDataNama)) {
        File srt = STORAGE.open(fsSimpanDataNama);
        hasilOperasi = fsGunakan ? hfsStoreFile(srt) : ftpStoreFile(srt);
        srt.close();
      }
    }
    if (!hasilOperasi) LOG_WRN("Failed to upload: %s", fsSimpanDataNama);
#endif
  } else {  
    // Unggah seluruh folder, berkas menurut berkas
    LOG_INF("Uploading folder: %s", akar.name()); 
    strncpy(jalurDirektoriBerkas, akar.name(), FILE_NAME_LEN - 1);
    hasilOperasi = fsGunakan ? true : ftpCreateFolder(akar.name());
    if (hasilOperasi) {
      File fh = akar.openNextFile();
      while (fh) {
        hasilOperasi = fsGunakan ? hfsStoreFile(fh) : ftpStoreFile(fh);
        if (!hasilOperasi) break; // abaikan berkas lainnya
        fh.close();
        fh = akar.openNextFile();
      }
      if (fh) fh.close();
    }
  }
  segarkanNilaiSingkat = simpanDataSegarkanNilaiSingkat;
  akar.close();
  fsGunakan ? remoteServerClose(hclient) : ftpDisconnect(); 
  return hasilOperasi;
}

static void fileServerTask(void* parameter) {
  // proses permintaan FTP atau HTTPS
#ifdef ISCAM
  jalankanPemutaran = false; // tutup pemutaran kini
#endif
  fsPotongan = psramFound() ? (byte*)ps_malloc(CHUNKSIZE) : (byte*)malloc(CHUNKSIZE); 
  if (strlen(storedJalurNama) >= 2) {
    File akar = STORAGE.open(storedJalurNama);
    if (!akar) LOG_WRN("Failed to open: %s", storedJalurNama);
    else { 
      bool hasilOperasi = uploadFolderOrFileFs(storedJalurNama);
      if (hasilOperasi && hapusSetelah) deleteFolderOrFile(storedJalurNama);
    }
  } else LOG_VRB("Root or null is not allowed %s", storedJalurNama);  
  unggahMasukKemajuan = false;
  free(fsPotongan);
  fsPegangan = NULL;
  vTaskDelete(NULL);
}

bool fsStartTransfer(const char* direktoriBerkasBerkas) {
  // dipanggil dari fungsi lain untuk memulai transfer berkas atau folder ke server berkas
  setFolderName(direktoriBerkasBerkas, storedJalurNama, sizeof(storedJalurNama));
  if (!unggahMasukKemajuan) {
    unggahMasukKemajuan = true;
    if (fsPegangan == NULL) xTaskCreateWithCaps(&fileServerTask, "fileServerTask", FS_STACK_SIZE, NULL, FTP_PRI, &fsPegangan, STACK_MEM);    
    debugMemory("fsStartTransfer");
    return true;
  } else LOG_WRN("Unable to transfer %s as another transfer in progress", storedJalurNama);
  return false;
}

void prepUpload() {
  LOG_INF("File uploads will use %s server", fsGunakan ? "HTTPS" : "FTP");
}
#endif
