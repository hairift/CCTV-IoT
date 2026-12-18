
// Robot Telegram generik yang mendukung:
// - interaksi pesan
// - foto upload
// - berkas upload (tanpa menggunakan secara simultan dengan file upload via ftp, smtp, atau peramban)
// Tambahkan pemrosesan khusus di appSetupTelegram() dalam appSpecific.cpp
//
// Menggunakan ide dari:
// - https://github.com/jameszah/ESP32-CAM-Video-Telegram
// - https://github.com/cotestatnt/AsyncTelegram2
// 
//
// s60sc 2023

#include "appGlobals.h"

#if INCLUDE_TGRAM
#define TELEGRAM_HOST "api.telegram.org"
#define LONG_POLL 60 // Lama koneksi dipertahankan tanpa balasan dalam detik
#define MAX_HTTP_MSG 2048 // Ukuran maksimum penyangga permintaan atau respons HTTP
#define FORM_OFFSET 256 // Ofset data formulir pada penyangga Telegram
#define MAX_TGRAM_SIZE (50 * ONEMEG) // Batas ukuran unggahan Telegram

#define HTTP_VER "HTTP/1.1"
#define HTTP_CODE HTTP_VER " %d %*s\r"
#define POST_HDR "POST /bot%s/%s " HTTP_VER "\r\nHost: " TELEGRAM_HOST "\r\nContent-Length: %u\r\nContent-Type: "
#define FORM_DATA "--" BOUNDARY_VAL "\r\nContent-disposition: form-data; name=\""
#define CONTENT_TYPE "\"; filename=\"%s\"\r\nContent-Type: \"%s\"\r\n\r\n"
#define MULTI_TYPE "multipart/form-data; boundary=" BOUNDARY_VAL
#define JSON_TYPE "application/json"
#define GETUP_JSON "{\"limit\":1,\"timeout\":%d,\"offset\":%ld}"
#define POST_JSON "{\"chat_id\":%s,\"text\":\"%s\n\n%s%s\n\"}"
#define PARSE_MODE ",\"parse_mode\":\"%s\"}"
#define END_BOUNDARY "\r\n--" BOUNDARY_VAL "--\r\n"

// Diatur melalui antarmuka web
bool tgramGunakan = false;
char tgramToken[MAX_PWD_LEN] = "";
char tgramChatId[MAX_IP_LEN] = "";

char tgramHdr[FILE_NAME_LEN];
static char nilaiKunci[100] = {0}; // memiliki nilai untuk kunci yang dicari dalam respon JSON
static char* tgramTampungan = NULL; // menahan dikirim kemudian menerima data
static int32_t perbaruiTerakhir = 0;

TaskHandle_t telegramPegangan = NULL;
NetworkClientSecure tclient;

static inline bool connectTelegram() {
  // Sambungkan ke server Telegram jika belum tersambung
  return remoteServerConnect(tclient, TELEGRAM_HOST, HTTPS_PORT, TGRAMCONN);
}

static bool searchJsonResponse(const char* namaKunci) {
  // cari json untuk mengekstrak nilai untuk kunci yang diberikan, harus diakhiri dengan titik dua
  char* penunjukKunci = strstr(tgramTampungan, namaKunci);
  if (penunjukKunci == NULL) return false;
  char* butirAwal = penunjukKunci + strlen(namaKunci);
  int nilaiSingkatUkuranData = strcspn(butirAwal, ",}");
  if (nilaiSingkatUkuranData > sizeof(nilaiKunci) - 1) {
    LOG_WRN("Telegram JSON value too long %d", nilaiSingkatUkuranData); 
    nilaiSingkatUkuranData = sizeof(nilaiKunci) - 1;
  }
  strncpy(nilaiKunci, butirAwal, nilaiSingkatUkuranData);
  nilaiKunci[nilaiSingkatUkuranData] = 0;
  return true;
}

static size_t getResponseHeader(NetworkClientSecure& sclient, const char* inang, int tungguDetik) {
  // get response header dari server remote jika tersedia
  if (!tungguDetik) tungguDetik = responsBatasWaktuDetik;
  bool akhirOfKepala = false;
  size_t isiPanjang = 0;
  int httpKode = 0;
  uint32_t waktuMulai = millis();
  while (!akhirOfKepala && millis() - waktuMulai < tungguDetik * 1000) {
    if (sclient.available()) { 
      String tline = sclient.readStringUntil('\n');
      //printf("Res: %s\n", tline.c_str());
      akhirOfKepala = tline.length() > 1 ? false : true; // tajuk ujung baris kosong
      if (!httpKode) sscanf(tline.c_str(), HTTP_CODE, &httpKode);  
      // get isiLength dari header
      if (!isiPanjang) sscanf(tline.c_str(), "Content-Length: %d\r", &isiPanjang); 
    } else delay(100); 
  }
  if (!akhirOfKepala) {
    LOG_WRN("Timed out waiting for response from %s", inang);
    return 0;
  }
  return isiPanjang;
}

static bool getTgramResponse() {
  // terima respon dari Telegram jika tersedia dan periksa apakah ok
  bool punyaRespons = false;
  size_t readLen = 0;
  size_t isiPanjang = getResponseHeader(tclient, TELEGRAM_HOST, LONG_POLL);
  if (isiPanjang) {
    if (isiPanjang >= MAX_HTTP_MSG - 1) {
      LOG_WRN("contentLen %d exceeds buffer size", isiPanjang);
      isiPanjang = MAX_HTTP_MSG - 1;
    }
    uint32_t waktuMulai = millis();
    while (isiPanjang - readLen > 0 && millis() - waktuMulai < responsBatasWaktuDetik * 1000) {
      // ambil isi respon
      size_t availPanjang = tclient.available();
      if (availPanjang) {
        size_t keBaca = min(availPanjang, (size_t)(isiPanjang - readLen));
        int bitaBaca = tclient.read((uint8_t*)tgramTampungan + readLen, keBaca);
        if (bitaBaca <= 0) break;
        readLen += (size_t)bitaBaca;
      } else delay(10);
    }  
    if (isiPanjang - readLen > 0) LOG_WRN("Timed out waiting for telegram response");
    else {
      // Format penyangga Telegram untuk searchJsonResponse() 
      if (readLen != isiPanjang) LOG_WRN("Telegram data %d not equal to contentLength %d", readLen, isiPanjang);
      tgramTampungan[isiPanjang] = 0;
      removeChar(tgramTampungan, '"');
      replaceChar(tgramTampungan, '}', ',');
      // periksa apakah respon dari Telegram memiliki ok'd permintaan
      if (searchJsonResponse("ok:")) {
        if (strcmp(nilaiKunci, "true")) {
          // get deskripsi galat
          if (searchJsonResponse("description:")) LOG_WRN("Telegram error: %s", nilaiKunci);
          else LOG_WRN("Telegram error, but description not retrieved");
        } else if (searchJsonResponse("result:")) {
          // memiliki respon jika hasil berisi data, lain hanya sebuah ack
          if (strcmp(nilaiKunci, "[]")) punyaRespons = true;
        }
      } 
    }
    //printf("Cnt: %s\n", tgramBuff);
    remoteServerClose(tclient); // akhir transaksi 
  } // lain tidak ada yang diterima, sehingga meninggalkan koneksi terbuka
  return punyaRespons;
}

static bool sendTgramHeader(const char* tmethod, const char* isiJenis, const char* jenisData, 
  size_t ukuranDataBerkas, const char* namaBerkas, const char* keterangan) {
  if (connectTelegram()) {
    // buat http post header
    char* p = tgramTampungan + FORM_OFFSET; // tinggalkan ruang untuk data permintaan http
    bool apakahBerkas = jenisData != NULL ? true : false; 
    if (apakahBerkas) {
      p += sprintf(p, FORM_DATA "chat_id\"\r\n\r\n%s", tgramChatId);
      if (keterangan != NULL) p += sprintf(p, "\r\n" FORM_DATA "caption\"\r\n\r\n%s", keterangan);
      p += sprintf(p, "\r\n" FORM_DATA "%s", jenisData);
      p += sprintf(p, CONTENT_TYPE, namaBerkas, isiJenis);
    } // lain data JSON telah dimuat oleh sendTgramMessage
    size_t formPanjang = strlen(tgramTampungan + FORM_OFFSET);
    // buat header permintaan http
    p = tgramTampungan;
    if (apakahBerkas) ukuranDataBerkas += formPanjang + strlen(END_BOUNDARY);
    p += sprintf(p, POST_HDR, tgramToken, tmethod, ukuranDataBerkas);
    p += sprintf(p, "%s\r\n\r\n", apakahBerkas ? MULTI_TYPE : JSON_TYPE);
    size_t permintaanPanjang = p - tgramTampungan;
    // permintaan konkaten dan bentuk data
    if (formPanjang) {
      memmove(tgramTampungan + permintaanPanjang, tgramTampungan + FORM_OFFSET, formPanjang);
      tgramTampungan[permintaanPanjang + formPanjang] = 0;
    }
    tclient.print(tgramTampungan); // http header
    //printf("header:\n%s\n", tgramBuff);
    return true;
  }
  return false;
}

static bool sendTgramBuff(uint8_t* tampunganData, size_t tampunganUkuranData) {
  // generik untuk setiap post isiPesan mengirim isi buffer, eg photo
  if (connectTelegram()) {
    // kirim sebagai potongan
    for (size_t i = 0; i < tampunganUkuranData; i += CHUNKSIZE) tclient.write(tampunganData + i, min((int)(tampunganUkuranData - i), CHUNKSIZE));
    tclient.println(END_BOUNDARY);
    return true;
  } 
  return false; 
}
    
bool prepTelegram() {
  // setup dan periksa akses ke Telegram bila diperlukan
  if (tgramGunakan) {
    if (tgramToken[0]) {
      if (tgramTampungan == NULL) tgramTampungan = psramFound() ? (char*)ps_malloc(MAX_HTTP_MSG) : (char*)malloc(MAX_HTTP_MSG); 
      // periksa koneksi dengan permintaan getme
      bool hasilOperasi = false;
      if (sendTgramHeader("getMe", NULL, NULL, 0, NULL, NULL)) {
        uint32_t waktuMulai = millis();
        while (!hasilOperasi && (millis() - waktuMulai < responsBatasWaktuDetik * 1000)) {
          if (getTgramResponse()) hasilOperasi = true;
          delay(200);
        }
        if (hasilOperasi) {
          // respon dimuat ke tgramTampungan
          if (searchJsonResponse("username:")) {      
            LOG_INF("Connected to Telegram Bot Handle: %s", nilaiKunci);
            xTaskCreateWithCaps(appSpecificTelegramTask, "telegramTask", TGRAM_STACK_SIZE, NULL, TGRAM_PRI, &telegramPegangan, STACK_MEM); 
            debugMemory("setupTelegramTask");
            return true;
          } else LOG_WRN("getMe response not parsed %s", tgramTampungan);
        } else LOG_WRN("Failed to communicate with Telegram server");
      } // tidak ada jaringan conn
    } else LOG_WRN("No Telegram Bot token supplied");
  } else LOG_INF("Telegram not being used");
  return false;
} 

bool getTgramUpdate(char* responseText) {
  // dapatkan dan proses pesan dari Telegram 
  if (tclient.connected()) {
    // periksa pesan masuk
    if (getTgramResponse()) {
      // proses respon dan ekstrak perintah bila ada
      if (searchJsonResponse("update_id:")) {
        int32_t perbarui_Id = atoi(nilaiKunci);
        if (perbaruiTerakhir < perbarui_Id) {
          // pesan baru, ok untuk memproses
          perbaruiTerakhir = perbarui_Id;
          if (searchJsonResponse("chat:{id:")) {
            if (!strcmp(tgramChatId, nilaiKunci)) {
              if (searchJsonResponse("text:")) {
                strncpy(responseText, nilaiKunci, FILE_NAME_LEN - 1);
                return true; // permintaan pengguna untuk memproses aplikasi
              } // Tidak ada teks, abaikan
            } else LOG_WRN("Message from unknown chat id: %s", nilaiKunci);
          } else LOG_WRN("No chat id found");
        } else LOG_WRN("Old update_id: %ld", perbarui_Id);
      } // tidak ada perbarui_Id, abaikan
    } 
  } else {
    // kirim permintaan getUpdates karena tidak terhubung
    char* t = tgramTampungan + FORM_OFFSET;
    t += sprintf(t, GETUP_JSON, LONG_POLL, perbaruiTerakhir + 1);
    sendTgramHeader("getUpdates", NULL, NULL, strlen(tgramTampungan + FORM_OFFSET), NULL, NULL);
  }
  return false; // tidak ada respon untuk aplikasi untuk proses
}

bool sendTgramMessage(const char* info, const char* butir, const char* uraiMode) {
  // format data pesan sebagai json, ditambah ke header http (buff overflow tidak mungkin)
  char* t = tgramTampungan + FORM_OFFSET;
  t += sprintf(t, POST_JSON, tgramChatId, tgramHdr, info, butir);
  if (strlen(uraiMode)) t += sprintf(t - 1, PARSE_MODE, uraiMode); // overwrite previous '}'
  return sendTgramHeader("sendMessage", NULL, NULL, strlen(tgramTampungan + FORM_OFFSET), NULL, NULL);
}

bool sendTgramPhoto(uint8_t* fotoTunggalData, size_t fotoTunggalUkuranData, const char* keterangan) {
  // kirim foto tersimpan dalam buffer ke Telegram
  // ukuran maksimal foto upload ke Telegram adalah 10MB, lebih besar dari kamera ESP maksimum
  if (sendTgramHeader("sendPhoto", "image/jpeg", "photo", fotoTunggalUkuranData, "frame.jpg", keterangan)) {
    sendTgramBuff(fotoTunggalData, fotoTunggalUkuranData);
    return true;
  }
  return false;
}

bool sendTgramFile(const char* namaBerkas, const char* isiJenis, const char* keterangan) {
  // mengambil berkas yang diidentifikasi dari penyimpanan yang dipilih dan mengirim ke Telegram
  if (connectTelegram()) {
    File df = STORAGE.open(namaBerkas);
    char galatPesan[100] = "";
    if (df) {
      if (df.size() < MAX_TGRAM_SIZE) {
        sendTgramHeader("sendDocument", isiJenis, "document", df.size(), namaBerkas, keterangan);
        // upload isi berkas dalam potongan
        uint8_t persenTermuat = 0;
        size_t chunksize = 0, terkirimTotal = 0;
        while ((chunksize = df.read((uint8_t*)tgramTampungan, MAX_HTTP_MSG))) {
          tclient.write((uint8_t*)tgramTampungan, chunksize);
          terkirimTotal += chunksize;
          if (calcProgress(terkirimTotal, df.size(), 5, persenTermuat)) LOG_INF("Downloaded %u%%", persenTermuat); 
        }
        df.close();
        tclient.println(END_BOUNDARY);
      } else snprintf(galatPesan, sizeof(galatPesan) - 1, "File size too large: %s", fmtSize(df.size()));        
    } else snprintf(galatPesan, sizeof(galatPesan) - 1, "File does not exist or cannot be opened: %s", namaBerkas);
    if (galatPesan[0]) {
      LOG_WRN("%s", galatPesan);
      sendTgramMessage("ERROR: ", galatPesan, "");
    }
  } else return false;
  return true;
}

#endif
