/*
Gunakan periferal I2S untuk masukan mikrofon dan keluaran penguat.
Mikrofon I2S dan penguat dapat berbagi pewaktu. Samakan micSckPin dengan
mampBckIo dan micSWsPin dengan mampSwsIo. Mikrofon PDM memakai pin terpisah.
Untuk interkom, aktifkan penguat dan petakan pin di pengaturan audio.
Izinkan mikrofon melalui sistem operasi dan peramban. Aktifkan hanya saat
berbicara. Gunakan HTTPS agar peramban dapat mengakses mikrofon.

s60sc 2024
*/

#include "appGlobals.h"

#if INCLUDE_AUDIO 

#include <ESP_I2S.h>
I2SClass I2Spdm;
I2SClass I2Sstd;

// Pada ESP32, hanya I2S1 tersedia dengan kamera
i2s_port_t MIC_CHAN = I2S_NUM_1;
i2s_port_t AMP_CHAN = I2S_NUM_0;

static bool gunakanMic = false; // esp mic tersedia
bool sisaMic = false; // gunakan browser mic (pen tergantung pada aplikasi)
static bool ampGunakan = false; // apakah ep amp / speaker tersedia
bool spkrSisa = false; // gunakan speaker peramban
std::atomic<bool> berhentiAudio = false;
static bool perekamanMic = false;

// Perangkat I2S
bool I2Smic; // benar jika I2S, salah jika PDM
// I2S SCK dan I2 SCLK dapat berbagi pin yang sama
// I2S WS dan I2 S LRCLK dapat berbagi pin yang sama

// I2S eksternal Microphone pin
// INMP441 I2S microphone pinout, kontect L/R ke GND untuk kanal kiri
// MP34DT01 pinout mikrofon PDM, hubungkan SEL ke GND untuk kanal kiri
int micSckPin = -1; // I2S SCK
int micSWsPin = -1; // I2S WS, PDM CLK
int micSdPin = -1;  // I2S SD, PDM DAT

// Pin penguat I2S
// MAX98357A 
// SD tinggalkan sebagai mono (tak terhubung)
// Gain: 100k ke GND bekerja, tidak langsung ke GNC. Tidak terhubung adalah 9 dB
// Gunakan 5V power supply
int mampBckIo = -1; // I2S BCLK atau SCK
int mampSwsIo = -1;  // I2S LRCLK atau WS
int mampSdIo = -1;   // I2S DIN

int ampBatasWaktu = 1000; // ms untuk amp tulis diabaikan jika tidak ada keluaran
uint32_t SAMPLE_RATE = 16000;  // laju audio dalam Hz
int penguatanMic = 0;  // microphone gain 0 mati 
int8_t ampVolume = 0; // amplifier faktor volume 0 mati

TaskHandle_t peganganAudio = NULL;

static int sampelTotalTotal = 0;
static const uint8_t sampleWidth = sizeof(int16_t);
const size_t bitaSampel = DMA_BUFF_LEN * sampleWidth;
int16_t* penyanggaSampel = NULL;
static uint8_t* wsPenyangga = NULL;
static size_t wsPenyanggaPanjang = 0;

// Event-driven tunggu semaphore untuk menggantikan jajak pendapat yang tetap untuk masukan mic peramban
static SemaphoreHandle_t wsAudioSiapSemafor = NULL;

uint8_t* penyanggaAudio = NULL; // masukan mic distreamir ke NVR atau RTSP
size_t bitaAudio = 0; 

static const char* daftarLabelMic[2] = {"PDM", "I2S"};

#ifdef CONFIG_IDF_TARGET_ESP32S3
#define psramMax (ONEMEG * 6)
#else
#define psramMax (ONEMEG * 2)
#endif
#ifdef ISCAM
bool AudActive = false; // apakah menampilkan fitur audio
static File wavBerkas;
#endif
#ifdef ISVC
uint8_t* recAudioPenyangga = NULL;
size_t recAudioBita = 0; 
#endif
static uint8_t wavKepala[WAV_HDR_LEN] = { // Templat header WAV
  0x52, 0x49, 0x46, 0x46, 0x00, 0x00, 0x00, 0x00, 0x57, 0x41, 0x56, 0x45, 0x66, 0x6D, 0x74, 0x20,
  0x10, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x11, 0x2B, 0x00, 0x00, 0x11, 0x2B, 0x00, 0x00,
  0x02, 0x00, 0x10, 0x00, 0x64, 0x61, 0x74, 0x61, 0x00, 0x00, 0x00, 0x00,
};

void applyVolume() {
  // menentukan pengaturan volume yang diperlukan
  int8_t penyesuaianVolume = ampVolume * 2; // gunakan pengaturan halaman web
#ifdef ISVC
  penyesuaianVolume = checkPotVol(penyesuaianVolume);  // gunakan pengaturan protentiometer bila tersedia
#endif
  if (penyesuaianVolume) {
    // meningkatkan atau mengurangi volume, 6 adalah kesatuan eg titik tengah pot / slider web
    penyesuaianVolume = penyesuaianVolume > 5 ? penyesuaianVolume - 5 : penyesuaianVolume - 7; 
    // gunakan kontrol volume ke sampel
    for (int i = 0; i < DMA_BUFF_LEN; i++) {   
      // gunakan kontrol volume 
      penyanggaSampel[i] = penyesuaianVolume < 0 ? penyanggaSampel[i] / abs(penyesuaianVolume) : constrain((int32_t)penyanggaSampel[i] * penyesuaianVolume, SHRT_MIN, SHRT_MAX);
    }
  } // matikan volume lain
}

static bool setupMic() {
  bool hasilOperasi;
  if (micSckPin < 0 && I2Smic) {
    LOG_WRN("Switching to PDM mic setup as I2S SCK pin not defined");
    I2Smic = false;
    updateConfigVect("mtype", "0");
  }
  if (I2Smic) {
    // Mik I2S dan I2 S amp dapat berbagi kanal I2SA yang sama
    I2Sstd.setPins(micSckPin, micSWsPin, mampSdIo, micSdPin, -1); // BCLK/SCK, LRCLK/WS, SDOUT, SDIN, MCLK
    hasilOperasi = I2Sstd.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  } else {
    // Mic PDM perlu saluran terpisah ke I2S
    I2Spdm.setPinsPdmRx(micSWsPin, micSdPin);
    hasilOperasi = I2Spdm.begin(I2S_MODE_PDM_RX, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  }
  return hasilOperasi;
}

static bool setupAmp() {
  bool hasilOperasi = true;
  if (!gunakanMic || !I2Smic) {
    // Jika belum dijalankan oleh setupMic()
    I2Sstd.setPins(mampBckIo, mampSwsIo, mampSdIo, -1, -1); // BCLK/SCK, LRCLK/WS, SDOUT, SDIN, MCLK
    hasilOperasi = I2Sstd.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO, I2S_STD_SLOT_LEFT);
  } // Sudah dijalankan oleh setupMic()
  return hasilOperasi;
}

void closeI2S() {
  I2Sstd.end();
  I2Spdm.end();
}

static void applyMicGain(size_t bitaBaca) {
  // ubah mik esp mendapatkan dengan faktor yang diperlukan menggunakan matematika integer
  int sampelTotal = bitaBaca / sampleWidth;
  int penguatanLangkah = penguatanMic - MIC_GAIN_CENTER;
  if (penguatanLangkah == 0 || sampelTotal <= 0) return;

  if (penguatanLangkah > 0) {
    // Kalikan dengan satu yang digeser ke kiri sesuai penguatan. Batasi besar pergeseran.
    int shift = penguatanLangkah;
    if (shift > 8) shift = 8; // batasi amplification maksimum (adjust sebagai sesuai)
    for (int i = 0; i < sampelTotal; i++) {
      int32_t v = (int32_t)penyanggaSampel[i] * (1 << shift);
      penyanggaSampel[i] = (int16_t)constrain(v, SHRT_MIN, SHRT_MAX);
    }
  } else {
    // negative steps -> divide
    int rshift = -penguatanLangkah;
    if (rshift > 8) rshift = 8;
    for (int i = 0; i < sampelTotal; i++) {
      penyanggaSampel[i] = (int16_t)((int32_t)penyanggaSampel[i] >> rshift);
    }
  }
}

static size_t espMicInput() {
  // baca esp mic
  size_t bitaBaca = 0;
  if (gunakanMic) {
    bitaBaca = I2Smic ? I2Sstd.readBytes((char*)penyanggaSampel, bitaSampel) : I2Spdm.readBytes((char*)penyanggaSampel, bitaSampel);
    applyMicGain(bitaBaca);
  }
  return bitaBaca;
}

size_t updateWavHeader() {
  // perbarui header wav
  uint32_t bitaData = (uint32_t)sampelTotalTotal * (uint32_t)sampleWidth;
  uint32_t wavBerkasUkuranData = bitaData ? bitaData + WAV_HDR_LEN - 8 : 0; // ukuran berkas wav tidak termasuk header potongan
  memcpy(wavKepala+4, &wavBerkasUkuranData, 4);
  memcpy(wavKepala+24, &SAMPLE_RATE, 4); // Laju cuplikan
  uint32_t bitaTunggalLaju = SAMPLE_RATE * sampleWidth; // Laju byte (SmampleRate * NumCnels * BitsPerSample/8)
  memcpy(wavKepala+28, &bitaTunggalLaju, 4); 
  memcpy(wavKepala+WAV_HDR_LEN-4, &bitaData, 4); // ukuran data wav
  if (penyanggaAudio) memcpy(penyanggaAudio, wavKepala, WAV_HDR_LEN);
  return bitaData;
}

/*********************************************************************/

#ifdef ISVC

static size_t micInput() {
  // mendapatkan masukan dari browser mic atau esp mic
  size_t bitaBaca = (sisaMic) ? wsPenyanggaPanjang : espMicInput();
  if (bitaBaca && sisaMic) {
    // masukan peramban mikrofon ganda
    size_t salinPanjang = bitaBaca;
    if (salinPanjang > MAX_PAYLOAD_LEN) salinPanjang = MAX_PAYLOAD_LEN;
    memcpy(penyanggaSampel, wsPenyangga, salinPanjang);
    wsPenyanggaPanjang = 0;
    applyMicGain(salinPanjang);
  } else if (sisaMic) {
    // Didorong-maltal menunggu data mic peramban, menggantikan penundaan yang tetap
    if (wsAudioSiapSemafor != NULL) {
      xSemaphoreTake(wsAudioSiapSemafor, pdMS_TO_TICKS(20));
    } else {
      delay(20); // Mundur dengan aman
    }
    // Evaluasi ulang setelah menunggu
    bitaBaca = wsPenyanggaPanjang;
    if (bitaBaca) {
      size_t salinPanjang = bitaBaca > MAX_PAYLOAD_LEN ? MAX_PAYLOAD_LEN : bitaBaca;
      memcpy(penyanggaSampel, wsPenyangga, salinPanjang);
      wsPenyanggaPanjang = 0;
      applyMicGain(salinPanjang);
    }
  }
  return bitaBaca;
}

void browserMicInput(uint8_t* wsPesan, size_t wsPesanPanjang) {
  // masukan dari peramban mic melalui websocket
  if (!sisaMic || wsPesanPanjang == 0 || wsPesanPanjang > MAX_PAYLOAD_LEN) return;
  if (wsPenyanggaPanjang == 0) {
    // salin masukan peramban mic ke penyanggaSampel untuk amp
    memcpy(wsPenyangga, wsPesan, wsPesanPanjang);
    wsPenyanggaPanjang = wsPesanPanjang;
    // Bangunkan tugas audio yang menunggu data mikrofon peramban
    if (wsAudioSiapSemafor != NULL) {
      // Catatan: Jika fungsi ini pernah dipanggil dari ISR, gunakan xSemaphoreGiveFrithISR saja
      xSemaphoreGive(wsAudioSiapSemafor);
    }
  }
}

static void ampOutput(size_t bitaBaca = bitaSampel) {
  // keluaran ke amplifier, aplikasikan penyaringan dan volume yang diperlukan
  applyFilters();
  if (spkrSisa) wsAsyncSendBinary((uint8_t*)penyanggaSampel, bitaBaca); // speaker peramban
  else if (ampGunakan) I2Sstd.write((uint8_t*)penyanggaSampel, bitaBaca); // ep amp speaker
  if (!bitaAudio && penyanggaAudio) {
    // isi buffer audio untuk dikirim ke RTSP
    memcpy(penyanggaAudio, penyanggaSampel, bitaBaca);
    bitaAudio = bitaBaca;
  }
  displayAudioLed(penyanggaSampel[0]);
}

static void passThru() {
  // putar buffer dari mic langsung ke amp
  size_t bitaBaca = micInput();
  if (bitaBaca) ampOutput(bitaBaca);
}

static void makeRecording() {
  if (psramFound()) {
    LOG_INF("Recording ...");
    recAudioBita = WAV_HDR_LEN; // tinggalkan spasi untuk header gelombang
    wsPenyanggaPanjang = 0;
    while (recAudioBita < psramMax) {
      size_t bitaBaca = micInput();
      if (bitaBaca) {
        // mencegah overflow recaAudioBuffer
        size_t tersisa = psramMax - recAudioBita;
        size_t keSalin = bitaBaca <= tersisa ? bitaBaca : tersisa;
        memcpy(recAudioPenyangga + recAudioBita, penyanggaSampel, keSalin);
        recAudioBita += keSalin;
        if (keSalin < bitaBaca) {
          LOG_WRN("PSRAM full while recording, truncating");
          break;
        }
      }
      if (berhentiAudio.load(std::memory_order_relaxed)) break;
    } // psram penuh
    bool dihentikan = berhentiAudio.load(std::memory_order_relaxed);
    wsAsyncSendText("#R1"); 
    sampelTotalTotal = (recAudioBita  - WAV_HDR_LEN) / sampleWidth;
    LOG_INF("%s recording of %d samples", dihentikan ? "Stopped" : "Finished",  sampelTotalTotal);
    berhentiAudio.store(true, std::memory_order_relaxed);
  } else LOG_WRN("PSRAM needed to record and play");
}

static void playRecording() {
  if (psramFound() && recAudioPenyangga) {
    LOG_INF("Playing %d samples, initial volume: %d", sampelTotalTotal, ampVolume); 
    for (int i = WAV_HDR_LEN; i < sampelTotalTotal * sampleWidth; i += bitaSampel) { 
      memcpy(penyanggaSampel, recAudioPenyangga+i, bitaSampel);
      ampOutput();
      if (berhentiAudio.load(std::memory_order_relaxed)) break;
    }
    bool dihentikan = berhentiAudio.load(std::memory_order_relaxed);
    wsAsyncSendText("#P1"); 
    LOG_INF("%s playing of %d samples", dihentikan ? "Stopped" : "Finished", sampelTotalTotal);
    berhentiAudio.store(true, std::memory_order_relaxed);
  } else LOG_WRN("PSRAM needed to record and play");
}

static void VCactions() {
  // permintaan pengguna aksi
  berhentiAudio.store(false, std::memory_order_relaxed);
  closeI2S();
  prepAudio();
  setupFilters();

  // Enumerasi audioAction ada di appGlobals.h
  switch (THIS_ACTION.load(std::memory_order_relaxed)) {
    case RECORD_ACTION:
      if (sisaMic) wsAsyncSendText("#M1");
      if (gunakanMic || sisaMic) makeRecording();
    break;
    case PLAY_ACTION:
      // terus sampai berhenti
      if (ampGunakan || spkrSisa || audioRtsp) playRecording(); // putar rekaman sebelumnya
    break;
    case PASS_ACTION:
      if (ampGunakan || spkrSisa || audioRtsp) {
        if (sisaMic) wsAsyncSendText("#M1");
        LOG_INF("Passthru started");
        wsPenyanggaPanjang = 0;
        while (!berhentiAudio.load(std::memory_order_relaxed)) passThru();
        LOG_INF("Passthru stopped"); 
      }
    break;
    default: 
    break;
  }
  displayAudioLed(0);
  xSemaphoreGive(audioSemaphore);
}

#endif

/*****************************************************************/

#ifdef ISCAM

void browserMicInput(uint8_t* wsPesan, size_t wsPesanPanjang) {
  // masukan dari mic peramban melalui websocket, kirim ke ep
  if (!sisaMic || wsPesanPanjang == 0 || wsPesanPanjang > MAX_PAYLOAD_LEN) return;
  if (wsPenyanggaPanjang == 0) {
    size_t salinPanjang = wsPesanPanjang <= MAX_PAYLOAD_LEN ? wsPesanPanjang : MAX_PAYLOAD_LEN;
    memcpy(wsPenyangga, wsPesan, salinPanjang);
    int8_t penyesuaianVolume = ampVolume * 2; // gunakan pengaturan halaman web
    if (penyesuaianVolume) {
      // peningkatan atau kurangi volume, 6 adalah titik tengah kesatuan dari slider web
      penyesuaianVolume = penyesuaianVolume > 5 ? penyesuaianVolume - 5 : penyesuaianVolume - 7; 
      // gunakan kontrol volume ke sampel
      int16_t* wsPenunjuk = (int16_t*) wsPenyangga;
      for (int i = 0; i < (int)(salinPanjang / sizeof(int16_t)); i++) {
        // gunakan kontrol volume 
        wsPenunjuk[i] = penyesuaianVolume < 0 ? wsPenunjuk[i] / abs(penyesuaianVolume) : constrain((int32_t)wsPenunjuk[i] * penyesuaianVolume, SHRT_MIN, SHRT_MAX);
      }
    }
    I2Sstd.write(wsPenyangga, salinPanjang);
    wsPenyanggaPanjang = 0;
  }
}    

void startAudioRecord() {
  // Dipanggil oleh openAvi() dalam mjpeg2sd.cpp
  // mulai rekaman audio dan tulis rekaman audio ke kartu SD sebagai berkas WAV 
  // dikombinasikan ke berkas AVI sebagai saluran PCM di FTP upload atau peramban unduh
  // sehingga dapat dibaca oleh media players
  if (gunakanMic && penguatanMic) {
      wavBerkas = STORAGE.open(WAVTEMP, FILE_WRITE);
      wavBerkas.write(wavKepala, WAV_HDR_LEN); 
      perekamanMic = true;
      sampelTotalTotal = 0;
  } else {
    perekamanMic = false;
    LOG_WRN("No ESP mic defined or mic is off");
  }
}

void finishAudioRecord(bool apakahValid) {
  // Dipanggil oleh closeAvi() dalam mjpeg2sd.cpp
  if (perekamanMic) {
    // selesaikan rekaman dan simpan bila valid
    perekamanMic = false; 
    if (apakahValid) {
      size_t bitaData = updateWavHeader();
      wavBerkas.seek(0, SeekSet); // awal berkas
      wavBerkas.write(wavKepala, WAV_HDR_LEN); // overwrite header baku
      wavBerkas.close();  
      LOG_INF("Captured %d audio samples with gain factor %i", sampelTotalTotal, penguatanMic - MIC_GAIN_CENTER);
      LOG_INF("Saved %s to SD for %s", fmtSize(bitaData + WAV_HDR_LEN), WAVTEMP);
    }
  }
}

static void camActions() {
  // terapkan masukan esp mic ke keluaran yang diperlukan
  while (true) {
    size_t bitaBaca = 0;
    if (perekamanMic || !bitaAudio || spkrSisa) {
      bitaBaca = espMicInput(); // load penyanggaSampel
    }
    
    if (bitaBaca) {
      if (perekamanMic) {
        // rekaman mic masukan ke SD
        wavBerkas.write((uint8_t*)penyanggaSampel, bitaBaca);
        sampelTotalTotal += bitaBaca / sampleWidth; 
      }
      if (!bitaAudio && penyanggaAudio) {
        // isi penyanggaAudio untuk dikirim ke NVR
        memcpy(penyanggaAudio, penyanggaSampel, bitaBaca);
        bitaAudio = bitaBaca;
        // Beri tahu audioStream dalam streamServer.cpp bahwa data siap
        if (audioSiapSemafor != NULL) {
          xSemaphoreGive(audioSiapSemafor);
        }
      }
      // Interkom esp mic ke speaker peramban
      if (spkrSisa) wsAsyncSendBinary((uint8_t*)penyanggaSampel, bitaBaca);
    } else {
      // Hasil minimal untuk mencegah WDT mereset dan CPU kelaparan jika I2S kembali 0
      vTaskDelay(pdMS_TO_TICKS(1));
    }
  }
}

#endif

/************************************************************************/

void setI2Schan(int pilihanChan) {
  // Pilih port I2S mikrofon. Penguat memakai port lainnya.
  if (pilihanChan) {
    MIC_CHAN = I2S_NUM_1;
    AMP_CHAN = I2S_NUM_0;
  } else {
    MIC_CHAN = I2S_NUM_0;
    AMP_CHAN = I2S_NUM_1;
  }
}

static void predefPins() {
char suaraPin[3];
#if defined(I2S_SD)
  sprintf(suaraPin, "%d", I2S_SD);
  updateStatus("micSdPin", suaraPin);
  sprintf(suaraPin, "%d", I2S_WS);
  updateStatus("micSWsPin", suaraPin);
  sprintf(suaraPin, "%d", I2S_SCK);
  updateStatus("micSckPin", suaraPin);
#endif
#if defined(I2S_BCLK)
  sprintf(suaraPin, "%d", I2S_BCLK);
  updateStatus("mampBckIo", suaraPin);
  sprintf(suaraPin, "%d", I2S_LRCLK);
  updateStatus("mampSwsIo", suaraPin);
  sprintf(suaraPin, "%d", I2S_DIN);
  updateStatus("mampSdIo", suaraPin);
#endif

  I2Smic = micSckPin == -1 ? false : true;

#ifdef CONFIG_IDF_TARGET_ESP32S3
  MIC_CHAN = I2S_NUM_0;
#endif
}

static void audioTask(void* parameter) {
  // loops ke layanan setiap persyaratan untuk pemrosesan audio
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
#ifdef ISCAM
    camActions(); // berjalan terus-menerus
#endif
#ifdef ISVC
    VCactions(); // berjalan sekali
#endif
  }
  vTaskDelete(NULL);
}

void prepAudio() {
  // VC menggunakan tugas audio untuk semua aktivitas
  // Cam menggunakan tugas audio untuk mikrofon dan interkom tugas untuk amplifier
#ifdef ISCAM
  predefPins();
#endif
  if (!sisaMic) {
    if (MIC_CHAN == I2S_NUM_1 && !I2Smic) LOG_WRN("Only I2S devices supported on I2S_NUM_1");
    else {
      if (micSdPin <= 0) LOG_WRN("Microphone pins not defined");
      else {
        gunakanMic = setupMic(); 
        if (gunakanMic) LOG_INF("Sound capture is available using %s mic on I2S%i with gain %d", daftarLabelMic[I2Smic], MIC_CHAN, penguatanMic);
        else LOG_WRN("Unable to start ESP mic");
      }
    }
  }
  if (!spkrSisa) {
    if (mampSdIo <= 0) LOG_WRN("Amplifier pins not defined");
    else {
      ampGunakan = setupAmp();
      if (ampGunakan) LOG_INF("Speaker output is available using I2S amp on I2S%i with vol %d", AMP_CHAN, ampVolume);
      else LOG_WRN("Unable to start ESP amp");
    }
  }
  
  if (penyanggaSampel == NULL) penyanggaSampel = (int16_t*)malloc(bitaSampel);
  if (wsPenyangga == NULL) wsPenyangga = (uint8_t*)malloc(MAX_PAYLOAD_LEN);
  if (penyanggaAudio == NULL && psramFound()) penyanggaAudio = (uint8_t*)ps_malloc(bitaSampel);
#ifdef ISVC
  if (recAudioPenyangga == NULL && psramFound()) recAudioPenyangga = (uint8_t*)ps_malloc(psramMax + (sizeof(int16_t) * DMA_BUFF_LEN));
  // VC masih dapat menggunakan tugas audio tanpa esp mic atau amp
  if (!gunakanMic && !ampGunakan) LOG_WRN("Only browser mic and speaker can be used");
#endif
#ifdef ISCAM
  wsPenyanggaPanjang = 0;
  // Tugas audio hanya diperlukan untuk mendapatkan mikrofon
  if (!gunakanMic) return;
#endif

  // Inisialisasikan objek-show-driven tunggu semaphores
  if (wsAudioSiapSemafor == NULL) {
    wsAudioSiapSemafor = xSemaphoreCreateBinary();
  }
  // Semafor kesiapan audio bersifat global agar bisa digunakan streamServer.cpp
  if (peganganAudio == NULL) xTaskCreateWithCaps(audioTask, "audioTask", AUDIO_STACK_SIZE, NULL, AUDIO_PRI, &peganganAudio, STACK_MEM);
#ifdef ISCAM
  xTaskNotifyGive(peganganAudio);
#endif
  debugMemory("prepAudio");
}

#endif