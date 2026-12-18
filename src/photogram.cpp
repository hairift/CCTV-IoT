// Fotogrametri menggabungkan foto dari beberapa sudut untuk membangun
// model tiga dimensi. Letakkan benda di atas meja putar dan pertahankan
// posisi kamera selama pengambilan gambar.
//
// Pengendali ESP menggerakkan meja secara bertahap menggunakan motor
// langkah. Gunakan kamera bawaan atau hubungkan kendali rana DSLR
// ke pin yang sesuai.
//
// Contoh perangkat adalah motor 28BYJ-48 dengan penggerak ULN2003.
// Referensi rancangan
// - Meja putar www.thingiverse.com/thing:4817279
// - Rana RS-60E3 github.com/ch3p4ll3/ESP-Intervallometer#how-to-make-your-intervallometer
// - Rekonstruksi dengan Meshroom alicevision.org/#meshroom
// - Penyuntingan model dengan Blender www.blender.org
//
// Atur pin dan jumlah foto melalui web. Meja berhenti pada jarak sudut
// yang sama hingga menyelesaikan satu putaran. Kamera ESP menyimpan JPEG
// pada kartu SD di folder yang namanya mengikuti tanggal dan waktu mulai.
// Jika aktif, LED pada papan berfungsi sebagai lampu kilat.
//

// s60sc 2024

#include "appGlobals.h"

#if INCLUDE_PGRAM 
#if !INCLUDE_PERIPH
#error "Need INCLUDE_PERIPH true"
#endif

// Gunakan antarmuka web untuk menentukan parameter berikut
uint8_t nomorUrutOfFoto; // jumlah foto yang akan diambil dalam rotasi dari turntable
float tRPM; // RPM turntable yang diperlukan
bool jamSistemWise; // arah rotasi dari turntable
uint8_t waktuForFokus; // waktu untuk fokus otomatis DSLR dalam detik
// waktu untuk Foto adalah total waktu untuk memungkinkan untuk foto dalam detik, perlu: 
// - tunggu turntable stabilisasi
// - tunggu lampu ESP LED menerangi bila diperlukan
// - waktu diijinkan untuk fokus otomatis bila diperlukan
// - rana waktu untuk foto
uint8_t waktuForFotoTunggal; 
int ranaPin; // pin digunakan untuk kontrol shutter RS-60E3
int fokusPin; // pin digunakan untuk kontrol shutter RS-60E3
uint8_t fotoSelesai = 0; // read hanya terhitung jumlah foto diambil sejauh ini
float rodaGigi = 1; // jumlah rotasi dari stepper gigi motor untuk satu rotasi turntable
bool luarKamera = false; // apakah akan menggunakan kamera DSLR eksternal (benar) atau dibangun dalam ESP Cam (false)
bool PGactive = false; 

static float mRPM; // RPM stepper diturunkan dari tRPM dan rodaGigi
static TaskHandle_t pgramPegangan = NULL;
static char pDirektoriBerkas[20];

#define MAX_RPM 15.0f // Batas RPM motor langkah
#define shutterTime 100 // Waktu buka dan tutup rana DSLR dalam ms

static void prepPgram() {
  if (luarKamera) {
    pinMode(ranaPin, OUTPUT); 
    if (fokusPin) pinMode(fokusPin, OUTPUT); 
    LOG_INF("External cam, shutter pin %d", ranaPin);
#ifndef AUXILIARY
  } else {
     // gunakan dalam cam
     otomatisLampu = true;
     gunakanDeteksiGerak = jalankanPerekaman = jalankanPemutaran = selangWaktuAktif = false;   
     setLamp(0);
     // membuat folder
     time_t epokKini = getEpoch();
     strftime(pDirektoriBerkas, sizeof(pDirektoriBerkas), "/%Y%m%d_%H%M%S", localtime(&epokKini));
     STORAGE.mkdir(pDirektoriBerkas);
     LOG_INF("Built in cam, created photogrammetry folder %s", pDirektoriBerkas);
#endif
  }
}

static void getPhoto() {
#ifdef AUXILIARY
  LOG_WRN("Internal camera not available on auxiliary board");
  fotoSelesai = nomorUrutOfFoto;
  stepperDone();
#else
  // gunakan cam esp yang dibangun
  setLamp(tingkatLampu); // menyalakan lampu yang dipimpin sebagai flash jika diperlukan
  if (waktuForFotoTunggal * 1000 > MAX_FRAME_WAIT) delay((waktuForFotoTunggal * 1000) - MAX_FRAME_WAIT); // memungkinkan waktu untuk turntable untuk menstabilkan
  if (waitForFrame()) {
    // buat nama berkas 
    char pNama[FILE_NAME_LEN];
    strcpy(pNama, pDirektoriBerkas);
    time_t epokKini = getEpoch();
    strftime(pNama + strlen(pDirektoriBerkas), sizeof(pNama), "/%Y%m%d_%H%M%S", localtime(&epokKini));
    strcat(pNama, JPG_EXT);
    File pBerkas = STORAGE.open(pNama, FILE_WRITE);
    // simpan berkas ke SD
    pBerkas.write((uint8_t*)alertBuffer, peringatanPenyanggaUkuranData);
    pBerkas.close();
    LOG_INF("Photo %u of %u saved in %s", fotoSelesai + 1, nomorUrutOfFoto, pNama);
    peringatanPenyanggaUkuranData = 0;
  } 
  setLamp(0);
#endif
}

static void takePhoto() {
  // kendalikan kamera eksternal
  if (waktuForFokus * 1000 > waktuForFotoTunggal * 1000 - shutterTime) waktuForFokus = waktuForFotoTunggal - 1;
  uint32_t tungguWaktu = (waktuForFotoTunggal - waktuForFokus) * 1000 - shutterTime;
  delay(tungguWaktu); // memungkinkan waktu untuk turntable untuk menstabilkan
  if (fokusPin) {
    // jika menggunakan fokus otomatis
    digitalWrite(fokusPin, HIGH);
    delay(waktuForFokus * 1000); // berikan waktu untuk fokus otomatis   
  }
  digitalWrite(ranaPin, HIGH);
  delay(shutterTime);
  digitalWrite(ranaPin, LOW);
  if (fokusPin) digitalWrite(fokusPin, LOW);
  if (fotoSelesai < nomorUrutOfFoto) LOG_INF("Photo %u of %u taken", fotoSelesai + 1, nomorUrutOfFoto);
}

static void pgramTask (void *pvParameter) {
  // mengambil urutan foto dalam satu revolusi turntable
  // rotasi turntable membutuhkan jumlah rotasi motor rana
  if (nomorUrutOfFoto == 0) {
#ifdef DEV_ONLY
    laserLevel();
#else
    LOG_WRN("Number of photos needs to be non zero");
#endif
  } else {
    float balikPecahan = 1.0f / (float)nomorUrutOfFoto; // pecahan ie angular dari satu revolusi
    fotoSelesai = 0;
    prepPgram();
    LOG_INF("Start taking %u photos each %0.1f deg at %0.1f RPM", nomorUrutOfFoto, balikPecahan * 360, tRPM);
    do {
      luarKamera ? takePhoto() : getPhoto();
      // mengasumsikan turntable berputar ke arah yang sama dengan motor (gear motor di dalam)
      stepperRun(mRPM, balikPecahan * rodaGigi, jamSistemWise, BYJ_48); 
      // tunggu hingga tugas stepper selesai
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    } while (++fotoSelesai < nomorUrutOfFoto);
    LOG_INF("Completed taking photos");
    if (luarKamera) {
      pinMode(ranaPin, INPUT); // Hentikan penggunaan kekuatan tak sengaja
      if (fokusPin) pinMode(fokusPin, INPUT); // Hentikan penggunaan kekuatan tak sengaja
    }
  }
  pgramPegangan = NULL;
  vTaskDelete(NULL);
} 

void takePhotos(bool fotoAwal) { 
  // memulai tugas
  if (stepperGunakan) {
    if (fotoAwal) {
      mRPM = tRPM * rodaGigi;
      if (mRPM > MAX_RPM) LOG_WRN("Requested stepper RPM %0.1f is too high", mRPM);
      else {
        if (pgramPegangan == NULL) xTaskCreateWithCaps(&pgramTask, "pgramTask", STICK_STACK_SIZE , NULL, STICK_PRI, &pgramPegangan, STACK_MEM);
        else LOG_WRN("pgramTask still running");
      }
    } else {
      LOG_INF("User aborted taking photos");
      fotoSelesai = nomorUrutOfFoto;
      stepperDone();
    }
  }
}

void stepperDone() {
  // Beritahu tugas fotogrammetri untuk langkah berikutnya
  if (pgramPegangan) xTaskNotifyGive(pgramPegangan);
}

#endif
