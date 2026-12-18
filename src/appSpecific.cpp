// mjpeg2sd fungsi spesifik aplikasi
//
// URL akses langsung (HTTP) untuk NVR:
// - Siaran video: app_ip/sustain?video=1 
// - streaming audio: app_ip/sustain?audio=1
// - Siaran takarir: app_ip/sustain?srt=1
// - Foto: app_ip/control?still=1
//
// s60sc 2022 - 2026

#include "appGlobals.h"
#include <charconv> // Urai bilangan dengan std::from_chars.
#include <cstring>
// Urai bilangan bulat dengan std::from_chars tanpa bergantung pada lokal sistem.

static char variabel[FILE_NAME_LEN]; 
static char value[FILE_NAME_LEN];
static char keteranganPeringatan[100];
static bool siapPeringatan = false;
static bool kedalamanWarna = true;
static bool perangkatHub = false;

char AuxIP[MAX_IP_LEN];
bool gunakanUart = false; 
int quality; // Variabel untuk menyimpan kualitas untuk bingkai RTSP
std::atomic<audioAction> THIS_ACTION = PASS_ACTION;
bool aturAmbilNokturnal = false;

static void stopRC();

/************************ callback peladenWeb *************************/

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
    // Proses 4-byte blok. Ditambahkan (uint8_t) cast untuk mencegah masalah sign-extensi dengan karakter yang ditandatangani.
    for (; i + 4u <= len; i += 4u) {
        k = (uint32_t)(uint8_t)str[i] | ((uint32_t)(uint8_t)str[i + 1u] << 8u) | 
            ((uint32_t)(uint8_t)str[i + 2u] << 16u) | ((uint32_t)(uint8_t)str[i + 3u] << 24u);
        h ^= murmur3_scramble(k);
        h = (h << 13u) | (h >> 19u);
        h = h * 5u + 0xe6546b64u;
    }

    // Proses sisa byte.
    k = 0u;
    uint32_t sisa = len & 3u;
    if (sisa >= 3u) k ^= (uint32_t)(uint8_t)str[i + 2u] << 16u;
    if (sisa >= 2u) k ^= (uint32_t)(uint8_t)str[i + 1u] << 8u;
    if (sisa >= 1u) {
        k ^= (uint32_t)(uint8_t)str[i];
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

bool updateAppStatus(const char* variabel, const char* value, bool dariPengguna) {
  // perbarui vars dari masukan peramban
  esp_err_t hasilOperasi = ESP_OK; 
  
  // Tambahkan pemeriksaan penunjuk kosong untuk mencegah crash pada masukan tidak valid.
  if (variabel == nullptr || value == nullptr) {
    return false;
  }

#ifndef AUXILIARY
  sensor_t* s = esp_camera_sensor_get();
#endif
  
  int bulatNilaiSingkat = 0; // Inisialisasi ke 0 untuk memastikan default aman jika parsing gagal.
  float fltNilaiSingkat = 0.0f; // Inisialisasi ke 0.0f untuk memastikan default aman jika parsing gagal.
  
  // Urai bilangan dengan std::from_chars.
  std::from_chars(value, value + std::strlen(value), bulatNilaiSingkat);
  
  // Gantikan afof dengan strtof untuk aman, standar compliant floating-point parsing.
  char* penunjukAkhir = nullptr;
  fltNilaiSingkat = strtof(value, &penunjukAkhir);

  // Gunakan MurmurHash3 untuk memilih cabang dengan waktu rata-rata O(1).
  switch (murmur3_32(variabel)) {
    case murmur3_32("custom"):
      return true;

#ifndef AUXILIARY
    case murmur3_32("stopStream"):
      stopSustainTask(bulatNilaiSingkat);
      break;
    case murmur3_32("stopPlaying"):
      stopPlaying("User requested stop");
      break;
    case murmur3_32("minf"):
      jumlahDetikMinimum = bulatNilaiSingkat;
      break;
    case murmur3_32("motionVal"):
      nilaiGerak = bulatNilaiSingkat;
      break;
    case murmur3_32("moveStartChecks"):
      gerakAwalPemeriksaan = bulatNilaiSingkat;
      break;
    case murmur3_32("moveStopSecs"):
      gerakBerhentiDetik = bulatNilaiSingkat;
      break;
    case murmur3_32("maxFrames"):
      batasBingkai = bulatNilaiSingkat > 0 ? bulatNilaiSingkat : batasBingkai;
      break;
    case murmur3_32("detectMotionFrames"):
      deteksiGerakanBingkaiTotal = bulatNilaiSingkat;
      break;
    case murmur3_32("detectNightFrames"):
      deteksiMalamBingkaiTotal = bulatNilaiSingkat;
      break;
    case murmur3_32("detectNumBands"):
      deteksiJumlahZona = bulatNilaiSingkat;
      break;
    case murmur3_32("detectStartBand"):
      deteksiAwalJalur = bulatNilaiSingkat;
      break;
    case murmur3_32("detectEndBand"):
      deteksiAkhirJalur = bulatNilaiSingkat;
      break;
    case murmur3_32("detectChangeThreshold"):
      deteksiPerubahanAmbang = bulatNilaiSingkat;
      break;
    case murmur3_32("mlUse"):
      mlGunakan = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("mlProbability"):
      mlProbabilitas = fltNilaiSingkat < 0.0f ? 0.0f : (fltNilaiSingkat > 1.0f ? 1.0f : fltNilaiSingkat); // Tambahkan akhiran 'f' untuk mencegah konversi ganda-ke-float implisit.
      break;
    case murmur3_32("depthColor"): {
      kedalamanWarna = (bulatNilaiSingkat != 0);
      warnaKedalaman = kedalamanWarna ? RGB888_BYTES : GRAYSCALE_BYTES;
      break;
    }
    case murmur3_32("enableMotion"):
      // Nyalakan/matikan deteksi gerak 
      gunakanDeteksiGerak = (bulatNilaiSingkat != 0);
      LOG_INF("%s motion detection by camera", gunakanDeteksiGerak ? "Enabling" : "Disabling");
      break;
    case murmur3_32("timeLapseOn"):
      selangWaktuAktif = bulatNilaiSingkat;
      break;
    case murmur3_32("dashCamOn"):
      dasborKameraAktif = bulatNilaiSingkat;
      if (dasborKameraAktif == 0) paksaRekam = false;
      break;
    case murmur3_32("tlSecsBetweenFrames"):
      tlDetikAntaraBingkaiTotal = bulatNilaiSingkat;
      break;
    case murmur3_32("tlDurationMins"):
      tlDurasiMenit = bulatNilaiSingkat;
      break;
    case murmur3_32("tlPlaybackFPS"):
      tlPemutaranFPS = bulatNilaiSingkat;
      break;
    case murmur3_32("streamVid"):
      gambarSiaran = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("streamAud"):
      suaraSiaran = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("streamSrt"):
      srtSiaran = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("lswitch"):
      sakelarMalam = bulatNilaiSingkat;
      break;
#endif // AUXILIARY

#if INCLUDE_FTP_HFS
    case murmur3_32("upload"):
      fsStartTransfer(value);
      break;
#endif
#ifndef AUXILIARY
    case murmur3_32("delete"):
      stopPlayback.store(true, std::memory_order_relaxed);
      deleteFolderOrFile(value);
      break;
    case murmur3_32("record"):
      jalankanPerekaman = (bulatNilaiSingkat != 0); 
      break;
    case murmur3_32("forceRecord"):
      paksaRekam = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("dbgMotion"):
      // hanya aktifkan tampilkan gerak jika deteksi gerak diaktifkan
      debugGerakan = (bulatNilaiSingkat != 0) && gunakanDeteksiGerak;
      jalankanPerekaman = !debugGerakan;
      break;
    case murmur3_32("devHub"):
      perangkatHub = (bulatNilaiSingkat != 0);
      break;
#endif
    case murmur3_32("lampPin"):
      pinLampu = bulatNilaiSingkat;
      break;
    case murmur3_32("lampMode"):
      modeLampu = bulatNilaiSingkat;
      break;
    case murmur3_32("lampLevel"):
      tingkatLampu = bulatNilaiSingkat;
      if (modeLampu == 0) setLamp(tingkatLampu); // manual
      break;
    case murmur3_32("lampType"):
      jenisLampu = bulatNilaiSingkat;
      otomatisLampu = malamLampu = false;
      if (modeLampu == 1) otomatisLampu = true; // lampu diaktifkan oleh alat pendeteksi gerak
      if (modeLampu == 0) setLamp(tingkatLampu);
      else setLamp(0);
      break;
    case murmur3_32("lampActiveHi"):
      lampuAktifHi = (bulatNilaiSingkat != 0);
      break;

  // peripherals
#if INCLUDE_PERIPH
    case murmur3_32("pirUse"):
      pirGunakan = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("relayPin"):
      relayPin = bulatNilaiSingkat;
      break;
    case murmur3_32("relayMode"):
      relayMode = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("relaySwitch"):
      digitalWrite(relayPin, bulatNilaiSingkat != 0 ? HIGH : LOW);
      break;
    case murmur3_32("SVactive"):
      SVactive = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("voltUse"):
      voltGunakan = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("pirPin"):
      pirPin = bulatNilaiSingkat;
      break;;
    case murmur3_32("servoPanPin"):
      servoPanPin = bulatNilaiSingkat;
      break;
    case murmur3_32("servoTiltPin"):
      servoTiltPin = bulatNilaiSingkat;
      break;
    case murmur3_32("voltPin"):
      voltPin = bulatNilaiSingkat;
      break;
    case murmur3_32("servoSteerPin"):
      servoKemudiPin = bulatNilaiSingkat;
      break;
    case murmur3_32("servoDelay"):
      tundaServo = bulatNilaiSingkat;
      break;
    case murmur3_32("servoMinAngle"):
      servoMinimumSudut = bulatNilaiSingkat;
      break;
    case murmur3_32("servoMaxAngle"):
      servoMaksimumSudut = bulatNilaiSingkat;
      break;
    case murmur3_32("servoMinPulseWidth"):
      servoMinimumPulsaLebar = bulatNilaiSingkat;
      break;
    case murmur3_32("servoMaxPulseWidth"):
      servoMaksimumPulsaLebar = bulatNilaiSingkat;
      break;
    case murmur3_32("servoCenter"):
      tengahServo = bulatNilaiSingkat;
      break;
    case murmur3_32("voltDivider"):
      voltPembagi = bulatNilaiSingkat;
      break;
    case murmur3_32("voltLow"):
      voltRendah = fltNilaiSingkat;
      break;
    case murmur3_32("voltInterval"):
      voltJeda = bulatNilaiSingkat;
      break;
    case murmur3_32("buzzerUse"):
      gunakanBuzzer = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("buzzerPin"):
      buzzerPin = bulatNilaiSingkat;
      break;
    case murmur3_32("buzzerDuration"):
      durasiBuzzer = bulatNilaiSingkat;
      break;
    case murmur3_32("ds18b20Pin"):
      ds18b20Pin = bulatNilaiSingkat;
      break;
#endif

#if INCLUDE_I2C
    case murmur3_32("I2C0sda"):
      I2C0sda = bulatNilaiSingkat;
      break;
    case murmur3_32("I2C0scl"):
      I2C0scl = bulatNilaiSingkat;
      break;
    case murmur3_32("I2C1sda"):
      I2C1sda = bulatNilaiSingkat;
      break;
    case murmur3_32("I2C1scl"):
      I2C1scl = bulatNilaiSingkat;
      break;
    case murmur3_32("accelUse"):
      akselerometerGunakan = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("accelDeg"):
      akselerometerDerajat = bulatNilaiSingkat;
      break;
#endif

#if INCLUDE_AUDIO
    case murmur3_32("micRem"):
      sisaMic = (bulatNilaiSingkat != 0);
      LOG_INF("Remote mic is %s", sisaMic ? "On" : "Off");
      if (sisaMic && !ampVolume) LOG_WRN("Amp volume is off");
      break;
    case murmur3_32("spkrRem"):
      spkrSisa = (bulatNilaiSingkat != 0);
      LOG_INF("Remote speaker is %s", spkrSisa ? "On" : "Off");
      if (spkrSisa && !penguatanMic) LOG_WRN("Mic gain is off");
      break;
    case murmur3_32("micGain"):
      penguatanMic = bulatNilaiSingkat;
      break;
    case murmur3_32("micSckPin"):
      micSckPin = bulatNilaiSingkat;
      break;
    case murmur3_32("micSWsPin"):
      micSWsPin = bulatNilaiSingkat;
      break;
    case murmur3_32("micSdPin"):
      micSdPin = bulatNilaiSingkat;
      break;
    case murmur3_32("ampVol"):
      ampVolume = bulatNilaiSingkat;
      break;
    case murmur3_32("mampBckIo"):
      mampBckIo = bulatNilaiSingkat;
      break;
    case murmur3_32("mampSwsIo"):
      mampSwsIo = bulatNilaiSingkat;
      break;
    case murmur3_32("mampSdIo"):
      mampSdIo = bulatNilaiSingkat;
      break;
    case murmur3_32("AudActive"):
      AudActive = bulatNilaiSingkat;
      break;
#endif

#if INCLUDE_TELEM
    case murmur3_32("teleUse"):
      telemetriGunakan = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("teleInterval"):
      jedaSrt = bulatNilaiSingkat;
      break;
#endif
    case murmur3_32("wakeUse"):
      bangunGunakan = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("wakePin"):
      bangunPin = bulatNilaiSingkat;
      break;
    case murmur3_32("wakeLevel"):
      bangunTingkat = bulatNilaiSingkat;
      break;

#if INCLUDE_MCPWM
    case murmur3_32("motorRevPin"):
      motorBalikPin = bulatNilaiSingkat;
      break;
    case murmur3_32("motorFwdPin"):
      motorMajuPin = bulatNilaiSingkat;
      break;
    case murmur3_32("motorRevPinR"):
      motorBalikPinR = bulatNilaiSingkat;
      break;
    case murmur3_32("motorFwdPinR"):
      motorMajuPinR = bulatNilaiSingkat;
      if (motorMajuPinR > 0) lintasanKemudi = true; // gunakan trek kemudi jika pin didefinisikan
      break;
    case murmur3_32("pwmFreq"):
      pwmFrekuensi = bulatNilaiSingkat;
      break;
#endif

#ifndef AUXILIARY
    case murmur3_32("AuxIP"):
      strncpy(AuxIP, value, MAX_IP_LEN - 1);
      AuxIP[MAX_IP_LEN - 1] = '\0';
      break;
#endif

#if INCLUDE_PERIPH
    case murmur3_32("RCactive"): {
      RCactive = (bulatNilaiSingkat != 0);
#if INCLUDE_MCPWM
      gunakanBDC = (gunakanUart) ? false : (bulatNilaiSingkat != 0);
#endif
      break;
    }
    case murmur3_32("heartbeatRC"):
      detakRC = bulatNilaiSingkat;
      break;
    case murmur3_32("maxSteerAngle"):
      maksimumKemudiSudut = bulatNilaiSingkat;
      break;
    case murmur3_32("maxDutyCycle"):
      maksimumKerjaSiklus = bulatNilaiSingkat;
      break;
    case murmur3_32("minDutyCycle"):
      minimumKerjaSiklus = bulatNilaiSingkat;
      break;
    case murmur3_32("maxTurnSpeed"):
      maksimumBelokKecepatan = bulatNilaiSingkat;
      break;
    case murmur3_32("allowReverse"):
      izinkanMundur = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("autoControl"):
      otomatisKendali = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("waitTime"):
      tungguWaktu = bulatNilaiSingkat;
      break;
    case murmur3_32("lightsRCpin"):
      lampuKendaliRCpin = bulatNilaiSingkat;
      break;
    case murmur3_32("stickUse"):
      tuasGunakan = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("stickXpin"):
      tuasXpin = bulatNilaiSingkat;
      break;
    case murmur3_32("stickYpin"):
      tuasYpin = bulatNilaiSingkat;
      break;
    case murmur3_32("stickzPushPin"):
      stickzPushPin = bulatNilaiSingkat;
      break;
#endif // INCLUDE_PERIPH

#if (INCLUDE_PGRAM && INCLUDE_PERIPH)
    case murmur3_32("stepIN1pin"):
      if (bulatNilaiSingkat >= 0) setStepperPin(static_cast<uint8_t>(bulatNilaiSingkat), 0); // Tambahkan batas pemeriksaan dan static_cast untuk mencegah nilai negatif wrapping.
      break;
    case murmur3_32("stepIN2pin"):
      if (bulatNilaiSingkat >= 0) setStepperPin(static_cast<uint8_t>(bulatNilaiSingkat), 1);
      break;
    case murmur3_32("stepIN3pin"):
      if (bulatNilaiSingkat >= 0) setStepperPin(static_cast<uint8_t>(bulatNilaiSingkat), 2);
      break;
    case murmur3_32("stepIN4pin"):
      if (bulatNilaiSingkat >= 0) setStepperPin(static_cast<uint8_t>(bulatNilaiSingkat), 3);
      break;
    case murmur3_32("PGactive"):
      PGactive = stepperGunakan = (bulatNilaiSingkat != 0);
      if (PGactive) setLamp(0);
      break;
    case murmur3_32("numberOfPhotos"):
      nomorUrutOfFoto = bulatNilaiSingkat;
      break;
    case murmur3_32("gearing"):
      rodaGigi = fltNilaiSingkat;
      break;
    case murmur3_32("RPM"):
      tRPM = bulatNilaiSingkat;
      break;
    case murmur3_32("clockwise"):
      jamSistemWise = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("timeForPhoto"):
      waktuForFotoTunggal = bulatNilaiSingkat;
      break;
    case murmur3_32("timeForFocus"):
      waktuForFokus = bulatNilaiSingkat;
      break;
    case murmur3_32("pinShutter"):
      ranaPin = bulatNilaiSingkat;
      break;
    case murmur3_32("pinFocus"):
      fokusPin = bulatNilaiSingkat;
      break;
    case murmur3_32("extCam"):
      luarKamera = (bulatNilaiSingkat != 0);
      break;
#endif

#if INCLUDE_EXTHB
    // Detak Jantung Eksternal
    case murmur3_32("external_heartbeat_active"):
      eksternal_Detak_Aktif = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("external_heartbeat_domain"):
      snprintf(eksternal_Detak_Domain, MAX_HOST_LEN, "%s", value);
      eksternal_Detak_Domain[MAX_HOST_LEN - 1] = '\0';
      break;
    case murmur3_32("external_heartbeat_uri"):
      snprintf(eksternal_Detak_Uri, FILE_NAME_LEN, "%s", value);
      eksternal_Detak_Uri[FILE_NAME_LEN - 1] = '\0';
      break;
    case murmur3_32("external_heartbeat_port"):
      eksternal_Detak_Port = bulatNilaiSingkat;
      break;
    case murmur3_32("external_heartbeat_token"):
      snprintf(eksternal_Detak_Token, EXTHB_LEN, "%s", value);
      eksternal_Detak_Token[EXTHB_LEN - 1] = '\0';
      break;
#endif
#if INCLUDE_UART
    case murmur3_32("useUart"):
      gunakanUart = (bulatNilaiSingkat != 0);
      break;
    case murmur3_32("uartTxdPin"):
      uartTxdPin = bulatNilaiSingkat;
      break;
    case murmur3_32("uartRxdPin"):
      uartRxdPin = bulatNilaiSingkat;
      break;
#endif

#ifndef AUXILIARY
    // pengaturan kamera
    case murmur3_32("xclkMhz"):
      xclkMhz = bulatNilaiSingkat;
      break;
    case murmur3_32("framesize"): {
      // Mencegah array keluar batas dibaca dalam dataBingkai dengan validasi intVal sebelum loging atau penempatan.
      if (bulatNilaiSingkat < 0 || bulatNilaiSingkat > fSMaksimum) {
        if (dariPengguna) {
          LOG_WRN("Frame size %d is invalid or too large for PSRAM", bulatNilaiSingkat);
        }
      } else {
        fsizePenunjuk = bulatNilaiSingkat;
        if (fsizePenunjuk > FRAMESIZE_SXGA) {
          LOG_WRN("Motion detection not available as frame size %s too large", dataBingkai[fsizePenunjuk].frameSizeStr);
        }

        if (s) {
          hasilOperasi = s->set_framesize(s, static_cast<framesize_t>(fsizePenunjuk));
          if (hasilOperasi == ESP_OK) {
            // perbarui FPS baku untuk ukuran bingkai ini
            if (pemutaranPegangan != NULL) {
              setFPSlookup(fsizePenunjuk);
              char teksFps[8];
              snprintf(teksFps, sizeof(teksFps), "%u", FPS);
              updateConfigVect("fps", teksFps);
            }
          }
        }
      }
      break;
    }
    case murmur3_32("fps"):
      FPS = bulatNilaiSingkat;
      if (pemutaranPegangan != NULL) setFPS(FPS);
      break;
    
    // Pengaturan kamera berikut memerlukan penunjuk sensor yang valid.
    // Jika tidak ada, kembali palsu untuk mencocokkan perilaku awal yang berlawanan.
    case murmur3_32("quality"):
      if (s) { hasilOperasi = s->set_quality(s, bulatNilaiSingkat); if (hasilOperasi == ESP_OK) quality = bulatNilaiSingkat; } else { return false; }
      break;
    case murmur3_32("contrast"):
      if (s) hasilOperasi = s->set_contrast(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("brightness"):
      if (s) hasilOperasi = s->set_brightness(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("saturation"):
      if (s) hasilOperasi = s->set_saturation(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("denoise"):
      if (s) hasilOperasi = s->set_denoise(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("sharpness"):
      if (s) hasilOperasi = s->set_sharpness(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("gainceiling"):
      if (s) hasilOperasi = s->set_gainceiling(s, static_cast<gainceiling_t>(bulatNilaiSingkat)); else return false;
      break;
    case murmur3_32("colorbar"):
      if (s) hasilOperasi = s->set_colorbar(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("awb"):
      if (s) hasilOperasi = s->set_whitebal(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("agc"):
      if (s) hasilOperasi = s->set_gain_ctrl(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("aec"):
      if (s) hasilOperasi = s->set_exposure_ctrl(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("hmirror"):
      if (s) hasilOperasi = s->set_hmirror(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("vflip"):
      if (s) hasilOperasi = s->set_vflip(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("awb_gain"):
      if (s) hasilOperasi = s->set_awb_gain(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("agc_gain"):
      if (s) hasilOperasi = s->set_agc_gain(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("aec_value"):
      if (s) hasilOperasi = s->set_aec_value(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("aec2"):
      if (s) hasilOperasi = s->set_aec2(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("dcw"):
      if (s) hasilOperasi = s->set_dcw(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("bpc"):
      if (s) hasilOperasi = s->set_bpc(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("wpc"):
      if (s) hasilOperasi = s->set_wpc(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("raw_gma"):
      if (s) hasilOperasi = s->set_raw_gma(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("lenc"):
      if (s) hasilOperasi = s->set_lenc(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("special_effect"):
      if (s) hasilOperasi = s->set_special_effect(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("wb_mode"):
      if (s) hasilOperasi = s->set_wb_mode(s, bulatNilaiSingkat); else return false;
      break;
    case murmur3_32("ae_level"):
      if (s) hasilOperasi = s->set_ae_level(s, bulatNilaiSingkat); else return false;
      break;
#endif // AUXILIARY

    default:
      return false;
  }
  
  if (hasilOperasi != ESP_OK && dariPengguna) {
    LOG_WRN("Value %d for setting %s not supported for camera type %s", bulatNilaiSingkat, variabel, modelKamera);
  }
  return true;
}

static bool extractKeyVal(const char* wsPesan) {
  // ekstrak kunci 
  strncpy(variabel, wsPesan, FILE_NAME_LEN - 1); 
  variabel[FILE_NAME_LEN - 1] = 0;
  char* penunjukAkhir = strchr(variabel, '=');
  if (penunjukAkhir != NULL) {
    *penunjukAkhir = 0; // membagi variabel menjadi 2 string, pertama adalah nama kunci
    strncpy(value, penunjukAkhir + 1, FILE_NAME_LEN - 1); // nilai sekarang bagian kedua dari string
    value[FILE_NAME_LEN - 1] = 0; // pastikan penghapusan kosong
    return true;
  } else LOG_ERR("Invalid query string: %s", (char*)wsPesan);
  return false;
} 

esp_err_t appSpecificWebHandler(httpd_req_t *req, const char* variabel, const char* value) {
  // perbarui penanganan yang memerlukan respon spesifik untuk mjpeg2sd
#ifndef AUXILIARY
  if (!strcmp(variabel, "sfile")) {
    // get folders / file di SD, simpan nama berkas diterima jika telah membutuhkan ekstensi
    strncpy(masukBerkasNama, value, IN_FILE_NAME_LEN - 1);
    masukBerkasNama[IN_FILE_NAME_LEN - 1] = 0;    
    if (!paksaRekam) jalankanPemutaran = listDir(masukBerkasNama, tampunganJson, JSON_BUFF_LEN, AVI_EXT); // kontrol peramban
    else strcpy(tampunganJson, "{}");
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, tampunganJson);
  } 
  else if (!strcmp(variabel, "updateFPS")) {
    // membutuhkan respon dengan fps baku yang diperbarui
    sprintf(tampunganJson, "{\"fps\":\"%u\"}", setFPSlookup(fsizePenunjuk));
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, tampunganJson);
  } 
  else if (!strcmp(variabel, "still") || !strcmp(variabel, "hub")) {
    // kirim satu jpeg ke peramban (lokal atau hub)
    uint32_t waktuMulai = millis();
    if (waitForFrame()) {
      httpd_resp_set_type(req, "image/jpeg");
      httpd_resp_set_hdr(req, "Content-Disposition", "inline; filename=capture.jpg");
      size_t tersisa = peringatanPenyanggaUkuranData;
      const char* p = (const char*)alertBuffer;
      esp_err_t sendHasil = ESP_OK;
      while (tersisa > 0) {
        size_t keSend = std::min(tersisa, (size_t)1024);
        sendHasil = httpd_resp_send_chunk(req, p, keSend);
        if (sendHasil != ESP_OK) break;
        p += keSend;
        tersisa -= keSend;
      }
      if (sendHasil == ESP_OK) httpd_resp_sendstr_chunk(req, NULL);
      uint32_t waktuJpeg = millis() - waktuMulai;
      LOG_INF("JPEG: %uB in %lums", peringatanPenyanggaUkuranData, waktuJpeg);
      peringatanPenyanggaUkuranData = 0;
    } else {
      httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to capture still");
    }
  } 
  else if (!strcmp(variabel, "formatsd")) {
    if (formatSDcard()) doRestart("user requested format of SD card");
  } 
  else return ESP_FAIL;
#else
  return ESP_FAIL;
#endif
  return ESP_OK;
}

static bool setPeripheral(char perintah, int kendaliNilaiSingkat, bool dariUart) {
  bool hasilOperasi = true;
#if INCLUDE_PERIPH
  // kirim ke tambahan jika terhubung dalam kasus periferal remote
  if (!dariUart) auxPeriphSend(perintah, kendaliNilaiSingkat, false);
#endif
  switch (perintah) {
#if INCLUDE_MCPWM
    case 'M': 
      // kecepatan motor
      if (lintasanKemudi) trackSteeering(kendaliNilaiSingkat, false);
      else motorSpeed(kendaliNilaiSingkat); 
    break;
    case 'D':
      // steering
      if (lintasanKemudi) trackSteeering(kendaliNilaiSingkat, true);
      else setSteering(kendaliNilaiSingkat);
    break;
#endif
#if INCLUDE_PERIPH
    case 'L':
      // lights
      setLightsRC((bool)kendaliNilaiSingkat);
    break;
    case 'P':
      // kamera pan servo
      setCamPan(kendaliNilaiSingkat);
    break;
    case 'T':
      // servo miring kamera
      setCamTilt(kendaliNilaiSingkat);
    break;
    case 'I':
      // Masukan PIR
      pirNilaiSingkat = (bool)kendaliNilaiSingkat;
    break;
#endif
#if INCLUDE_PGRAM
    case 'G':
      // kontrol fotogrammetri
      takePhotos(bool(kendaliNilaiSingkat));
    break;
#endif
    case 'K': 
      // peramban cam conn tertutup
#ifdef AUXILIARY
      if (dariUart) 
#endif
        stopRC();
    break;
    default:
      hasilOperasi = false;
    break;
  }
  return hasilOperasi;
}

static int getPeripheral(const char perintah) {
  int kendaliNilaiSingkat = 0;
#if INCLUDE_PERIPH
  if (perintah == 'I') kendaliNilaiSingkat = (int)getPIRval();
#endif
  return kendaliNilaiSingkat;
}

void appSpecificWsHandler(const char* wsPesan) {
  // peramban pesan dari soket web 
  int wsPanjang = strlen(wsPesan) - 1;
  char perintah = (char)wsPesan[0]; // C, D, F, G, H, I, K, L, M, P, S, T, U, X 
  int kendaliNilaiSingkat = atoi(wsPesan + 1); // lewati karakter pertama
  switch (perintah) {
    case 'X':
#if INCLUDE_AUDIO
      // hentikan stream mic remote
      berhentiAudio.store(true, std::memory_order_relaxed);
#endif
    break;
    case 'C': 
      // permintaan kontrol
      if (extractKeyVal(wsPesan + 1)) updateStatus(variabel, value);
    break;
    case 'S': 
      // permintaan status
      buildJsonString(wsPanjang); // jumlah konfigurasi yang diperlukan 
      LOG_RAW("%s\n", tampunganJson);
    break;
    case 'U': 
      // permintaan update atau kontrol
      memcpy(tampunganJson, wsPesan + 1, wsPanjang); // hapus 'U'
      parseJson(wsPanjang);
    break;
    case 'H': 
      // peramban menjaga detak jantung
      jantungDenyutSelesai = true;
    break;
    case 'K': 
      // matikan koneksi websocket
      killSocket();
    break;
    default:
      if (!setPeripheral(perintah, kendaliNilaiSingkat, false)) LOG_WRN("unknown command %s", wsPesan);
    break;
  }
}

void appSpecificWsBinHandler(uint8_t* wsPesan, size_t wsPesanPanjang) {
#if INCLUDE_AUDIO
  browserMicInput(wsPesan, wsPesanPanjang);
#endif
}

char* buildAppJsonString(bool filter) {
  // membuat bagian spesifik aplikasi dari string json
  char* p = tampunganJson + 1;
#ifndef AUXILIARY
  p += sprintf(p, "\"llevel\":%u,", lightLevel);
  p += sprintf(p, "\"night\":%s,", waktuMalam ? "\"Yes\"" : "\"No\"");
  float aSementara = readTemperature(true);
  if (aSementara > -127.0f) p += sprintf(p, "\"atemp\":\"%0.1f\",", aSementara);
  else p += sprintf(p, "\"atemp\":\"n/a\",");
  float teganganSaatIni = readVoltage();
  if (teganganSaatIni < 0) p += sprintf(p, "\"battv\":\"n/a\",");
  else p += sprintf(p, "\"battv\":\"%0.1fV\",", teganganSaatIni);
  p += sprintf(p, "\"camModel\":\"%s\",", modelKamera);
#if INCLUDE_PERIPH
  p += sprintf(p, "\"SVactive\":\"%d\",", SVactive);
 #if INCLUDE_AUDIO
  p += sprintf(p, "\"AudActive\":\"%d\",", AudActive);
 #endif
 #if (INCLUDE_PGRAM)
  p += sprintf(p, "\"PGactive\":\"%d\",", PGactive);
 #endif
#endif
#if INCLUDE_MCPWM
  p += sprintf(p, "\"maxSteerAngle\":\"%d\",", maksimumKemudiSudut);
  p += sprintf(p, "\"maxDutyCycle\":\"%d\",", maksimumKerjaSiklus);
  p += sprintf(p, "\"minDutyCycle\":\"%d\",", minimumKerjaSiklus);
  p += sprintf(p, "\"allowReverse\":\"%d\",", izinkanMundur);
  p += sprintf(p, "\"autoControl\":\"%d\",", otomatisKendali);
  p += sprintf(p, "\"waitTime\":\"%d\",", tungguWaktu);
  p += sprintf(p, "\"RCactive\":\"%d\",", RCactive);
  p += sprintf(p, "\"heartbeatRC\":\"%d\",", detakRC);
#endif
  p += sprintf(p, "\"sustainId\":\"%u\",", sustainId);
  // Informasi tambahan
  uint8_t cardType = 99; // bukan MMC
  if ((fs::SDMMCFS*)&STORAGE == &SD_MMC) cardType = SD_MMC.cardType();
  if (cardType == CARD_NONE) p += sprintf(p, "\"card\":\"%s\",", "NO card");
  else {
    if (!filter) {
      if (cardType == CARD_MMC) p += sprintf(p, "\"card\":\"%s\",", "MMC");
      else if (cardType == CARD_SD) p += sprintf(p, "\"card\":\"%s\",", "SDSC");
      else if (cardType == CARD_SDHC) p += sprintf(p, "\"card\":\"%s\",", "SDHC");
      else if (cardType == 99) p += sprintf(p, "\"card\":\"%s\",", "LittleFS");
    }
    if ((fs::SDMMCFS*)&STORAGE == &SD_MMC) p += sprintf(p, "\"card_size\":\"%s\",", fmtSize(SD_MMC.cardSize()));
    p += sprintf(p, "\"used_bytes\":\"%s\",", fmtSize(STORAGE.usedBytes()));
    p += sprintf(p, "\"free_bytes\":\"%s\",", fmtSize(STORAGE.totalBytes() - STORAGE.usedBytes()));
    p += sprintf(p, "\"total_bytes\":\"%s\",", fmtSize(STORAGE.totalBytes()));
  }
  p += sprintf(p, "\"free_psram\":\"%s\",", fmtSize(ESP.getFreePsram()));
  //p += sprintf(p, "\"vcc\":\"%i V\",", ESP.getVcc() / 1023.0F; );
#endif // AUXILIARY
  return p;
}

#if INCLUDE_DRONE

enum DS4button : uint8_t { CMD_NONE = 0,
  CMD_LEFT, CMD_RIGHT, CMD_UP, CMD_DOWN,  // dpad
  CMD_SQUARE_X, CMD_CROSS_A, CMD_CIRCLE_B, CMD_TRIANGLE_Y, CMD_SHARE_VIEW, CMD_OPTIONS_MENU, // face
  CMD_L1_LB, CMD_R1_RB, CMD_L2_LT, CMD_R2_RT,  // triggers
  CMD_LEFT_STICK, CMD_RIGHT_STICK, CMD_L3, CMD_R3, // thumbsticks
  CMD_COUNT  // jaga terakhir, bukan dikirim
};

void appControllerCommand(const AppControllerPacket &p) {
  // app spesifik perintah handler untuk masukan DS4
#ifdef ESPNOW_SENDER
  espNowCommand(p);
#else
  // maju DS4 perintah atas uart untuk kontroler drone
  if (p.button == CMD_R3 && p.state) {} // Mulai atau hentikan rekaman
  else if (p.button == CMD_L3 && p.state) {} // Nyalakan atau matikan LED kamera
  else if (gunakanUart) {
    if (!uartTxPayload((uint8_t*)&p, sizeof(p))) LOG_WRN("Failed to send button %c over UART", p.button);
  }
  showControllerCommand(p);
#endif // ESPNOW_SENDER
}

#ifdef ESPNOW_RECEIVER
void espNowLinkLost() {
  // Disebut ketika tidak ada paket (termasuk detak jantung) tiba untuk HEARTATAT_TIMEOUT.
  LOG_WRN("ESP-NOW link down");
  releaseDS4inputs();
}

void espNowLinkRestored() {
  LOG_INF("ESP-NOW link up");
}

#endif // ESPNOW_RECEIVER

#endif // INCLUDE_DRONE

/******************************************************************/


void externalAlert(const char* subjek, const char* isiPesan) {
  // waspadai setiap server eksternal yang dikonfigurasi
#if INCLUDE_TGRAM
  if (tgramGunakan) tgramAlert(subjek, isiPesan);
#endif
#if INCLUDE_SMTP
  if (smtpGunakan) emailAlert(subjek, isiPesan);
#endif
}

void displayAudioLed(int16_t sampelAudio) {}

void setupAudioLed() {}

int8_t checkPotVol(int8_t penyesuaianVolume) {
  return penyesuaianVolume; // dummy
}

void applyFilters() {
  applyVolume();
}

#if !INCLUDE_PERIPH
float readVoltage() {
  return -1.0f;
}

float readTemperature(bool apakahCelsius, bool khususDS18) {
  return readInternalTemp();
}
#endif

void auxProcess(const uint8_t* payload, uint8_t length) {
  // proses tambahan payload diterima dari klien melalui uart
  int kendaliNilaiSingkat = 0;
  if (payload[0] == 'F') {
#if INCLUDE_DRONE
    // DS4 atau perintah web drone dari perangkat kamera
    AppControllerPacket p;
    memcpy(&p, payload, length);
    processControllerCommand(p);
    showControllerCommand(p);
#endif
  } else {
    // payload[0] mengidentifikasi periferal yang akan ditulis
    memcpy(&kendaliNilaiSingkat, payload + 1, sizeof(kendaliNilaiSingkat));
    setPeripheral((char)payload[0], kendaliNilaiSingkat, true);
  }
}

void auxResponse(const uint8_t* payload, uint8_t length) {
  // proses muatan klien dikembalikan oleh tambahan atas uart
}

bool appDataFiles() {
  // Fungsi panggilan balik setupAssist.cpp untuk berkas khusus aplikasi 
  return true;
}

void currentStackUsage() {
  checkStackUse(peganganTangkap, 0);
#if INCLUDE_SMTP
  checkStackUse(surelPegangan, 2);
#endif
#if INCLUDE_FTP
  checkStackUse(fsPegangan, 3);
#endif
  checkStackUse(peganganLog, 4);
#if INCLUDE_AUDIO
  checkStackUse(peganganAudio, 5);
#endif
#if INCLUDE_MQTT
  checkStackUse(mqttTugasPegangan, 6);
#endif
  // 7: pingtask
  checkStackUse(pemutaranPegangan, 8);
#if INCLUDE_PERIPH
 #if INCLUDE_DS18B20
  checkStackUse(DS18B20handle, 1);
 #endif
  checkStackUse(peganganServo, 9);
  checkStackUse(tuasPegangan, 10);
  checkStackUse(jantungDenyutPegangan, 14);
  checkStackUse(bateraiPegangan, 15);
#endif
#if INCLUDE_TGRAM
  checkStackUse(telegramPegangan, 11);
#endif
#if INCLUDE_TELEM
  checkStackUse(peganganTelemetri, 12);
#endif
#if INCLUDE_UART
  checkStackUse(uartRxPegangan, 13);
#endif
#ifndef AUXILIARY
  // 16: http webserver
  for (int i=0; i < jumlahAliran; i++) checkStackUse(sustainPegangan[i], 17 + i);
#endif
}

static void stopRC() {
  // hentikan pergerakan RC jika koneksi terputus
#if INCLUDE_PERIPH
  setLightsRC(false);
#endif
#if INCLUDE_MCPWM
  if (motorMajuPin > 0) motorSpeed(0, true);
  if (motorMajuPinR > 0) motorSpeed(0, false); 
#endif
}

#define EXT_NOCT_HOST "api.sunrise-sunset.org"
#define EXT_NOCT_PATH "/json?lat=%0.6f&lng=%0.6f&formatted=0"

void getNocturnal() {
#ifndef AUXILIARY
  // Dapatkan panjang waktu malam lokasi saat ini dalam detik
  if (jalankanAmbilLuarIP) {  // dibutuhkan untuk lat lon
    NetworkClientSecure hclient;
    if (remoteServerConnect(hclient, EXT_NOCT_HOST, HTTPS_PORT, GETEXTNOCT)) {
      HTTPClient http;
      int httpKode = HTTP_CODE_NOT_FOUND;
      char luarNoctJalur[100];
      sprintf(luarNoctJalur, EXT_NOCT_PATH, latLon[0], latLon[1]);
      if (http.begin(hclient, EXT_NOCT_HOST, HTTPS_PORT, luarNoctJalur)) {
        httpKode = http.GET();
        if (httpKode == HTTP_CODE_OK) {
          String payload = http.getString();
          char nilaiSingkatJson[FILE_NAME_LEN] = "";
          if (getJsonValue(payload.c_str(), "day_length", nilaiSingkatJson)) {
            lelapTidurPewaktu = DAY_LENGTH - atoi(nilaiSingkatJson);
            aturAmbilNokturnal = false;
          }
          else LOG_WRN("'day_length' field not present");
        } else LOG_WRN("Noctural duration request failed, error: %s", http.errorToString(httpKode).c_str());
        http.end();
      }
      remoteServerClose(hclient);
    }
  }
  if (lelapTidurPewaktu) LOG_INF("Night time duration: %lu secs at Lat: %0.6f, Lon: %0.6f", lelapTidurPewaktu, latLon[0], latLon[1]);
#endif
}

void doAppPing(bool waktuTersinkron) {
  if (DEBUG_MEM) {
    currentStackUsage();
    checkMemory();
  }
  if (checkAlarm()) {
    remoteServerReset();
#ifndef AUXILIARY
    aturLuarIP = true; // jika case Ext IP berubah
#endif
#if INCLUDE_SMTP
    if (smtpGunakan) {
      surelJumlahTotal = 0;
      LOG_INF("Reset daily email allowance");
    }
#endif
    LOG_INF("Daily rollover");
  }
#if INCLUDE_EXTHB
  if (eksternal_Detak_Aktif) sendExternalHeartbeat();
#endif
  // periksa aksi waktu malam
#if INCLUDE_PERIPH
  static bool padaMalam = false;
#endif
#ifndef AUXILIARY
  if (bangunGunakan && bangunPin < 0 && lelapTidurPewaktu == 0 && waktuTersinkron) aturAmbilNokturnal = true;
  if (isNight(sakelarMalam)) {
    if (bangunGunakan) {
      digitalWrite(PWDN_GPIO_NUM, 1); // matikan kamera
      goToSleep(true);
    }

#if INCLUDE_PERIPH
    if (relayPin && relayMode && !padaMalam) {
      // hidupkan relay di malam hari
      digitalWrite(relayPin, HIGH);
      padaMalam = true; 
    }
  } else if (relayPin && relayMode && padaMalam) {
    // matikan relay jika hari
    digitalWrite(relayPin, LOW); 
    padaMalam = false; 
#endif
  }
#endif // AUXILIARY
}

bool appSetup() {
#ifndef AUXILIARY
  LOG_INF("Selected board %s", CAM_BOARD);
  if (simpanDataKegagalan[0]) {
    snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "%s", simpanDataKegagalan);
    simpanDataKegagalan[0] = 0;
    return false;
  }
  if (!prepCam()) return false;
  startSustainTasks(); 
  if (!prepRecording()) return false;
#ifdef ESPNOW_RECEIVER
  if (espNowPrep()) {
    // tunggu sampai koneksi telah dimulai atau gagal terjadi
    LOG_INF("Wait for ESP-NOW connection");
////    setLamp(DevStatus::DISCONNECTED); // tbd
    espNowConnect();
  }
#endif
#else // AUXILIARY
 #if INCLUDE_DRONE
  LOG_INF("Drone flight controller");
  setDronePinout();
 #else
  LOG_INF("AUXILIARY mode without camera");
 #endif
#endif // AUXILIARY
#if INCLUDE_SMTP
  prepSMTP(); 
#endif
#if INCLUDE_FTP_HFS
  prepUpload();
#endif
#if INCLUDE_UART
  prepUart();
#endif
#if INCLUDE_PERIPH
  prepPeripherals();
 #if INCLUDE_MCPWM 
  prepMotors();
 #endif
  stopRC();
#endif
#if INCLUDE_AUDIO
  prepAudio(); 
#endif
#if INCLUDE_TGRAM
  prepTelegram();
#endif
#if INCLUDE_I2C
  prepI2C();
 #if INCLUDE_TELEM
  prepTelemetry();
 #endif
#endif
#if INCLUDE_GPS
  prepGPS();
#endif
#if INCLUDE_RTSP
  prepRTSP();
#endif
#if INCLUDE_DRONE
 #ifndef ESPNOW_RECEIVER
  prepUSB();
 #endif
 #ifdef AUXILIARY
  prepDrone();
 #endif
#endif
  return true;
}

#ifndef AUXILIARY

/************** aplikasi telegram spesifik **************/

void tgramAlert(const char* subjek, const char* isiPesan) {
  // kirim tanda gerak ke Telegram
  const char* posisi1 = strchr(subjek + 1, '/'); // ekstrak nama berkas
  const char* posisi2 = strrchr(subjek + 1, '.'); // hapus ekstensi
  // buat nama berkas ke dalam perintah
  if (posisi1 != NULL && posisi2 != NULL && posisi2 > posisi1) {
    size_t len = posisi2 - posisi1;
    snprintf(keteranganPeringatan, sizeof(keteranganPeringatan), "%.*s from %s", (int)len, posisi1, namaHost);
    siapPeringatan = true; // gambar kembali
  } else LOG_WRN("Unable to send motion alert");
}

static bool downloadAvi(const char* perintahPengguna) {
  const char* pos = strchr(perintahPengguna, '_'); // jika berisi '_', asumsikan nama berkas
  if (pos != NULL) {
    // tambahkan nama folder dan ekstensi avi ke nama berkas yang masuk
    char namaBerkas[FILE_NAME_LEN];
    int panjangDirektoriBerkas = pos - perintahPengguna;
    if (perintahPengguna[0] == '/') {
      snprintf(namaBerkas, sizeof(namaBerkas), "%.*s/%s.avi", panjangDirektoriBerkas, perintahPengguna, perintahPengguna + 1);
    } else {
      snprintf(namaBerkas, sizeof(namaBerkas), "/%.*s/%s.avi", panjangDirektoriBerkas, perintahPengguna, perintahPengguna);
    }
    if (STORAGE.exists(namaBerkas)) sendTgramFile(namaBerkas, "video/x-msvideo", "");
    else sendTgramMessage("AVI file not found: ", namaBerkas, "");
  }
  return (bool)pos;
}

bool appSpecificSMTP() {
#if INCLUDE_SMTP
  return waitForFrame();
#endif
  return false;
}

void appSpecificTelegramTask(void* p) {
#if INCLUDE_TGRAM
  // proses interaksi Telegram
  snprintf(tgramHdr, FILE_NAME_LEN - 1, "%s\n Ver: " APP_VER "\n\n/snap\n\n/log\n\n/extIP", namaHost); 
  sendTgramMessage("Rebooted", "", "");
  char perintahPengguna[FILE_NAME_LEN];
  
  while (true) {
    // permintaan layanan dari Telegram
    if (getTgramUpdate(perintahPengguna)) {     
      if (!strcmp(perintahPengguna, "/snap")) {
        sprintf(perintahPengguna, "/snap from %s", namaHost);
        if (waitForFrame()) sendTgramPhoto(alertBuffer, peringatanPenyanggaUkuranData, perintahPengguna);
      } else if (!strcmp(perintahPengguna, "/log")) {
        // bangun nama berkas log ram unik menggunakan waktu 
        char ramLogNama[FILE_NAME_LEN];
        sprintf(ramLogNama, "%s/ramlog_", DATA_DIR);
        time_t epokKini = getEpoch();
        strftime(ramLogNama + strlen(ramLogNama), FILE_NAME_LEN - strlen(ramLogNama), "%H%M%S", localtime(&epokKini));
        strcat(ramLogNama, TEXT_EXT);
        saveRamLog(ramLogNama);   
        sprintf(perintahPengguna, "/log from %s", namaHost);
        sendTgramFile(ramLogNama, "text/plain", perintahPengguna);
        deleteFolderOrFile(ramLogNama);
      } else if (!strcmp(perintahPengguna, "/extIP")) {
        char luarIpPt[24];
        snprintf(luarIpPt, sizeof(luarIpPt), "%s%s", luarIP, strlen(portMaju) ? portMaju : "");
        sendTgramMessage("Ext IP: ", luarIpPt, "");
      } else {
        // awalnya mengasumsikan ini adalah permintaan unduhan berkas avi
        if (!downloadAvi(perintahPengguna)) sendTgramMessage("Request not recognised: ", perintahPengguna, "");
      }
    } else {
      // kirim tanda keluar dari aplikasi
      if (siapPeringatan) {
        siapPeringatan = false;
        LOG_INF("Notify telegram");
        if (waitForFrame()) sendTgramPhoto(alertBuffer, peringatanPenyanggaUkuranData, keteranganPeringatan);
        peringatanPenyanggaUkuranData = 0;
      } else delay(5000); // menghindari pukulan
    }
  }
#endif // INCLUDE_TGRAM
  vTaskDelete(NULL);
}

#endif // AUXILIARY

/************** konfigurasi aplikasi baku **************/
const char* konfigurasiAplikasi = R"~(
ST_SSID~~99~~na
netMode~0~99~S:WiFi:Ethernet:Eth+AP~Antarmuka jaringan
fsPort~21~99~~na
fsServer~~99~~na
ftpUser~~99~~na
fsWd~~99~~na
fsUse~~99~~na
smtp_port~465~99~~na
smtp_server~smtp.gmail.com~99~~na
smtp_login~~99~~na
smtp_email~~99~~na
Auth_Name~~99~~na
useHttps~~99~~na
useSecure~~99~~na
useFtps~~99~~na
extIP~~99~~na
restart~~99~~na
sdLog~0~99~~na
xclkMhz~20~98~~na
ae_level~-2~98~~na
aec~1~98~~na
aec2~1~98~~na
aec_value~204~98~~na
agc~1~98~~na
agc_gain~0~98~~na
autoUpload~0~98~~na
deleteAfter~0~98~~na
awb~1~98~~na
awb_gain~1~98~~na
bpc~1~98~~na
brightness~0~98~~na
colorbar~0~98~~na
contrast~0~98~~na
dcw~1~98~~na
enableMotion~1~98~~na
fps~20~98~~na
framesize~10~98~~na
gainceiling~0~98~~na
hmirror~0~98~~na
lampLevel~0~98~~na
lenc~1~98~~na
lswitch~10~98~~na
micGain~0~98~~na
ampVol~0~98~~na
minf~5~98~~na
motionVal~8~98~~na
quality~12~98~~na
raw_gma~1~98~~na
record~1~98~~na
saturation~0~98~~na
sharpness~0~98~~na
denoise~0~98~~na
special_effect~0~98~~na
timeLapseOn~0~98~~na
timezone~GMT0~98~~na
vflip~0~98~~na
wb_mode~0~98~~na
wpc~1~98~~na
ST_ip~~0~T~Alamat IP statis
ST_gw~~0~T~Alamat IP perute
ST_sn~255.255.255.0~0~T~Subnet perute
ST_ns1~~0~T~Server DNS
ST_ns2~~0~T~Server DNS alternatif
AP_Pass~~0~T~Kata sandi AP
AP_ip~~0~T~IP AP jika bukan 192.168.4.1
AP_sn~~0~T~Subnet AP
AP_gw~~0~T~Gerbang AP
allowAP~1~0~C~Izinkan AP bersamaan
doGetExtIP~1~0~C~Ambil IP eksternal
wifiTimeoutSecs~30~0~N~Batas waktu koneksi Wi-Fi (detik)
wifiPower~0~0~C~Daya Wi-Fi 15–19,5 dBm
logType~0~99~N~Tujuan log
ntpServer~pool.ntp.org~0~T~Alamat server NTP
alarmHour~1~2~N~Jam tindakan harian
refreshVal~5~2~N~Interval penyegaran web (detik)
responseTimeoutSecs~10~2~N~Batas waktu respons server (detik)
useUart~0~3~C~Gunakan UART untuk papan pendamping
uartTxdPin~~3~N~Pin TX UART
uartRxdPin~~3~N~Pin RX UART
tlSecsBetweenFrames~600~1~N~Jeda selang waktu (detik)
tlDurationMins~720~1~N~Durasi selang waktu (menit)
tlPlaybackFPS~1~1~N~FPS pemutaran selang waktu
maxFrames~20000~1~N~Batas bingkai per rekaman
dashCamOn~0~98~~na
moveStartChecks~5~1~N~Pemeriksaan awal gerak per detik
moveStopSecs~2~1~N~Jeda tanpa gerak sebelum berhenti (detik)
detectMotionFrames~5~1~N~Bingkai berubah untuk memicu rekaman
detectNightFrames~10~1~N~Bingkai gelap minimum untuk malam
detectNumBands~10~1~N~Jumlah zona deteksi
detectStartBand~3~1~N~Zona teratas yang diperiksa
detectEndBand~8~1~N~Zona terbawah yang diperiksa
detectChangeThreshold~15~1~N~Ambang perubahan piksel
mlUse~0~1~C~Gunakan pembelajaran mesin
mlProbability~0.8~1~N~Probabilitas positif minimum (0,0–1,0)
depthColor~0~1~C~Warna deteksi gerak (abu-abu atau RGB)
streamVid~0~8~C~Video NVR /sustain?video=1
streamAud~0~8~C~Audio NVR /sustain?audio=1
streamSrt~0~8~C~Takarir NVR /sustain?srt=1
smtpUse~0~2~C~Kirim surel
smtpMaxEmails~10~2~N~Batas peringatan harian
sdMinCardFreeSpace~100~2~N~Ambang ruang kosong SD (MB)
sdFreeSpaceMode~1~2~S:No Check:Delete oldest:Ftp then delete~Tindakan saat SD hampir penuh
formatIfMountFailed~0~2~C~Format sistem berkas jika gagal
pirUse~0~3~C~Deteksi dengan PIR
accelUse~0~3~C~Deteksi dengan akselerometer I2C
accelDeg~5~3~N~Sudut gerak minimum (derajat)
lampMode~0~3~S:Manual:Auto~Cara menyalakan lampu
SVactive~0~3~C~Gunakan servo
pirPin~~3~N~Pin PIR
lampPin~~3~N~Pin lampu
lampType~0~3~S:Signal:WS2812:RGB~Jenis LED
lampActiveHi~0~3~C~Logika aktif LED (rendah atau tinggi)
servoPanPin~~6~N~Pin servo horizontal
servoTiltPin~~6~N~Pin servo vertikal
ds18b20Pin~~3~N~Pin sensor suhu DS18B20
AudActive~0~3~C~Tampilkan pengaturan audio
micSckPin~-1~7~N~Pin SCK I2S mikrofon
micSWsPin~-1~7~N~Pin WS I2S atau CLK PDM mikrofon
micSdPin~-1~7~N~Pin SD I2S atau DAT PDM mikrofon
mampBckIo~-1~7~N~Pin BCLK (SCK) I2S penguat
mampSwsIo~-1~7~N~Pin LRCLK (WS) I2S penguat
mampSdIo~-1~7~N~Pin DIN I2S penguat
servoDelay~0~6~N~Jeda per derajat (ms)
servoMinAngle~0~6~N~Sudut minimum servo
servoMaxAngle~180~6~N~Sudut maksimum servo
servoMinPulseWidth~544~6~N~Lebar pulsa minimum servo (µs)
servoMaxPulseWidth~2400~6~N~Lebar pulsa maksimum servo (µs)
servoCenter~90~6~N~Sudut tengah servo
voltDivider~2~3~N~Rasio resistor pembagi tegangan
voltLow~3~3~N~Ambang peringatan tegangan rendah
voltInterval~5~3~N~Interval cek tegangan (menit)
voltPin~-1~3~N~Pin ADC tegangan baterai
voltUse~0~3~C~Periksa tegangan
wakePin~-1~3~N~Pin untuk membangunkan perangkat
wakeLevel~1~3~C~Logika pin untuk bangun (0 atau 1)
wakeUse~0~3~C~Tidur lelap pada malam hari
mqtt_active~0~2~C~Aktifkan MQTT
mqtt_broker~~2~T~IP server MQTT
mqtt_port~1883~2~N~Port server MQTT
mqtt_user~~2~T~Nama pengguna MQTT
mqtt_user_Pass~~2~T~Kata sandi MQTT
mqtt_topic_prefix~homeassistant/~2~T~Awalan topik MQTT
external_heartbeat_active~0~2~C~Aktifkan sinyal berkala eksternal
external_heartbeat_domain~~2~T~Domain atau IP penerima (mis. www.espsee.com)
external_heartbeat_uri~~2~T~URI penerima (mis. /heartbeat/)
external_heartbeat_port~443~2~N~Port penerima
external_heartbeat_token~~2~T~Token autentikasi penerima
usePing~1~0~C~Gunakan ping
teleUse~0~3~C~Rekam telemetri
teleInterval~1~3~N~Interval telemetri (detik)
RCactive~0~3~C~Aktifkan kendali jarak jauh
servoSteerPin~~4~N~Pin servo kemudi
motorRevPin~~4~N~Pin mundur motor kiri
motorFwdPin~~4~N~Pin maju motor kiri
motorRevPinR~~4~N~Pin mundur motor kanan
motorFwdPinR~~4~N~Pin maju motor kanan
lightsRCpin~~4~N~Pin keluaran lampu RC
heartbeatRC~5~4~N~Interval sinyal koneksi RC (detik)
AuxIP~~3~T~Kirim perintah RC, servo dan PG ke IP pendamping
stickXpin~~4~N~Pin kemudi tuas kendali
stickYpin~~4~N~Pin motor tuas kendali
stickzPushPin~~4~N~Pin lampu tuas kendali
stickUse~0~4~C~Gunakan tuas kendali
pwmFreq~50~4~N~Frekuensi PWM motor RC
maxSteerAngle~45~4~N~Sudut kemudi maksimum dari posisi lurus
maxTurnSpeed~50~4~N~Selisih kecepatan maksimum saat belok
maxDutyCycle~100~4~N~Siklus kerja maksimum motor % (laju)
minDutyCycle~10~4~N~Siklus kerja minimum motor % (berhenti)
allowReverse~1~4~C~Izinkan gerak mundur
autoControl~1~4~C~Hentikan motor atau luruskan kemudi saat kendali mati
waitTime~20~4~N~Jeda minimum pembaruan RC (ms)
tgramUse~0~2~C~Gunakan bot Telegram
tgramToken~~2~T~Token bot Telegram
tgramChatId~~2~T~ID obrolan Telegram
devHub~0~2~C~Tampilkan tab pusat kamera
buzzerUse~0~3~C~Gunakan buzzer aktif
buzzerPin~~3~N~Pin buzzer aktif
buzzerDuration~~3~N~Durasi bunyi (detik)
stepIN1pin~-1~5~N~Pin IN1 motor langkah
stepIN2pin~-1~5~N~Pin IN2 motor langkah
stepIN3pin~-1~5~N~Pin IN3 motor langkah
stepIN4pin~-1~5~N~Pin IN4 motor langkah
PGactive~0~3~C~Aktifkan fotogrametri
numberOfPhotos~20~5~N~Jumlah foto
RPM~1~5~N~Kecepatan meja putar (RPM)
gearing~5.7~5~N~Rasio roda gigi meja dan motor
clockwise~1~5~C~Putar meja searah jarum jam
timeForFocus~0~5~N~Durasi fokus otomatis (detik)
timeForPhoto~2~5~N~Durasi pengambilan foto (detik)
pinShutter~-1~5~N~Pin rana kamera
pinFocus~-1~5~N~Pin fokus kamera
extCam~0~5~C~Gunakan kamera eksternal
AtakePhotos~Start~5~A~Mulai fotogrametri
BabortPhotos~Abort~5~A~Batalkan fotogrametri
relayPin~-1~3~N~Pin sakelar relai
relayMode~0~3~S:Manual:Night~Cara mengaktifkan relai
relaySwitch~0~3~C~Matikan atau nyalakan relai
I2C0sda~-1~3~N~Pin SDA I2C0 jika terpisah
I2C0scl~-1~3~N~Pin SCL I2C0 jika terpisah
I2C1sda~-1~3~N~Pin SDA I2C1
I2C1scl~-1~3~N~Pin SCL I2C1
RTSP_Name~~8~T~Nama pengguna RTSP
RTSP_Pass~~8~T~Kata sandi RTSP
rtsp00Video~0~8~C~Aktifkan video RTSP
rtsp01Audio~0~8~C~Aktifkan audio RTSP
rtsp02Subtitles~0~8~C~Aktifkan takarir RTSP
rtsp03Port~554~8~N~Port server RTSP
rtsp04VideoPort~5430~8~N~Port video RTSP
rtsp05AudioPort~5432~8~N~Port audio RTSP
rtsp06SubtitlesPort~5434~8~N~Port takarir RTSP
rtsp07Ip~239.255.0.1~8~T~IP multicast RTSP
rtsp08MaxC~3~8~N~Batas koneksi multicast RTSP
rtsp09TTL~1~8~N~TTL multicast RTSP
ethCS~-1~9~N~Pin CS Ethernet
ethInt~-1~9~N~Pin interupsi Ethernet
ethRst~-1~9~N~Pin reset Ethernet
ethSclk~-1~9~N~Pin pewaktu SPI Ethernet
ethMiso~-1~9~N~Pin MISO SPI Ethernet
ethMosi~-1~9~N~Pin MOSI SPI Ethernet
gnssRxdPin~-1~3~N~RX UART GNSS
gnssTxdPin~-1~3~N~TX UART GNSS
)~";

