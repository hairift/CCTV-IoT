
// Klien SMTP sederhana untuk mengirim pesan surel dengan lampiran
//
// Hanya diuji dengan akun pengirim Gmail 
//
// Prereqs untuk akun pengirim Gmail:
// - disarankan untuk membuat akun surel yang berdedikasi
// Buat sandi aplikasi melalui https://support.google.com/accounts/answer/185833
// Aktifkan SMTP dan isi rincian akun melalui pengaturan web
//
// s60sc 2022 

#include "appGlobals.h"

#if INCLUDE_SMTP

// Params koneksi SMTP, setup melalui halaman web
char smtp_login[MAX_HOST_LEN]; // akun email pengirim 
char SMTP_Pass[MAX_PWD_LEN]; // 16 digit sandi aplikasi, bukan password akun
char smtp_Surel[MAX_HOST_LEN]; // penerima, dapat sama dengan smtp_login, atau berupa akun surel lainnya
char smtp_Peladen[MAX_HOST_LEN]; // penyedia layanan surel, mis smtp.gmail.com"
uint16_t smtp_port; // gmail SSL port 465; 

#define MIME_TYPE "image/jpeg"
#define ATTACH_NAME "frame.jpg"

// Kontrol SMTP
// Memanggil fungsi harus mengisi SMTPbuffer dan mengatur smtpBuffersize untuk data lampiran
TaskHandle_t surelPegangan = NULL; 
static char rspWadah[256]; // buffer respon smtp
static char respKodeRx[4]; // kode respon smtp 
static char subjek[50];
static char isiPesan[100];

bool smtpGunakan = false; // apakah akan mengirim peringatan email atau tidak
int surelJumlahTotal = 0;
int maksimumPeringatan = 10; // hanya diterapkan ke surel

static bool sendSmtpCommand(NetworkClientSecure& klien, const char* perintah, const char* respKode) {
  // tunggu dari respon server smtp, periksa kode respon dan ekstrak data respon
  LOG_VRB("Cmd: %s", perintah);
  if (perintah[0]) klien.println(perintah);
  
	uint32_t start = millis();
  while (!klien.available() && millis() < start + (responsBatasWaktuDetik * 1000)) delay(1);
  if (!klien.available()) {
    LOG_WRN("SMTP server response timeout");
    return false;
  }

  // baca dalam balasan kode dan pesan
  klien.read((uint8_t*)respKodeRx, 3); 
  respKodeRx[3] = 0; // terminator
  int readLen = klien.read((uint8_t*)rspWadah, 255);
  rspWadah[readLen] = 0;
  while (klien.available()) klien.read(); // bin sisa respon

  // periksa kode respon dengan diduga
  LOG_VRB("Rx code: %s, resp: %s", respKodeRx, rspWadah);
  if (strcmp(respKodeRx, respKode) != 0) {
    // kode respon tidak benar
    LOG_ERR("Command %s got wrong response: %s", perintah, rspWadah);
    return false;
  }
	return true;
}

static bool emailSend(const char* mimeJenis = MIME_TYPE, const char* namaBerkas = ATTACH_NAME) {
  // kirim email ke server smtp yang didefinisikan
  char isi[100];
  
  NetworkClientSecure klien;
  bool hasilOperasi = remoteServerConnect(klien, smtp_Peladen, smtp_port, EMAILCONN); 
  if (!hasilOperasi) return false;
  
  while (true) { // non loop palsu untuk mengaktifkan break
    hasilOperasi = false;
    if (!sendSmtpCommand(klien, "", "220")) break;
  
    sprintf(isi, "HELO %s: ", APP_NAME);
    if (!sendSmtpCommand(klien, isi, "250")) break;
    
    if (!sendSmtpCommand(klien, "AUTH LOGIN", "334")) break; 
    if (!sendSmtpCommand(klien, encode64(smtp_login), "334")) break;
    if (!sendSmtpCommand(klien, encode64(SMTP_Pass), "235")) break;
  
    // kirim tajuk surel
    sprintf(isi, "MAIL FROM: <%s>", APP_NAME);
    if (!sendSmtpCommand(klien, isi, "250")) break;
    sprintf(isi, "RCPT TO: <%s>", smtp_Surel);
    if (!sendSmtpCommand(klien, isi, "250")) break;
  
    // kirim header tubuh pesan
    if (!sendSmtpCommand(klien, "DATA", "354")) break;
    sprintf(isi, "From: \"%s\" <%s>", APP_NAME, smtp_login);
    klien.println(isi);
    sprintf(isi, "To: <%s>", smtp_Surel);
    klien.println(isi);
    sprintf(isi, "Subject: %s", subjek);
    klien.println(isi);
  
    // kirim pesan
    klien.println("MIME-Version: 1.0");
    sprintf(isi, "Content-Type: Multipart/mixed; boundary=%s", BOUNDARY_VAL);
    klien.println(isi);
    sprintf(isi, "--%s", BOUNDARY_VAL);
    klien.println(isi);
    klien.println("Content-Type: text/plain; charset=UTF-8");
    klien.println("Content-Transfer-Encoding: quoted-printable");
    klien.println("Content-Disposition: inline");
    klien.println();
    klien.println(isiPesan);
    klien.println();
    
    if (appSpecificSMTP()) {
      // kirim lampiran
      klien.println(isi); // boundary
      sprintf(isi, "Content-Type: %s", mimeJenis); 
      klien.println(isi);
      klien.println("Content-Transfer-Encoding: base64");
      sprintf(isi, "Content-Disposition: attachment; filename=\"%s\"; size=%d;", namaBerkas, peringatanPenyanggaUkuranData); 
      klien.println(isi); 
      klien.println(); // Akhir header MIME
      // lampiran dan buffer encode base64 untuk keluaran
      size_t potonganUkuranData = 3;
      uint8_t keluarWadah[76]; // Penyangga untuk keluaran batch
      size_t keluarPanjang = 0;
      for (size_t i = 0; i < peringatanPenyanggaUkuranData; i += potonganUkuranData) {
        memcpy(keluarWadah + keluarPanjang, encode64chunk(alertBuffer + i, min(peringatanPenyanggaUkuranData - i, potonganUkuranData)), 4);
        keluarPanjang += 4;
        if (keluarPanjang >= 76) {
          klien.write(keluarWadah, keluarPanjang);
          keluarPanjang = 0;
        }
      }
      if (keluarPanjang > 0) klien.write(keluarWadah, keluarPanjang);
      klien.println(); // akhir dari tubuh base64
      sprintf(isi, "--%s--", BOUNDARY_VAL);
      klien.println(isi);
    } 
    // tutup data pesan dan berhenti
    if (!sendSmtpCommand(klien, ".", "250")) break;
    if (!sendSmtpCommand(klien, "QUIT", "221")) break;
    hasilOperasi = true;
    break;
  }
  // sama sekali tidak ada sambungan
  remoteServerClose(klien);
  peringatanPenyanggaUkuranData = 0;
  return hasilOperasi;
}

static void emailTask(void* parameter) {
  //  kirim surel
  if (surelJumlahTotal < maksimumPeringatan) { 
    // kirim email jika di bawah batas harian
    if (emailSend()) LOG_ALT("Sent daily email %u", surelJumlahTotal + 1);
    else LOG_WRN("Failed to send email");
  }
  if (++surelJumlahTotal >= maksimumPeringatan) LOG_WRN("Daily email limit %u reached", maksimumPeringatan);
  surelPegangan = NULL;
  vTaskDelete(NULL);
}

void emailAlert(const char* _subject, const char* _message) {
  // kirim email ke peringatan pada acara yang diperlukan
  if (smtpGunakan) {
    if (alertBuffer != NULL) {
      if (surelPegangan == NULL) {
        snprintf(subjek, sizeof(subjek), "%s from %s", _subject, namaHost);
        strncpy(isiPesan, _message, sizeof(isiPesan)-1);
        xTaskCreateWithCaps(&emailTask, "emailTask", EMAIL_STACK_SIZE, NULL, EMAIL_PRI, &surelPegangan, STACK_MEM);
        debugMemory("emailAlert");
      } else LOG_WRN("Email alert already in progress");
    } else LOG_WRN("Need to restart to setup email");
  }
}

void prepSMTP() {
  if (smtpGunakan) {
    surelJumlahTotal = 0;
    if (alertBuffer == NULL) alertBuffer = psramFound() ? (byte*)ps_malloc(maksimumPeringatanTampunganUkuranData) : (byte*)malloc(maksimumPeringatanTampunganUkuranData);
   LOG_INF("Email alerts active");
  } 
}

#endif // INCLUDE_SMTP
