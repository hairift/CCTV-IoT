/*
Susun JPEG dari ESP32-CAM menjadi AVI dan selaraskan penulisan
dengan ukuran sektor kartu SD. Peramban dapat memutar kembali rekaman.

s60sc 2020–2026
*/

#include "appGlobals.h"

#ifndef AUXILIARY

#include <charconv> // Urai bilangan dengan std::from_chars.
#if INCLUDE_AF
#if __has_include("../libraries/OV5640_Auto_Focus_for_ESP32_Camera/src/ESP32_OV5640_AF.h")
#include <ESP32_OV5640_AF.h>
OV5640 ov5640AF = OV5640();
#else
#error "Need to install OV5640_Auto_Focus_for_ESP32_Camera library"
#endif
#endif // INCLUDE_AF

// parameter pengguna ditata dari web
bool gunakanDeteksiGerak = true; // Gunakan kamera untuk mendeteksi gerak melalui motionDetect.cpp
bool paksaRekam = false; // Merekam diaktifkan oleh tombol rec atau srikam

// parameter deteksi gerak
int gerakAwalPemeriksaan = 5; // pemeriksaan per detik untuk awal gerak
int gerakBerhentiDetik = 2; // detik antara setiap pemeriksaan untuk berhenti, juga menentukan waktu gerak post
int batasBingkai = 20000; // jumlah maksimum bingkai dalam video sebelum menutup otomatis

// catatan waktu berlalu avi independen dari penangkapan gerak, nama berkas memiliki format yang sama seperti avi kecuali berakhir dengan T
int tlDetikAntaraBingkaiTotal; // jeda terlalu pendek akan mengganggu kegiatan lain
int tlDurasiMenit; // sebuah berkas baru dimulai ketika akhir sebelumnya
int tlPemutaranFPS;  // laju untuk memutar selang waktu, min 1

// status & daerah kontrol
uint8_t FPS = 0;
static uint16_t FPSinterval; // waktu siklus per bingkai
bool waktuMalam = false;
uint8_t fsizePenunjuk; // indeks ke dataBingkai[]
uint8_t jumlahDetikMinimum = 5; // panjang video min baku (includes POST_MOTION_TIME)
bool jalankanPerekaman = true; // apakah menangkap SD atau tidak
uint8_t xclkMhz = 20; // tingkat jam kamera MHz
bool jalankanSimpanBingkai = false;
static bool punyaSrt = false;
char modelKamera[11];
static int siodGpio = SIOD_GPIO_NUM;
static int siocGpio = SIOC_GPIO_NUM;
size_t maksimumBingkaiTampunganUkuranData;
static int limitBingkai;
char simpanDataKegagalan[SF_LEN] = {0};

// Buffer penyimpanan kartu SD (disimpan global untuk menghindari bloat struktur)
uint8_t iSDbuffer[(RAMSIZE + CHUNK_HDR) * 2];
static File aviBerkas;
static char aviBerkasNama[FILE_NAME_LEN];

// Objek pemutaran SD (disimpan global untuk menghindari derap struktur)
static File pemutaranBerkas;
static char bagianNama[FILE_NAME_LEN];
bool jalankanPemutaran = false; // kontrol memutar

// Struktur negara untuk prosesFrame untuk mengurangi register aktif dan optimasi cache.
// Ruas dikelompokkan menurut ukuran dan diperintahkan oleh akses pertama untuk mengoptimalkan perangkat keras prefetcher.
struct MotionCheckState {
  // Ruas 4-byte (dipesan oleh akses pertama)
  uint32_t lastRecoveryTime;    // Akses pertama: pemeriksaan pemulihan
  uint32_t recoveryAttempts;    // Akses kedua: pemeriksaan pemulihan
  uint32_t lastFrameRefWarning; // Akses ketiga: pemeriksaan retensi bingkai
  uint32_t lastStallLogTime;    // Akses keempat: pemeriksaan stream strup
  int32_t  lastStalledStream;   // Akses kelima: pemeriksaan stream stru
  
  // 1-byte fields (dipesan oleh akses pertama)
  bool     haveMotion;          // Akses keenam: keadaan gerak
}; // Total ukuran: 21 bytes + 3 bytes padding = 24 bytes (cocok dalam satu baris cache)

static MotionCheckState motionState = {0, 0, 0, 0, -1, false};

// Struktur negara untuk rekaman AVI untuk mengurangi register aktif dan optimasi cache.
// Ruas dikelompokkan menurut ukuran dan diperintahkan oleh akses pertama untuk mengoptimalkan perangkat keras prefetcher.
struct AviRecordState {
  // Ruas 4-byte (dipesan oleh akses pertama dalam openAvi/saveFrame/closeAvi)
  uint32_t oTime;         // Waktu yang diperlukan untuk membuka berkas AVI.
  uint32_t waktuMulai;     // Tanda waktu ketika rekaman dimulai.
  uint32_t dTimeTot;      // Total waktu menghabiskan pemantauan atau rangka decoding.
  uint32_t fTimeTot;      // Total waktu yang dihabiskan untuk menyangga data bingkai.
  uint32_t wTimeTot;      // Total waktu yang dihabiskan menulis data ke kartu SD.
  uint32_t vidSize;       // Jumlah total ukuran rekaman video.
  size_t highPoint;       // Posisi tulis saat ini di penyangga SD.
  uint32_t cTime;         // Waktu yang diperlukan untuk menutup dan menyelesaikan berkas AVI.
  
  // Ruas 2-byte
  uint16_t jumlahBingkai;      // Jumlah bingkai yang direkam.
}; // Total ukuran: 34 byte + 2 bytes padding = 36 byte

static AviRecordState rekamKeadaan = {0};

// Struktur negara bagian untuk pemutaran AVI untuk mengurangi register aktif dan optimasi cache.
// Ruas dikelompokkan menurut ukuran dan diperintahkan oleh akses pertama untuk mengoptimalkan perangkat keras prefetcher.
struct AviPlaybackState {
  // Ruas 4-byte (dipesan oleh akses pertama dalam openSDfile/get NextFrame/readSD)
  uint32_t recDuration;   // Rekaman asli durasi dalam detik.
  uint32_t sTime;         // Penanda waktu ketika pemutaran streaming dimulai.
  uint32_t hTime;         // Penanda waktu dari operasi terakhir yang dikirim HTTP.
  uint32_t hTimeTot;      // Total waktu yang dihabiskan pada operasi mengirim HTTP.
  uint32_t tTimeTot;      // Total waktu yang dihabiskan menunggu jeda bingkai rate.
  size_t remainingFrame;  // Jumlah bita yang tersisa dalam bingkai JPEG saat ini.
  size_t buffLen;         // Panjang dari blok data kini dibaca dari kartu SD.
  size_t buffOffset;      // Terbaca offset saat ini dalam buffer pemutaran.
  size_t readLen;         // Jumlah byte dibaca dalam operasi kartu SD terbaru.
  TickType_t lastWake;    // Hitung mundur dari penundaan tingkat bingkai terakhir.
  TickType_t period;      // Durasi tik bagi laju bingkai putar target.
  uint32_t vidSize;       // Total ukuran data video yang distreaming.
  uint32_t fTimeTot;      // Total waktu yang dihabiskan untuk memproses penyangga pemutaran.
  uint32_t wTimeTot;      // Total waktu menghabiskan membaca dari kartu SD.
  
  // Ruas 2-byte
  uint16_t recFPSinterval;// Milidetik antara bingkai untuk FPS direkam.
  uint16_t jumlahBingkai;      // Jumlah bingkai yang distreamingkan selama pemutaran.
  
  // Ruas 1-byte
  uint8_t recFPS;         // Frame asli yang direkam per detik.
  bool remainingBuff;     // Tandai jika penyangga saat ini masih berisi data.
  bool completedPlayback; // Tandai jika pemutaran selesai secara normal.
}; // Total ukuran: 63 bytes + 1 byte padding = 64 bytes (Fits tepatnya dalam satu baris cache)

static AviPlaybackState pemutaranKeadaan = {0};

// kontrol tugas
TaskHandle_t peganganTangkap = NULL;
TaskHandle_t pemutaranPegangan = NULL;
static SemaphoreHandle_t bacaSemafor;
SemaphoreHandle_t semaforBingkai[MAX_STREAMS] = {NULL};
SemaphoreHandle_t semaforGerakan = NULL;
SemaphoreHandle_t aviMutex = NULL;
static SemaphoreHandle_t bingkaiSiapSemafor = NULL; // Didorong-pertunjukan-acara menunggu untuk menjaga bingkai
static std::atomic<bool> apakahMemutar = false; // kontrol pemutaran pada aplikasi
std::atomic<bool> sedangMerekam = false;
std::atomic<bool> stopPlayback = false; // kontrol bila diputar diijinkan
bool selangWaktuAktif = false;
int dasborKameraAktif = 0; // apakah menggunakan / durasi gaya dashcam terus merekam

framesize_t fSMaksimum = FRAMESIZE_SVGA; // default

struct CapturedFrameRef {
  camera_fb_t* frame = nullptr;
  uint8_t references = 0;
};

DRAM_ATTR static StreamFrame bingkaiSiaran[MAX_STREAMS] = {};
DRAM_ATTR static CapturedFrameRef tertangkapBingkaiRefs[CAMERA_FB_COUNT];
DRAM_ATTR static bool siaranBingkaiAktif[MAX_STREAMS] = {};
DRAM_ATTR static portMUX_TYPE tertangkapBingkaiMux = portMUX_INITIALIZER_UNLOCKED;

static CapturedFrameRef* findCapturedFrameRef(camera_fb_t* frame) {
  for (auto& rujukanBingkai : tertangkapBingkaiRefs) {
    if (rujukanBingkai.frame == frame) return &rujukanBingkai;
  }
  return nullptr;
}

static camera_fb_t* releaseCapturedFrameRefLocked(camera_fb_t* frame) {
  CapturedFrameRef* rujukanBingkai = findCapturedFrameRef(frame);
  if (rujukanBingkai == nullptr || rujukanBingkai->references == 0) return nullptr;
  if (--rujukanBingkai->references == 0) {
    rujukanBingkai->frame = nullptr;
    return frame;
  }
  return nullptr;
}

bool retainCapturedFrame(camera_fb_t* frame) {
  if (frame == nullptr) return false;

  bool dipertahankan = false;
  portENTER_CRITICAL(&tertangkapBingkaiMux);
  for (auto& rujukanBingkai : tertangkapBingkaiRefs) {
    if (rujukanBingkai.frame == nullptr) {
      rujukanBingkai.frame = frame;
      rujukanBingkai.references = 1;
      dipertahankan = true;
      break;
    }
  }
  portEXIT_CRITICAL(&tertangkapBingkaiMux);
  return dipertahankan;
}

void publishStreamFrame(uint8_t taskNum, camera_fb_t* frame) {
  if (taskNum >= gambarAliran || taskNum >= MAX_STREAMS || semaforBingkai[taskNum] == nullptr) return;

  bool diterbitkan = false;
  portENTER_CRITICAL(&tertangkapBingkaiMux);
  if (siaranBingkaiAktif[taskNum] && bingkaiSiaran[taskNum].owner == nullptr) {
    CapturedFrameRef* rujukanBingkai = findCapturedFrameRef(frame);
    if (rujukanBingkai != nullptr && rujukanBingkai->references > 0) {
      ++rujukanBingkai->references;
      bingkaiSiaran[taskNum] = {frame, frame->buf, frame->len};
      diterbitkan = true;
    }
  }
  portEXIT_CRITICAL(&tertangkapBingkaiMux);

  if (diterbitkan) xSemaphoreGive(semaforBingkai[taskNum]);
}

StreamFrame getStreamFrame(uint8_t taskNum) {
  if (taskNum >= MAX_STREAMS) return {};

  StreamFrame frame = {};
  // Menjaga slot diduduki sampai rilis sehingga konsumen lambat tidak dapat antrian lebih banyak bingkai.
  portENTER_CRITICAL(&tertangkapBingkaiMux);
  frame = bingkaiSiaran[taskNum];
  portEXIT_CRITICAL(&tertangkapBingkaiMux);
  return frame;
}

void releaseStreamFrame(uint8_t taskNum, StreamFrame frame) {
  if (taskNum >= MAX_STREAMS || frame.owner == nullptr) return;

  camera_fb_t* bingkaiKeKembali = nullptr;
  portENTER_CRITICAL(&tertangkapBingkaiMux);
  if (bingkaiSiaran[taskNum].owner == frame.owner) {
    bingkaiSiaran[taskNum] = {};
    bingkaiKeKembali = releaseCapturedFrameRefLocked(frame.owner);
  }
  portEXIT_CRITICAL(&tertangkapBingkaiMux);

  if (bingkaiKeKembali != nullptr) esp_camera_fb_return(bingkaiKeKembali);
}

void setStreamFrameActive(uint8_t taskNum, bool active) {
  if (taskNum >= MAX_STREAMS) return;

  camera_fb_t* bingkaiKeKembali = nullptr;
  portENTER_CRITICAL(&tertangkapBingkaiMux);
  siaranBingkaiAktif[taskNum] = active;
  if (bingkaiSiaran[taskNum].owner != nullptr) {
    camera_fb_t* frame = bingkaiSiaran[taskNum].owner;
    bingkaiSiaran[taskNum] = {};
    bingkaiKeKembali = releaseCapturedFrameRefLocked(frame);
  }
  portEXIT_CRITICAL(&tertangkapBingkaiMux);

  if (bingkaiKeKembali != nullptr) esp_camera_fb_return(bingkaiKeKembali);
}

void releaseCapturedFrame(camera_fb_t* frame) {
  if (frame == nullptr) return;

  camera_fb_t* bingkaiKeKembali = nullptr;
  portENTER_CRITICAL(&tertangkapBingkaiMux);
  bingkaiKeKembali = releaseCapturedFrameRefLocked(frame);
  portEXIT_CRITICAL(&tertangkapBingkaiMux);

  if (bingkaiKeKembali != nullptr) esp_camera_fb_return(bingkaiKeKembali);
}

/**************** menangkap AVI  ************************/

// Konsolidasi AVI potongan header penciptaan logika untuk mengurangi ukuran kode dan meningkatkan ketahanan.
static inline size_t buildAviChunkHeader(uint8_t* buffer, size_t panjangJpeg) {
  uint16_t filler = (4 - (panjangJpeg & 0x00000003)) & 0x00000003;
  size_t jpegSize = panjangJpeg + filler;
  memcpy(buffer, dcWadah, 4);
  memcpy(buffer + 4, &jpegSize, 4);
  return jpegSize;
}

static void openAvi() {
  // memperoleh nama berkas dari tanggal & waktu, simpan dalam folder tanggal
  // waktu untuk membuka berkas baru pada SD meningkat dengan jumlah berkas sudah ada
  rekamKeadaan.oTime = millis();
  LOG_CMD("#SR"); // beritahu peramban awal rekaman
  dateFormat(bagianNama, sizeof(bagianNama), true);
  STORAGE.mkdir(bagianNama); // buat folder tanggal bila tidak ada
  dateFormat(bagianNama, sizeof(bagianNama), false);
  // buka berkas avi dengan nama sementara
  aviBerkas = STORAGE.open(AVITEMP, FILE_WRITE);
  rekamKeadaan.oTime = millis() - rekamKeadaan.oTime;
  LOG_VRB("File opening time: %lums", rekamKeadaan.oTime);
#if INCLUDE_AUDIO
  startAudioRecord();
#endif
#if INCLUDE_TELEM
  punyaSrt = startTelemetry();
#endif
  // inisialisasi dari penghitung
  rekamKeadaan.waktuMulai = millis();
  rekamKeadaan.jumlahBingkai = 0;
  rekamKeadaan.fTimeTot = 0;
  rekamKeadaan.wTimeTot = 0;
  rekamKeadaan.dTimeTot = 0;
  rekamKeadaan.vidSize = 0;
  rekamKeadaan.highPoint = AVI_HEADER_LEN; // allot spasi untuk header AVI
  prepAviIndex();
}

static inline bool doMonitor(bool merekam) {
  // monitor bingkai masuk untuk gerak
  static uint16_t motionCnt = 0;
  // rasio untuk pemantauan berhenti selama penangkapan / gerakan sebelum menangkap
  uint16_t periksaLaju = (merekam) ? FPS * gerakBerhentiDetik : FPS / (gerakAwalPemeriksaan > 0 ? gerakAwalPemeriksaan : 1);
  if (!periksaLaju) periksaLaju = 1;
  if (++motionCnt / periksaLaju) motionCnt = 0; // waktu untuk memeriksa untuk gerak
  return !(bool)motionCnt;
}

static void timeLapse(camera_fb_t* penampungBingkai, bool tlBerhenti = false) {
  // record a time langse avi
  // Perhatikan bahwa jika FPS berubah selama rekaman selang waktu, waktu counters tidak akan dimodifikasi
  static int bingkaiHitungTL, requiredFrames, jedaHitung = 0;
  static int jedaTanda = tlDetikAntaraBingkaiTotal * FPS;
  static File tlBerkas;
  static char TLname[FILE_NAME_LEN];
  if (tlBerhenti) {
    // paksa simpan berkas saat kendali dimatikan
    jedaHitung = 0;
    requiredFrames = bingkaiHitungTL - 1;
  }
  if (selangWaktuAktif) {
    if (waktuSinkron) {
      if (!bingkaiHitungTL) {
        // Inisialisasi waktu langse avi
        int amanModeTlDetik = (tlDetikAntaraBingkaiTotal > 0) ? tlDetikAntaraBingkaiTotal : 1; // Jaga jarak dari Division dengan nol.
        requiredFrames = tlDurasiMenit * 60 / amanModeTlDetik;
        if (requiredFrames > batasBingkai) {
          LOG_WRN("Frames required for timelapse %u reduced to max frame limit %u", requiredFrames, batasBingkai);
          requiredFrames = batasBingkai;
        }
        dateFormat(bagianNama, sizeof(bagianNama), true);
        STORAGE.mkdir(bagianNama); // buat folder tanggal bila tidak ada
        dateFormat(bagianNama, sizeof(bagianNama), false);
        int tlen = snprintf(TLname, FILE_NAME_LEN - 1, "%s_%s_%u_%u_T.%s",
                            bagianNama, dataBingkai[fsizePenunjuk].frameSizeStr, tlPemutaranFPS, tlDurasiMenit, AVI_EXT);
        if (tlen > FILE_NAME_LEN - 1) LOG_WRN("file name truncated");
        if (STORAGE.exists(TLTEMP)) STORAGE.remove(TLTEMP);
        tlBerkas = STORAGE.open(TLTEMP, FILE_WRITE);
        tlBerkas.write(aviKepala, AVI_HEADER_LEN); // spasi untuk header
        prepAviIndex(true);
        LOG_INF("Started time lapse file %s, duration %u mins, for %u frames",  TLname, tlDurasiMenit, requiredFrames);
        bingkaiHitungTL++; // untuk berhenti masuk kembali
      }
      // switch on light sebelum menangkap bingkai jika waktuMalam
#if INCLUDE_PERIPH
      if (waktuMalam && jedaHitung == jedaTanda - (FPS / 2)) setLamp(tingkatLampu);
#endif
      if (jedaHitung > jedaTanda) {
        // simpan bingkai ini ke waktu selang avi
#if INCLUDE_PERIPH
        if (!malamLampu) setLamp(0);
#endif
        uint8_t hdrTampungan[CHUNK_HDR];
        uint32_t jpegSize = buildAviChunkHeader(hdrTampungan, penampungBingkai->len);
        tlBerkas.write(hdrTampungan, CHUNK_HDR); // rincian bingkai jpeg
        tlBerkas.write(penampungBingkai->buf, jpegSize);
        buildAviIdx(jpegSize, true, true); // simpan indeks avi untuk bingkai
        bingkaiHitungTL++;
        jedaHitung = 0;
        jedaTanda = tlDetikAntaraBingkaiTotal * FPS;  // rekalc dalam kasus FPS berubah
      }
      jedaHitung++;
      if (bingkaiHitungTL > requiredFrames) {
        // menyelesaikan rekaman waktu
        xSemaphoreTake(aviMutex, portMAX_DELAY);
        buildAviHdr(tlPemutaranFPS, fsizePenunjuk, --bingkaiHitungTL, true);
        xSemaphoreGive(aviMutex);
        // tambah indeks
        finalizeAviIndex(bingkaiHitungTL, true);
        size_t indeksPanjang = 0;
        do {
          indeksPanjang = writeAviIndex(iSDbuffer, RAMSIZE, true);
          tlBerkas.write(iSDbuffer, indeksPanjang);
        } while (indeksPanjang > 0);
        // tambah header
        tlBerkas.seek(0, SeekSet); // awal berkas
        tlBerkas.write(aviKepala, AVI_HEADER_LEN);
        tlBerkas.close();
        STORAGE.rename(TLTEMP, TLname);
        bingkaiHitungTL = jedaHitung = 0;
        LOG_INF("Finished time lapse: %s", TLname);
#if INCLUDE_FTP_HFS
        if (otomatisUnggah) fsStartTransfer(TLname); // Transfer ke server ftp jauh jika diminta
#endif
      }
    }
  } else bingkaiHitungTL = jedaHitung = 0;
}

void keepFrame(camera_fb_t* penampungBingkai) {
  // menjaga bingkai yang diperlukan untuk peringatan server eksternal
  if (penampungBingkai->len < maksimumPeringatanTampunganUkuranData && alertBuffer != NULL) {
    memcpy(alertBuffer, penampungBingkai->buf, penampungBingkai->len);
    peringatanPenyanggaUkuranData = penampungBingkai->len;
  }
}

static void saveFrame(camera_fb_t* penampungBingkai) {
  // simpan bingkai pada kartu SD
  uint32_t fWaktu = millis();
  // tambahkan header bingkai avi menggunakan pembantu yang dikonsolidasikan
  size_t jpegSize = buildAviChunkHeader(iSDbuffer + rekamKeadaan.highPoint, penampungBingkai->len);
  rekamKeadaan.highPoint += CHUNK_HDR;
  if (rekamKeadaan.highPoint >= RAMSIZE) {
    // penanda overflow buffer
    rekamKeadaan.highPoint -= RAMSIZE;
    aviBerkas.write(iSDbuffer, RAMSIZE);
    // push overflow ke buffer start
    memcpy(iSDbuffer, iSDbuffer + RAMSIZE, rekamKeadaan.highPoint);
  }
  // tambah isi bingkai
  size_t tersisaJpeg = jpegSize;
  uint32_t wWaktu = millis();
  while (tersisaJpeg >= RAMSIZE - rekamKeadaan.highPoint) {
    // tulis ke SD ketika RAMSIZE diisi dalam buffer
    memcpy(iSDbuffer + rekamKeadaan.highPoint, penampungBingkai->buf + jpegSize - tersisaJpeg, RAMSIZE - rekamKeadaan.highPoint);
    aviBerkas.write(iSDbuffer, RAMSIZE);
    tersisaJpeg -= RAMSIZE - rekamKeadaan.highPoint;
    rekamKeadaan.highPoint = 0;
  }
  wWaktu = millis() - wWaktu;
  rekamKeadaan.wTimeTot += wWaktu;
  LOG_VRB("SD storage time %lu ms", wWaktu);
  // bingkai kiri atau kecil
  memcpy(iSDbuffer + rekamKeadaan.highPoint, penampungBingkai->buf + jpegSize - tersisaJpeg, tersisaJpeg);
  rekamKeadaan.highPoint += tersisaJpeg;

  buildAviIdx(jpegSize); // simpan indeks avi untuk bingkai
  rekamKeadaan.vidSize += jpegSize + CHUNK_HDR;
  rekamKeadaan.jumlahBingkai++;
  fWaktu = millis() - fWaktu - wWaktu;
  rekamKeadaan.fTimeTot += fWaktu;
  LOG_VRB("Frame processing time %lu ms", fWaktu);
  LOG_VRB("============================");
}

static bool closeAvi() {
  // menutup berkas yang direkam
  uint32_t gambarDurasi = millis() - rekamKeadaan.waktuMulai;
  if (gambarDurasi == 0) gambarDurasi = 1; // Jaga jarak dari Division dengan nol.
  uint32_t gambarDurasiDetik = lround(gambarDurasi / 1000.0f);
  logLine();
  LOG_VRB("Capture time %lu, min seconds: %u ", gambarDurasiDetik, jumlahDetikMinimum);

  rekamKeadaan.cTime = millis();
  // menulis sisa bingkai isi ke SD
  aviBerkas.write(iSDbuffer, rekamKeadaan.highPoint);
  size_t readLen = 0; // variabel lokal bayangan global, yang benar
  bool punyaWav = false;
#if INCLUDE_AUDIO
  // tambahkan berkas wav jika ada
  finishAudioRecord(true);
  punyaWav = haveWavFile();
  if (punyaWav) {
    do {
      readLen = writeWavFile(iSDbuffer, RAMSIZE);
      aviBerkas.write(iSDbuffer, readLen);
    } while (readLen > 0);
  }
#endif
  // simpan indeks avi
  finalizeAviIndex(rekamKeadaan.jumlahBingkai);
  do {
    readLen = writeAviIndex(iSDbuffer, RAMSIZE);
    if (readLen) aviBerkas.write(iSDbuffer, readLen);
  } while (readLen > 0);
  // simpan header avi di awal dari berkas
  float actualFPS = (1000.0f * (float)rekamKeadaan.jumlahBingkai) / ((float)gambarDurasi);
  uint8_t actualFPSint = (uint8_t)(lround(actualFPS));
  xSemaphoreTake(aviMutex, portMAX_DELAY);
  buildAviHdr(actualFPSint, fsizePenunjuk, rekamKeadaan.jumlahBingkai);
  xSemaphoreGive(aviMutex);
  aviBerkas.seek(0, SeekSet); // awal berkas
  aviBerkas.write(aviKepala, AVI_HEADER_LEN);
  aviBerkas.close();
  LOG_VRB("Final SD storage time %lu ms", millis() - rekamKeadaan.cTime);
  uint32_t hTime = millis();
#if INCLUDE_MQTT
  if (mqtt_Aktif) {
    snprintf(tampunganJson, JSON_BUFF_LEN, "{\"RECORD\":\"OFF\", \"TIME\":\"%s\"}", esp_log_system_timestamp());
    mqttPublish(tampunganJson);
    mqttPublishPath("record", "off");
  }
#endif
  if (gambarDurasiDetik >= jumlahDetikMinimum) {
    // berkas nama untuk menyertakan jumlah tanggal Waktu, FPS, durasi, dan bingkai yang sebenarnya
    int alen = snprintf(aviBerkasNama, FILE_NAME_LEN - 1, "%s_%s_%u_%lu%s%s%s.%s",
                        bagianNama, dataBingkai[fsizePenunjuk].frameSizeStr, actualFPSint, gambarDurasiDetik,
                        punyaWav ? "_S" : "", punyaSrt ? "_M" : "", dasborKameraAktif ? "_C" : "", AVI_EXT);
    if (alen > FILE_NAME_LEN - 1) LOG_WRN("file name truncated");
    STORAGE.rename(AVITEMP, aviBerkasNama);
    LOG_VRB("AVI close time %lu ms", millis() - hTime);
    rekamKeadaan.cTime = millis() - rekamKeadaan.cTime;
#if INCLUDE_TELEM
    stopTelemetry(aviBerkasNama);
#endif
    if (dasborKameraAktif) paksaRekam = true; // memulai lagi rekaman yang berkelanjutan
    else {
      // Stat AVI
      LOG_INF("******** AVI recording stats ********");
      LOG_ALT("Recorded %s", aviBerkasNama);
      LOG_INF("AVI duration: %lu secs", gambarDurasiDetik);
      LOG_INF("Number of frames: %u", rekamKeadaan.jumlahBingkai);
      vTaskDelay(pdMS_TO_TICKS(10)); // ijinkan prioritas penebangan bawah tugas untuk mengejar ketinggalan
      LOG_INF("Required FPS: %u", FPS);
      LOG_INF("Actual FPS: %0.1f", actualFPS);
      LOG_INF("File size: %s", fmtSize(rekamKeadaan.vidSize));
      vTaskDelay(pdMS_TO_TICKS(10));
      if (rekamKeadaan.jumlahBingkai > 0) {
        LOG_INF("Average frame length: %lu bytes", rekamKeadaan.vidSize / rekamKeadaan.jumlahBingkai);
        LOG_INF("Average frame monitoring time: %lu ms", rekamKeadaan.dTimeTot / rekamKeadaan.jumlahBingkai);
        LOG_INF("Average frame buffering time: %lu ms", rekamKeadaan.fTimeTot / rekamKeadaan.jumlahBingkai);
        LOG_INF("Average frame storage time: %lu ms", rekamKeadaan.wTimeTot / rekamKeadaan.jumlahBingkai);
        vTaskDelay(pdMS_TO_TICKS(10));
      }
      if (rekamKeadaan.wTimeTot > 0) {
        LOG_INF("Average SD write speed: %lu kB/s", ((rekamKeadaan.vidSize / rekamKeadaan.wTimeTot) * 1000) / 1024);
      } else {
        LOG_INF("Average SD write speed: 0 kB/s");
      }
      LOG_INF("File open / completion times: %lu ms / %lu ms", rekamKeadaan.oTime, rekamKeadaan.cTime);
      uint32_t totalSibukWaktu = rekamKeadaan.wTimeTot + rekamKeadaan.fTimeTot + rekamKeadaan.dTimeTot + rekamKeadaan.oTime + rekamKeadaan.cTime;
      if (gambarDurasi > 0) {
        LOG_INF("Busy: %lu%%", std::min(100 * totalSibukWaktu / gambarDurasi, (uint32_t)100));
      } else {
        LOG_INF("Busy: 0%%");
      }
      checkMemory();
      LOG_INF("*************************************");
      // kirim pemberitahuan gerak jika diminta
#if INCLUDE_SMTP
      if (smtpGunakan) {
        // kirim email dengan gambar pergerakan
        char subjekPesan[100];
        snprintf(subjekPesan, sizeof(subjekPesan) - 1, "from %s, in file %s", namaHost, aviBerkasNama);
        emailAlert("Motion Alert", subjekPesan);
      } 
#endif
#if INCLUDE_TGRAM
      tgramAlert(aviBerkasNama, "");
#endif
#if INCLUDE_FTP_HFS
      if (otomatisUnggah) {
        if (hapusSetelah) {
          // isu #380 - dalam kasus berkas lain gagal untuk mentransfer, melakukan seluruh induk folder
          dateFormat(bagianNama, sizeof(bagianNama), true);
          fsStartTransfer(bagianNama);
        } else fsStartTransfer(aviBerkasNama); // transfer file ini ke server ftp jauh
      }
#endif
    }
    if (!checkFreeStorage()) jalankanPerekaman = paksaRekam = false;
  } else {
    // hapus berkas terlalu kecil jika ada
    STORAGE.remove(AVITEMP);
    LOG_INF("Insufficient capture duration: %lu secs", gambarDurasiDetik);
  }
  vTaskDelay(pdMS_TO_TICKS(50));
  LOG_CMD("#ER"); // beritahu peramban akhir rekaman
  return (gambarDurasiDetik >= jumlahDetikMinimum) ? true : false;
}

static bool processFrame() {
  bool hasilOperasi = true;
  uint32_t dWaktu = millis();

  // Gunakan waktu pemulihan berbasis untuk mencegah Pengatur Waktu Task Watchdog (TWDT) mereset ulang.
  constexpr uint32_t RECOVERY_INTERVAL_MS = 2000; // Tunggu 2000 milidetik antara upaya pemulihan.
  constexpr uint32_t MAX_RECOVERY_ATTEMPTS = 10;  // Hentikan pemulihan setelah 10 kali percobaan berturut-turut.

  // Tingkat yang dapat ditaklukan membatasi parameter untuk peringatan uluran.
  // Atur STALL_LOG_INTERVAL_MS untuk mengubah waktu minimum antara peringatan.
  constexpr uint32_t STALL_LOG_INTERVAL_MS = 5000; 

  camera_fb_t* penampungBingkai = esp_camera_fb_get();
  if (penampungBingkai == NULL) {
    uint32_t waktuSaatIni = millis();

    // Batasi upaya pemulihan pada jeda waktu tertentu untuk mencegah kelaparan prosesor.
    if (waktuSaatIni - motionState.lastRecoveryTime >= RECOVERY_INTERVAL_MS) {
      motionState.lastRecoveryTime = waktuSaatIni;
      motionState.recoveryAttempts++;

      if (motionState.recoveryAttempts <= MAX_RECOVERY_ATTEMPTS) {
        LOG_WRN("Camera fb_get returned NULL - attempting sensor recovery (attempt %u/%u)", 
                (unsigned int)motionState.recoveryAttempts, (unsigned int)MAX_RECOVERY_ATTEMPTS);
        
        sensor_t* s = esp_camera_sensor_get();
        if (s != NULL && s->reset != NULL) {
          s->reset(s);
          
          char fsizePenunjukTeks[8] = {0}; // Meningkatkan ukuran penyangga dan nisialisasi nol untuk mencegah overflow.
          if (retrieveConfigVal("framesize", fsizePenunjukTeks)) {
            int terurai_Framesize = 0;
            const auto hasilAkhir = std::from_chars(fsizePenunjukTeks, fsizePenunjukTeks + sizeof(fsizePenunjukTeks), terurai_Framesize);
            if (hasilAkhir.ec == std::errc{} && terurai_Framesize >= 0 && terurai_Framesize <= 11) {
              s->set_framesize(s, static_cast<framesize_t>(terurai_Framesize)); // Digunakan static_cast untuk type keselamatan.
            } else {
              s->set_framesize(s, FRAMESIZE_VGA); // Menambahkan eksplisit mundur pada parse kegagalan atau nilai diluar batas.
            }
          } else {
            s->set_framesize(s, FRAMESIZE_VGA);
          }
        }
      } else {
        // Tampilkan log galat setelah percobaan maksimum berturut-turut.
        LOG_ERR("Camera fb_get failed %u times. Recovery limit reached. System requires hard reset.", 
                (unsigned int)motionState.recoveryAttempts);
      }
    }

    // Menyerah pada tugas Idle FreeRTOS untuk mencegah TWDT mereset selama kembali NULL cepat.
    vTaskDelay(pdMS_TO_TICKS(10));
    return false;
  }
  
  // Reset penghitung pemulihan ketika bingkai yang valid diterima.
  motionState.recoveryAttempts = 0;
  motionState.lastRecoveryTime = 0;

  if (penampungBingkai->len == 0 || penampungBingkai->len > maksimumBingkaiTampunganUkuranData) { // Digantikan konversi boolean implisit dengan pemeriksaan nol eksplisit.
    LOG_WRN("Invalid camera frame length: %u (max: %u)", (unsigned int)penampungBingkai->len, (unsigned int)maksimumBingkaiTampunganUkuranData);
    esp_camera_fb_return(penampungBingkai);
    return false;
  }

  const bool dipertahankanBingkai = retainCapturedFrame(penampungBingkai);
  if (!dipertahankanBingkai && millis() - motionState.lastFrameRefWarning >= 5000) {
    motionState.lastFrameRefWarning = millis();
    LOG_WRN("No shared-frame reference available; skipping live stream publication");
  }
  
  timeLapse(penampungBingkai);

  for (int i = 0; i < gambarAliran; i++) {
    if (i == 0 && debugGerakan) {
      // Arus debug gerak menggunakan jpegGerakan daripada kamera JPEG.
      if (semaforBingkai[i] != NULL && xSemaphoreGive(semaforBingkai[i]) != pdPASS) {
        uint32_t waktuSaatIni = millis();
        if ((waktuSaatIni - motionState.lastStallLogTime >= STALL_LOG_INTERVAL_MS) || (motionState.lastStalledStream != i)) {
          motionState.lastStallLogTime = waktuSaatIni;
          motionState.lastStalledStream = i;
          LOG_VRB("Stream %d consumer stalled (semaphore full)", i);
        }
      }
    } else if (dipertahankanBingkai) publishStreamFrame(i, penampungBingkai);
  }
  
  if (jalankanSimpanBingkai) {
    keepFrame(penampungBingkai);
    jalankanSimpanBingkai = false;
    if (bingkaiSiapSemafor != NULL) {
      xSemaphoreGive(bingkaiSiapSemafor); // Beritahu tugas tunggu
    }
  }

  // Tentukan jika sudah waktunya untuk memeriksa perubahan gerak.
  uint8_t alasanTopeng = 0; // Bitmask untuk menangkap beberapa sumber pemicu.
  bool gerakanSebelumnya = motionState.haveMotion;
  
  // Tentukan jika sudah waktunya untuk memeriksa perubahan gerak.
  bool shouldPemantau = jalankanPerekaman ? sedangMerekam.load(std::memory_order_relaxed) : !debugGerakan;
  
  if (doMonitor(shouldPemantau)) {
    if (gunakanDeteksiGerak && checkMotion(penampungBingkai, sedangMerekam.load(std::memory_order_relaxed))) {
      alasanTopeng |= 1; // Gunakan bitwise OR untuk mengumpulkan pemicu gerakan kamera.
    }
    if (!gunakanDeteksiGerak) {
      checkMotion(penampungBingkai, false, true); // Hitung tingkat cahaya saja.
    }
#if INCLUDE_PERIPH
    if (pirGunakan && getPIRval()) {
      alasanTopeng |= 2; // Gunakan bitwise OR untuk mengumpulkan pemicu PIR gerak.
    }
#endif
#if INCLUDE_I2C && USE_MPU
    if (akselerometerGunakan && checkAccelMove()) {
      alasanTopeng |= 4; // Gunakan bitwise OR untuk mengumpulkan pemicu gerak accelerometer.
    }
#endif
    motionState.haveMotion = (alasanTopeng != 0); // Penugasan boolean disederhanakan menggunakan perbandingan eksplisit bukan nol.
  }

  // Status gerak proses.
  if (motionState.haveMotion && !gerakanSebelumnya) {
    // Mulai deteksi gerakan.
#if INCLUDE_PERIPH
    buzzerAlert(true); // Suara bel jika diaktifkan.
    if (otomatisLampu && waktuMalam) {
      setLamp(tingkatLampu);  // Nyalakan lampu jika diminta.
    }
#endif
  }
  
  if (!motionState.haveMotion) {
#if INCLUDE_PERIPH
    if (otomatisLampu) {
      setLamp(0); // Matikan lampu.
    }
    buzzerAlert(false); // Matikan bel jika masih menyala.
#endif
  }

  // Status perekaman.
  bool tangkapSebelumnya = sedangMerekam.load(std::memory_order_relaxed);
  bool apakahMerekamSekarang = motionState.haveMotion || paksaRekam;
  sedangMerekam.store(apakahMerekamSekarang, std::memory_order_relaxed);
  
  if (apakahMerekamSekarang && !tangkapSebelumnya) {
    // Gerakan baru telah terjadi atau tombol rekaman ditekan, mulai merekam.
    stopPlaying("New recording started"); // Hentikan semua pemutaran.
    stopPlayback.store(true, std::memory_order_relaxed); // Hentikan permainan selanjutnya.
    
    if (!dasborKameraAktif) {
      // Pencatatan yang diperbarui untuk mengevaluasi flag bitmask dan menampilkan semua sumber pemicu aktif.
      LOG_ALT("Capture started by %s%s%s%s", 
              (alasanTopeng == 0) ? "Button " : "", 
              (alasanTopeng & 1) ? "Camera " : "", 
              (alasanTopeng & 2) ? "PIR " : "", 
              (alasanTopeng & 4) ? "Accelerometer " : "");
    }
    
#if INCLUDE_MQTT
    if (mqtt_Aktif) {
      snprintf(tampunganJson, JSON_BUFF_LEN, "{\"RECORD\":\"ON\", \"TIME\":\"%s\"}", esp_log_system_timestamp());
      mqttPublish(tampunganJson);
      mqttPublishPath("record", "on");
    }
#endif
    wsAsyncSendJson("ustatus", "\"showRecord\":1");
    openAvi();
  }

  if (apakahMerekamSekarang) {
    // Penangkapan sedang berlangsung.
    if (!dasborKameraAktif) showProgress();
    if (rekamKeadaan.jumlahBingkai < limitBingkai) {
      rekamKeadaan.dTimeTot += (millis() - dWaktu);
      saveFrame(penampungBingkai);
      if (rekamKeadaan.jumlahBingkai >= limitBingkai) {
        // Berhenti menyimpan bingkai untuk AVI ini saat batas tercapai.
        sedangMerekam.store(false, std::memory_order_relaxed);
        apakahMerekamSekarang = false;
        if (!dasborKameraAktif) {
          logLine();
          LOG_WRN("Auto closed recording after %u frames", (unsigned int)limitBingkai);
        }
      }
    }
#if INCLUDE_PERIPH
    if (gunakanBuzzer && FPS > 0 && rekamKeadaan.jumlahBingkai >= (static_cast<uint32_t>(durasiBuzzer) * static_cast<uint32_t>(FPS))) {
      buzzerAlert(false); // Matikan setelah periode yang diberikan.
    }
#endif
  }

  if (dipertahankanBingkai) releaseCapturedFrame(penampungBingkai);
  else esp_camera_fb_return(penampungBingkai);
  
  if (!apakahMerekamSekarang && tangkapSebelumnya) {
    // Selesai merekam (normal atau paksa).
    closeAvi();
    wsAsyncSendJson("ustatus", "\"showRecord\":0");
    stopPlayback.store(false, std::memory_order_relaxed); // Boleh diputar ulang.
  }
  return hasilOperasi;
}

static void captureTask(void* parameter) {
  // berjalan pada periode jeda, tetapi menangkap jika jeda melebihi
  TickType_t lastWake = xTaskGetTickCount(); 
  while (true) {
    if (!apakahMemutar.load(std::memory_order_relaxed)) processFrame();
    const TickType_t period = pdMS_TO_TICKS(FPSinterval);
    vTaskDelayUntil(&lastWake, period);
  }
  vTaskDelete(NULL);
}

uint8_t setFPS(uint8_t nilaiSingkat) {
  // ubah atau ambil nilai FPS
  if (nilaiSingkat) {
    FPS = nilaiSingkat;
    FPSinterval = 1000 / FPS;
  }
  return FPS;
}

uint8_t setFPSlookup(uint8_t nilaiSingkat) {
  // Ambil FPS dari tabel ukuran bingkai
  fsizePenunjuk = nilaiSingkat;
  return setFPS(dataBingkai[fsizePenunjuk].defaultFPS);
}

/********************** plackback AVI as MJPEG ***********************/

static fnameStruct extractMeta(const char* namaFile) {
  // ekstrak FPS, durasi, dan jumlah bingkai dari nama berkas avi
  fnameStruct namaFileMeta = {0, 0, 0};
  char namaFileTeks[FILE_NAME_LEN];
  strlcpy(namaFileTeks, namaFile, sizeof(namaFileTeks)); // Digantikan dengan strcpy tidak aman dengan strillpy terikat.
  // ganti semua '_' dengan ruang untuk sscanf
  replaceChar(namaFileTeks, '_', ' ');
  int daftar = sscanf(namaFileTeks, "%*s %*s %*s %hhu %lu", &namaFileMeta.recFPS, &namaFileMeta.recDuration);
  if (daftar != 2) LOG_ERR("failed to parse %s, items %u", namaFile, daftar);
  return namaFileMeta;
}

static void playbackFPS(const char* namaFile) {
  // ekstrak data meta dari nama berkas untuk memulai pemutaran
  fnameStruct namaFileMeta = extractMeta(namaFile);
  pemutaranKeadaan.recFPS = namaFileMeta.recFPS;
  if (pemutaranKeadaan.recFPS < 1) pemutaranKeadaan.recFPS = 1;
  pemutaranKeadaan.recDuration = namaFileMeta.recDuration;
  pemutaranKeadaan.recFPSinterval = 1000 / pemutaranKeadaan.recFPS;
}

static void readSD() {
  // baca cluster selanjutnya dari SD untuk diputar
  uint32_t rWaktu = millis();
  // baca ke dram sementara sebelum menyalin ke psram
  pemutaranKeadaan.readLen = 0;
  if (!stopPlayback.load(std::memory_order_relaxed)) {
    pemutaranKeadaan.readLen = pemutaranBerkas.read(iSDbuffer + RAMSIZE + CHUNK_HDR, RAMSIZE);
    LOG_VRB("SD read time %lu ms", millis() - rWaktu);
  }
  pemutaranKeadaan.wTimeTot += millis() - rWaktu;
  xSemaphoreGive(bacaSemafor); // sinyal yang siap
}


void openSDfile(const char* berkasSiaran) {
  // membuka berkas yang dipilih pada SD untuk streaming
  if (stopPlayback.load(std::memory_order_relaxed)) LOG_WRN("Playback refused - capture in progress");
  else {
    stopPlaying("Already playing");
    strlcpy(aviBerkasNama, berkasSiaran, sizeof(aviBerkasNama)); // Digantikan dengan strcpy tidak aman dengan strillpy terikat.
    LOG_INF("Playing %s", aviBerkasNama);
    pemutaranBerkas = STORAGE.open(aviBerkasNama, FILE_READ);
    pemutaranBerkas.seek(AVI_HEADER_LEN, SeekSet); // lewati tajuk
    playbackFPS(aviBerkasNama);
    apakahMemutar.store(true, std::memory_order_relaxed); // status putar
    jalankanPemutaran = true; // kontrol memutar
    readSD(); // tugas putar utama
  }
}

mjpegStruct getNextFrame(bool panggilanPertama) {
  // mendapatkan cluster berikutnya pada permintaan ketika siap untuk membuka avi
  mjpegStruct mjpegData = {0, 0, 0};
  const uint32_t dcNilaiSingkat = 0x63643030; // nilai dari penanda 00dc
  if (panggilanPertama) {
    pemutaranKeadaan.sTime = millis();
    pemutaranKeadaan.hTime = millis();
    pemutaranKeadaan.remainingBuff = false;
    pemutaranKeadaan.completedPlayback = false;
    pemutaranKeadaan.jumlahBingkai = 0;
    pemutaranKeadaan.remainingFrame = 0;
    pemutaranKeadaan.vidSize = 0;
    pemutaranKeadaan.buffOffset = 0;
    pemutaranKeadaan.wTimeTot = 1; // hindari pembagian dengan 0
    pemutaranKeadaan.fTimeTot = 1;
    pemutaranKeadaan.hTimeTot = 1;
    pemutaranKeadaan.tTimeTot = 1;
    pemutaranKeadaan.period = pdMS_TO_TICKS(pemutaranKeadaan.recFPSinterval);
    pemutaranKeadaan.lastWake = xTaskGetTickCount();
  }
  LOG_VRB("http send time %lu ms", millis() - pemutaranKeadaan.hTime);
  pemutaranKeadaan.hTimeTot += millis() - pemutaranKeadaan.hTime;
  uint32_t mWaktu = millis();
  if (!stopPlayback.load(std::memory_order_relaxed)) {
    // terus mengirim bingkai
    if (!pemutaranKeadaan.remainingBuff) {
      // beban lebih banyak data dari SD
      mWaktu = millis();
      // pindahkan bytes akhir untuk buffer mulai dalam kasus jpeg marker diakhir buffer
      memcpy(iSDbuffer, iSDbuffer + RAMSIZE, CHUNK_HDR);
      xSemaphoreTake(bacaSemafor, portMAX_DELAY); // tunggu untuk membaca dari kartu SD selesai
      pemutaranKeadaan.buffLen = pemutaranKeadaan.readLen;
      LOG_VRB("SD wait time %lu ms", millis() - mWaktu);
      pemutaranKeadaan.wTimeTot += millis() - mWaktu;
      mWaktu = millis();
      // buffer overlap dengan CHUNK_HDR untuk mencegah penanda jpeg menjadi split diantara buffer
      memcpy(iSDbuffer + CHUNK_HDR, iSDbuffer + RAMSIZE + CHUNK_HDR, pemutaranKeadaan.buffLen); // muat cluster baru dari buffer ganda
      LOG_VRB("memcpy took %lu ms for %u bytes", millis() - mWaktu, (unsigned int)pemutaranKeadaan.buffLen);
      pemutaranKeadaan.fTimeTot += millis() - mWaktu;
      pemutaranKeadaan.remainingBuff = true;
      if (pemutaranKeadaan.buffOffset > RAMSIZE) pemutaranKeadaan.buffOffset = 4; // khusus case, signmark tumpang tindih akhir dari buffer
      else pemutaranKeadaan.buffOffset = pemutaranKeadaan.jumlahBingkai ? 0 : CHUNK_HDR; // Hanya sebelum bingkai pertama
      xTaskNotifyGive(pemutaranPegangan); // bangun tugas untuk mendapatkan cluster - set bacaLen berikutnya
    }
    mWaktu = millis();
    if (!pemutaranKeadaan.remainingFrame) {
      // di awal dari jpeg bingkai marker
      uint32_t masukNilaiSingkat;
      memcpy(&masukNilaiSingkat, iSDbuffer + pemutaranKeadaan.buffOffset, 4);
      if (masukNilaiSingkat != dcNilaiSingkat) {
        // mencapai akhir dari bingkai ke stream
        mjpegData.buffLen = pemutaranKeadaan.buffOffset; // sisa dari jpeg terakhir
        mjpegData.buffOffset = 0; // Dari awal buff
        mjpegData.jpegSize = 0;
        stopPlayback.store(true, std::memory_order_relaxed);
        pemutaranKeadaan.completedPlayback = true;
        LOG_CMD("#SP"); // beritahu peramban
        return mjpegData;
      } else {
        // get ukuran bingkai jpeg
        uint32_t jpegSize;
        memcpy(&jpegSize, iSDbuffer + pemutaranKeadaan.buffOffset + 4, 4);
        pemutaranKeadaan.remainingFrame = jpegSize;
        pemutaranKeadaan.vidSize += jpegSize;
        pemutaranKeadaan.buffOffset += CHUNK_HDR; // lewati penanda
        mjpegData.jpegSize = jpegSize; // awal sinyal dari jpeg ke peladenWeb
        mWaktu = millis();
        // tunggu untuk menyesuaikan jeda tingkat bingkai untuk melanjutkan
        vTaskDelayUntil(&pemutaranKeadaan.lastWake, pemutaranKeadaan.period);
        LOG_VRB("frame timer wait %lu ms", millis() - mWaktu);
        pemutaranKeadaan.tTimeTot += millis() - mWaktu;
        pemutaranKeadaan.jumlahBingkai++;
        showProgress();
      }
    } else mjpegData.jpegSize = 0; // dalam bingkai
    // menentukan jumlah data yang akan dikirim ke peladenWeb
    if (pemutaranKeadaan.buffOffset > RAMSIZE) mjpegData.buffLen = 0; // kasus khusus
    else mjpegData.buffLen = (pemutaranKeadaan.remainingFrame > pemutaranKeadaan.buffLen - pemutaranKeadaan.buffOffset) ? pemutaranKeadaan.buffLen - pemutaranKeadaan.buffOffset : pemutaranKeadaan.remainingFrame;
    mjpegData.buffOffset = pemutaranKeadaan.buffOffset; // dari sini
    pemutaranKeadaan.remainingFrame -= mjpegData.buffLen;
    pemutaranKeadaan.buffOffset += mjpegData.buffLen;
    if (pemutaranKeadaan.buffOffset >= pemutaranKeadaan.buffLen) pemutaranKeadaan.remainingBuff = false;
  } else {
    // selesai, tutup berkas SD digunakan untuk streaming
    pemutaranBerkas.close();
    logLine();
    if (!pemutaranKeadaan.completedPlayback) LOG_INF("Force close playback");
    uint32_t playDurasi = (millis() - pemutaranKeadaan.sTime) / 1000;
    if (playDurasi == 0) playDurasi = 1; // Jaga jarak dari Division dengan nol.
    uint32_t totSibuk = pemutaranKeadaan.wTimeTot + pemutaranKeadaan.fTimeTot + pemutaranKeadaan.hTimeTot;
    LOG_INF("******** AVI playback stats ********");
    LOG_INF("Playback %s", aviBerkasNama);
    LOG_INF("Recorded FPS %u, duration %lu secs", pemutaranKeadaan.recFPS, pemutaranKeadaan.recDuration);
    if (playDurasi > 0) {
      LOG_INF("Playback FPS %0.1f, duration %lu secs", (float)pemutaranKeadaan.jumlahBingkai / playDurasi, playDurasi);
    } else {
      LOG_INF("Playback FPS 0.0, duration %lu secs", playDurasi);
    }
    LOG_INF("Number of frames: %u", pemutaranKeadaan.jumlahBingkai);
    vTaskDelay(pdMS_TO_TICKS(10)); // ijinkan waktu untuk menurunkan prioritas loging tugas untuk mengejar ketinggalan
    if (pemutaranKeadaan.jumlahBingkai > 0) {
      if (pemutaranKeadaan.wTimeTot > 0) {
        LOG_INF("Average SD read speed: %lu kB/s", ((pemutaranKeadaan.vidSize / pemutaranKeadaan.wTimeTot) * 1000) / 1024);
      } else {
        LOG_INF("Average SD read speed: 0 kB/s");
      }
      LOG_INF("Average frame SD read time: %lu ms", pemutaranKeadaan.wTimeTot / pemutaranKeadaan.jumlahBingkai);
      LOG_INF("Average frame processing time: %lu ms", pemutaranKeadaan.fTimeTot / pemutaranKeadaan.jumlahBingkai);
      LOG_INF("Average frame delay time: %lu ms", pemutaranKeadaan.tTimeTot / pemutaranKeadaan.jumlahBingkai);
      LOG_INF("Average http send time: %lu ms", pemutaranKeadaan.hTimeTot / pemutaranKeadaan.jumlahBingkai);
      uint32_t durasiTotal = totSibuk + pemutaranKeadaan.tTimeTot;
      if (durasiTotal > 0) {
        LOG_INF("Busy: %lu%%", std::min(100 * totSibuk / durasiTotal, (uint32_t)100));
      } else {
        LOG_INF("Busy: 0%%");
      }
      vTaskDelay(pdMS_TO_TICKS(10));
    }
    checkMemory();
    LOG_INF("*************************************\n");
    stopPlayback.store(false, std::memory_order_relaxed);
    apakahMemutar.store(false, std::memory_order_relaxed);
    mjpegData.buffLen = mjpegData.buffOffset = 0; // ujung sinyal dari jpeg
  }
  pemutaranKeadaan.hTime = millis();
  return mjpegData;
}

void stopPlaying(const char* reason) {
  if (apakahMemutar.load(std::memory_order_relaxed)) {
    // paksa hentikan sebarang yang sedang berjalan memutar
    stopPlayback.store(true, std::memory_order_relaxed);
    // tunggu sampai berhenti bersih, tapi mencegah loop tak terbatas
    uint32_t waktuKeluar = millis();
    while (jalankanPemutaran && (millis() - waktuKeluar < MAX_FRAME_WAIT)) {
      vTaskDelay(pdMS_TO_TICKS(10)); // Menyerah untuk mencegah reset WDT
    }
    if (jalankanPemutaran) {
      // belum ditutup, jadi paksa tutup
      jalankanPemutaran = false; // Hentikan pemutaran webserver
      xSemaphoreGive(bacaSemafor); // Jangan blokir tugas baca yang sudah menunggu
      vTaskDelay(pdMS_TO_TICKS(10)); // Dikurangi dari 200m untuk meminimalkan goncangan, cukup untuk saklar tugas
    }
    logLine();
    LOG_INF("Playback stopped: %s", reason);
    stopPlayback.store(false, std::memory_order_relaxed);
    apakahMemutar.store(false, std::memory_order_relaxed);
  }
}

static void playbackTask(void* parameter) {
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    readSD();
  }
  vTaskDelete(NULL);
}

/******************* Startup ********************/

static bool startSDtasks() {
  // tugas untuk mengelola operasi kartu SD
  // Ambil ukuran bingkai dan FPS awal dari konfigurasi
  sensor_t * s = esp_camera_sensor_get();
  s->set_framesize(s, (framesize_t)fsizePenunjuk);
  setFPS(FPS);
  xTaskCreateWithCaps(&playbackTask, "playbackTask", PLAYBACK_STACK_SIZE, NULL, PLAY_PRI, &pemutaranPegangan, STACK_MEM);
  xTaskCreate(&captureTask, "captureTask", CAPTURE_STACK_SIZE, NULL, CAPTURE_PRI, &peganganTangkap);
  if (peganganTangkap == NULL) {
    // Biasanya memori tidak cukup
    snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Insufficient memory, remove optional features");
    LOG_WRN("%s", awalSistemKegagalan);
    OTAprereq();
    return false;
  }
  debugMemory("startSDtasks");
  return true;
}

bool prepRecording() {
  // inisialisasi & persiapan untuk penangkapan AVI
  bacaSemafor = xSemaphoreCreateBinary();
  aviMutex = xSemaphoreCreateMutex();
  semaforGerakan = xSemaphoreCreateBinary();
  bingkaiSiapSemafor = xSemaphoreCreateBinary(); // Inisialisasikan objek-show-driven tunggu semaphore
  for (int i = 0; i < gambarAliran; i++) semaforBingkai[i] = xSemaphoreCreateBinary();
  reloadConfigs(); // aplikasikan konfigurasi kamera
  if (!startSDtasks()) return false;
#if INCLUDE_TINYML
  LOG_INF("%sUsing TinyML", mlGunakan ? "" : "Not ");
#endif

  if ((fs::LittleFSFS*)&STORAGE == &LittleFS) {
    // mencegah perekaman
    sdBebasRuangMode = 0;
    sdMinimumKartuBebasRuang = 0;
    jalankanPerekaman = false;
    sdLog = false;
    gunakanDeteksiGerak = false;
    LOG_WRN("Recording disabled as no SD card");
  } else {
    LOG_INF("To record new AVI, do one of:");
    LOG_INF("- press Start Recording on web page");
#if INCLUDE_PERIPH
    if (pirGunakan) {
      LOG_INF("- attach PIR to pin %u", pirPin);
      LOG_INF("- raise pin %u to 3.3V", pirPin);
    }
#endif
#if INCLUDE_I2C
    if (akselerometerGunakan) LOG_INF("- accelerometer movement");
#endif
    if (gunakanDeteksiGerak) LOG_INF("- move in front of camera");
  }
  logLine();
  debugMemory("prepRecording");
  return true;
}

bool waitForFrame() {
  // tunggu bingkai yang disimpan tersedia
  uint32_t waktuMulai = millis();
  jalankanSimpanBingkai = true;
  // Lebih suka acara-driven tunggu dengan waktu habis untuk mengurangi goncang dan beban CPU
  if (bingkaiSiapSemafor != NULL) {
    TickType_t batasWaktuKetukan = pdMS_TO_TICKS(MAX_FRAME_WAIT);
    if (xSemaphoreTake(bingkaiSiapSemafor, batasWaktuKetukan) == pdTRUE) {
      if (peringatanPenyanggaUkuranData > 0) return true;
    }
  } else {
    // Jatuh kembali ke delay polling jika semaphore tidak tersedia
    while (jalankanSimpanBingkai && (millis() - waktuMulai < MAX_FRAME_WAIT)) {
      vTaskDelay(pdMS_TO_TICKS(100));
    }
  }
  
  if (!jalankanSimpanBingkai && peringatanPenyanggaUkuranData > 0) return true;
  LOG_WRN("Unable to fetch image");
  return false;
}

void appShutdown() {
  timeLapse(NULL, true);
}

static void deleteTask(TaskHandle_t& iniTugasPegangan) {
  // hangs jika mencoba menghapus null Tangan Tugas ini
  if (iniTugasPegangan != NULL) vTaskDelete(iniTugasPegangan);
  iniTugasPegangan = NULL;
}

void endTasks() {
  for (int i = 0; i < jumlahAliran; i++) deleteTask(sustainPegangan[i]);
  deleteTask(peganganTangkap);
  deleteTask(pemutaranPegangan);
#if INCLUDE_TELEM
  deleteTask(peganganTelemetri);
#endif
#if INCLUDE_PERIPH
  deleteTask(peganganServo);
  deleteTask(tuasPegangan);
#if INCLUDE_DS18B20
  deleteTask(DS18B20handle);
#endif
#endif
#if INCLUDE_SMTP
  deleteTask(surelPegangan);
#endif
#if INCLUDE_FTP_HFS
  deleteTask(fsPegangan);
#endif
#if INCLUDE_TGRAM
  deleteTask(telegramPegangan);
#endif
#if INCLUDE_AUDIO
  deleteTask(peganganAudio);
#endif
  deleteTask(statusDataPeriksaPegangan);
    
  // Bersihkan semaphores untuk mencegah kebocoran sumber daya
  if (bingkaiSiapSemafor != NULL) {
    vSemaphoreDelete(bingkaiSiapSemafor);
    bingkaiSiapSemafor = NULL;
  }
}

void OTAprereq() {
  // bebas naik tempap space, atau crash esp32
  jalankanPemutaran = paksaRekam = false;
#if INCLUDE_PERIPH
  setStickTimer(false);
#endif
  stopPing();
  endTasks();
  esp_camera_deinit();
  vTaskDelay(pdMS_TO_TICKS(100));
}

#ifdef CAMERA_MODEL_DFRobot_FireBeetle2_ESP32S3
// Papan ini memiliki pasokan daya yang dapat diatur
// Pasang pustaka berikut
#include "DFRobot_AXP313A.h" // https://github.com/cdjq/DFRobot_AXP313A
DFRobot_AXP313A axp;

static bool camPower() {
  int pwrCobaLagi = 5;
  while (pwrCobaLagi--) {
    if (axp.begin() == 0) {
      axp.enableCameraPower(axp.eOV2640);
      return true;
    } else vTaskDelay(pdMS_TO_TICKS(1000));
  }
  LOG_ERR("Failed to power up camera");
  return false;
}

#else

static bool camPower() {
  // dummy
  return true;
}
#endif

static esp_err_t changeXCLK(camera_config_t config) {
  // sejak setup asli tidak membuat lebih dari 20MHz jam, kita melakukannya paksa
  if (config.xclk_freq_hz <= 20 * OneMHz) return ESP_OK;
  esp_err_t hasilOperasi = ESP_OK;
  // Deinitialize konfigurasi LEDC yang ada
  ledc_stop(LEDC_LOW_SPEED_MODE, config.ledc_channel, 0);
  vTaskDelay(pdMS_TO_TICKS(5));
  // Atur timer LEDC
  ledc_timer_config_t ledc_timer = {
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .duty_resolution = LEDC_TIMER_1_BIT,
    .timer_num = config.ledc_timer,
    .freq_hz = (uint32_t)config.xclk_freq_hz,
    .clk_cfg = LEDC_AUTO_CLK
  };
  hasilOperasi = ledc_timer_config(&ledc_timer);
  if (hasilOperasi != ESP_OK) {
    LOG_ERR("Failed to configure timer %s", espErrMsg(hasilOperasi));
    return hasilOperasi;
  }
  // Atur kanal LEDC
  ledc_channel_config_t ledc_channel = {
    .gpio_num = XCLK_GPIO_NUM,
    .speed_mode = LEDC_LOW_SPEED_MODE,
    .channel = config.ledc_channel,
    .intr_type = LEDC_INTR_DISABLE,
    .timer_sel = config.ledc_timer,
    .duty = 1,  // Siklus tugas 50% untuk resolusi 1-bit
    .hpoint = 0
  };
  hasilOperasi = ledc_channel_config(&ledc_channel);
  if (hasilOperasi != ESP_OK) {
    LOG_ERR("Failed to configure channel %s", espErrMsg(hasilOperasi));
    return hasilOperasi;
  }
  vTaskDelay(pdMS_TO_TICKS(200)); // Lembar data menyebutkan waktu stabilisasi kurang dari 300 ms. Di sini dipakai 200 ms.
  return hasilOperasi;
}

bool initCam() {
  // inisialisasi kamera tergantung pada model dan papan
  if (FRAMESIZE_INVALID != sizeof(dataBingkai) / sizeof(dataBingkai[0]))
    LOG_ERR("framesize_t entries %d != frameData entries %d", FRAMESIZE_INVALID, sizeof(dataBingkai) / sizeof(dataBingkai[0]));
  if (!camPower()) return false;
#if INCLUDE_I2C
  if (shareI2C(SIOD_GPIO_NUM, SIOC_GPIO_NUM)) {
    // jika dibagi, set kamera untuk digunakan bersama
    siodGpio = -1;
    siocGpio = -1;
  }
#endif

  // Ukuran PSRAM cache untuk menghindari multiple perangkat keras/register dibaca
  const size_t psramUkuranData = ESP.getPsramSize();

  // buffer size bergantung pada ukuran psram (2M, 4M atau 8M)
  // FRAMESIZE_QSXGA = 1MB, FRAMESIZE_UXGA = 375KB (as JPEG)
  // Model kamera Omnivision
  fSMaksimum = FRAMESIZE_SVGA; // 2M
  if (psramUkuranData > 5 * ONEMEG) fSMaksimum = FRAMESIZE_QSXGA; // 8M
  else if (psramUkuranData > 3 * ONEMEG) fSMaksimum = FRAMESIZE_UXGA; // 4M
#ifdef USE_PY260
  // Kamera PY260 memiliki ukuran bingkai yang berbeda
  fSMaksimum = (psramUkuranData > 5 * ONEMEG) ? FRAMESIZE_5MP : FRAMESIZE_HD;
#endif
  
  // Referensi data bingkai cache untuk menghindari pengindeksan array berulang
  const auto& infoBingkai = dataBingkai[fSMaksimum];
  
  // Sesuaikan ukuran penyangga dengan ukuran bingkai maksimum dalam esp32-camera/driver/cam_hal.c
  // Gunakan ukuran_t untuk mencegah integer overflow selama perkalian
  size_t dibutuhkanTampunganUkuranData = static_cast<size_t>(infoBingkai.frameWidth) * infoBingkai.frameHeight / 5;
  maksimumBingkaiTampunganUkuranData = maksimumPeringatanTampunganUkuranData = dibutuhkanTampunganUkuranData;
  
  if (alertBuffer == NULL) {
    alertBuffer = psramFound() ? static_cast<uint8_t*>(ps_malloc(maksimumPeringatanTampunganUkuranData)) : static_cast<uint8_t*>(malloc(maksimumPeringatanTampunganUkuranData));
    if (alertBuffer == NULL) {
      LOG_ERR("Failed to allocate alertBuffer (%u bytes)", static_cast<unsigned int>(maksimumPeringatanTampunganUkuranData));
      snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Memory allocation failed for alert buffer");
      return false;
    }
  }
  
  LOG_INF("Max frame size for %s PSRAM is %s ", fmtSize(psramUkuranData), infoBingkai.frameSizeStr);

  // kamera konfigurasi
  // nitialize-nol untuk mencegah perilaku yang tidak terdefinisi dari nilai sampah dalam daerah yang belum pernah ditandatangani
  camera_config_t config = {0};
  config.ledc_channel = LEDC_CHANNEL_1;
  config.ledc_timer = LEDC_TIMER_1;
  config.pin_d0 = Y2_GPIO_NUM;
  config.pin_d1 = Y3_GPIO_NUM;
  config.pin_d2 = Y4_GPIO_NUM;
  config.pin_d3 = Y5_GPIO_NUM;
  config.pin_d4 = Y6_GPIO_NUM;
  config.pin_d5 = Y7_GPIO_NUM;
  config.pin_d6 = Y8_GPIO_NUM;
  config.pin_d7 = Y9_GPIO_NUM;
  config.pin_xclk = XCLK_GPIO_NUM;
  config.pin_pclk = PCLK_GPIO_NUM;
  config.pin_vsync = VSYNC_GPIO_NUM;
  config.pin_href = HREF_GPIO_NUM;
  config.pin_sccb_sda = siodGpio;
  config.pin_sccb_scl = siocGpio;
  config.pin_pwdn = PWDN_GPIO_NUM;
  config.pin_reset = RESET_GPIO_NUM;
  config.xclk_freq_hz = xclkMhz * OneMHz;
  config.pixel_format = PIXFORMAT_JPEG;
  config.grab_mode = CAMERA_GRAB_LATEST;
  // init dengan spesifikasi tinggi untuk pre-alokasi buffer yang lebih besar
  config.fb_location = CAMERA_FB_IN_PSRAM;
  config.frame_size = fSMaksimum;
  config.jpeg_quality = 12;
  config.fb_count = CAMERA_FB_COUNT;
  config.sccb_i2c_port = 0; // menggunakan I2C 0. untuk memastikan port apa yang kita gunakan.

#if defined(CAMERA_MODEL_ESP_EYE)
  pinMode(13, INPUT_PULLUP);
  pinMode(14, INPUT_PULLUP);
#endif

  // init kamera
  esp_err_t galat = ESP_FAIL;
  uint8_t retries = 2;
  while (retries && galat != ESP_OK) {
    galat = esp_camera_init(&config);
    if (galat == ESP_OK) galat = changeXCLK(config);
    if (galat != ESP_OK) {
      // cycle daya kamera, isian pin tersambung
#if (defined(PWDN_GPIO_NUM)) && (PWDN_GPIO_NUM > -1) // kedua pemeriksaan dibutuhkan. jika mengirim -1 ke digitalWrite, dapat menyebabkan kecelakaan.
      digitalWrite(PWDN_GPIO_NUM, 1);
      vTaskDelay(pdMS_TO_TICKS(100));
      digitalWrite(PWDN_GPIO_NUM, 0);
      vTaskDelay(pdMS_TO_TICKS(100));
#else
      vTaskDelay(pdMS_TO_TICKS(200));
#endif
      retries--;
    }
  }
  setLamp(DevStatus::STARTING);
  if (galat != ESP_OK) {
    snprintf(simpanDataKegagalan, SF_LEN, "Camera init error 0x%X:%s on %s", galat, espErrMsg(galat), CAM_BOARD); // Mobil sprintf yang tidak aman dengan bounded snprintf.
  }
  return galat == ESP_OK ? true : false;
}

bool prepCam() {
#if INCLUDE_DRONE
  // dalam mode drone, rekaman dashcam kontinu diaktifkan
  // Aktifkan perekaman kontinu
  selangWaktuAktif = gunakanDeteksiGerak = false;
  if (!dasborKameraAktif) dasborKameraAktif = 2; // terapkan rekaman 2 menit baku bila tidak dispesifikasikan
  warnaKedalaman = GRAYSCALE_BYTES;
#endif

  bool hasilOperasi = true;
  uint16_t PID = 0;
  sensor_t* s = esp_camera_sensor_get();
  if (s == NULL) snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Failed to access camera data on %s", CAM_BOARD);
  else {
    PID = s->id.PID;
    switch (PID) {
      case (OV2640_PID):
        strlcpy(modelKamera, "OV2640", sizeof(modelKamera)); // Digantikan dengan strcpy tidak aman dengan strillpy terikat.
        break;
      case (OV3660_PID):
        strlcpy(modelKamera, "OV3660", sizeof(modelKamera)); // Digantikan dengan strcpy tidak aman dengan strillpy terikat.
        break;
      case (OV5640_PID): {
        strlcpy(modelKamera, "OV5640", sizeof(modelKamera)); // Digantikan dengan strcpy tidak aman dengan strillpy terikat.
#if INCLUDE_AF
        // Aktifkan fokus otomatis OV5640 bila tersedia. Lihat https://github.com/0015/ESP32-OV5640-AF
        ov5640AF.start(s);
        uint8_t hasilOperasi = ov5640AF.focusInit();
        if (hasilOperasi == 0) hasilOperasi = ov5640AF.autoFocusMode();
        if (hasilOperasi == 0) LOG_INF("OV5640 Auto Focus available");
        else LOG_WRN("OV5640 Auto Focus fail: %u", hasilOperasi);
#endif
        break;
      }
      case (MEGA_CCM_PID):
        strlcpy(modelKamera, "PY260", sizeof(modelKamera)); // Digantikan dengan strcpy tidak aman dengan strillpy terikat.
        break;
      default:
        // tidak dikenali
        // Sediakan 16 bita untuk PID heksadesimal dan penutup teks
        snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Camera PID=0x%X not recognised", PID);
        hasilOperasi = false;
        break;
    }
    
    if (hasilOperasi) {
      // Terapkan ukuran bingkai dari konfigurasi
      char fsizePenunjukTeks[8] = {0}; // Ukuran penyangga standar untuk mencegah parsing overflow.
      if (retrieveConfigVal("framesize", fsizePenunjukTeks)) {
        int terurai_UkuranData = 0;
        auto hasilOperasi = std::from_chars(fsizePenunjukTeks, fsizePenunjukTeks + sizeof(fsizePenunjukTeks), terurai_UkuranData);
        if (hasilOperasi.ec == std::errc{} && hasilOperasi.ptr > fsizePenunjukTeks) {
          if (terurai_UkuranData >= 0 && terurai_UkuranData < FRAMESIZE_INVALID) {
            s->set_framesize(s, static_cast<framesize_t>(terurai_UkuranData));
          } else {
            s->set_framesize(s, FRAMESIZE_VGA);
            LOG_WRN("Config framessize %d out of bounds, default to VGA", terurai_UkuranData);
          }
        } else {
          s->set_framesize(s, FRAMESIZE_VGA);
          LOG_WRN("Parse failed for config framesize, default to VGA");
        }
      } else {
        s->set_framesize(s, FRAMESIZE_VGA);
      }

      // model koreksi spesifik
      if (PID == OV3660_PID) {
        // sensor awal dibalik vertikal dan warna agak jenuh
        s->set_vflip(s, 1); // Putar balik.
        s->set_brightness(s, 1); // up kecerahan hanya sedikit
        s->set_saturation(s, -2); // Turunkan saturasi
      }

  #if defined(CAMERA_MODEL_M5STACK_WIDE) || defined(CAMERA_MODEL_M5STACK_ESP32CAM)
      s->set_vflip(s, 1);
      s->set_hmirror(s, 1);
  #endif

  #if defined(CAMERA_MODEL_ESP32S3_EYE)
      s->set_vflip(s, 1);
  #endif
      hasilOperasi = true;
    }
    
    // periksa data kamera dapat diakses dan ijinkan sensor AEC/AWB untuk menetap
    if (hasilOperasi) {
      // Buang beberapa bingkai pertama untuk memungkinkan paparan otomatis dan keseimbangan putih untuk menetap.
      // OV2640 dan sensor sejenis memerlukan sekitar 1–2 detik. Ambil tiga bingkai dengan jeda singkat.
      const uint8_t pemanasanBingkaiTotal = 3;
      camera_fb_t* penampungBingkai = NULL;
      
      for (uint8_t i = 0; i < pemanasanBingkaiTotal; ++i) {
        penampungBingkai = esp_camera_fb_get();
        if (penampungBingkai != NULL) {
          esp_camera_fb_return(penampungBingkai);
          penampungBingkai = NULL;
          // Jeda kecil untuk mengijinkan ISP sensor untuk menyesuaikan AEC/AWB
          vTaskDelay(pdMS_TO_TICKS(150));
        } else {
          LOG_WRN("Camera warmup frame %d failed to grab", i + 1);
          break; // Jika gagal, cek terakhir akan menangkapnya
        }
      }

      // Bingkai validasi akhir
      penampungBingkai = esp_camera_fb_get();
      if (penampungBingkai == NULL) {
        // biasanya sebuah perangkat keras kamera / kesalahan kabel pita
        snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Camera model %s failed to get camera frame - check camera hardware", modelKamera);
        hasilOperasi = false;
      } else {
        esp_camera_fb_return(penampungBingkai);
        penampungBingkai = NULL;
        hasilOperasi = true;
        LOG_INF("Camera model %s ready @ %uMHz (AEC/AWB settled)", modelKamera, xclkMhz);
        if (selangWaktuAktif) dasborKameraAktif = 0;
        if (dasborKameraAktif) {
          selangWaktuAktif = gunakanDeteksiGerak = false; // non-aktifkan time lapse dan rekaman gerak
          // Cast ke uint32_t untuk mencegah potensi integer overflow
          limitBingkai = static_cast<uint32_t>(FPS) * dasborKameraAktif * 60; // limitBingkai tidak berubah bila FPS kemudian berubah tanpa restart
          if (limitBingkai > batasBingkai) {
            limitBingkai = batasBingkai;
            LOG_WRN("Max continuous recording time interval is %d mins", limitBingkai / FPS / 60);
          } else {
            LOG_INF("Do continuous recording at %d min intervals", dasborKameraAktif);
          }
          paksaRekam = true;
        } else {
          limitBingkai = batasBingkai;
        }
      }
    }
  }
  debugMemory("prepCam");
  return hasilOperasi;
}

#else

// dummies
void appShutdown() {}
void OTAprereq() {}
uint8_t setFPSlookup(uint8_t nilaiSingkat) {return 0;}

#endif // AUXILIARY
