/*
Selama perekaman, simpan data sensor sebagai CSV untuk lembar kerja
dan SRT untuk takarir video. Pasang pustaka sensor, aktifkan dukungan
I2C dan pilih Rekam telemetri pada pengaturan periferal. Utamakan ESP32-S3.

s60sc 2023, 2024
*/

#include "appGlobals.h"

#if INCLUDE_TELEM
#if !INCLUDE_I2C
#error "Need INCLUDE_I2C true"
#endif

// Jika terpisah I2C pin tidak didefinisikan, maka perangkat telemetri I2 C
// Gunakan bersama pin kamera SIOD_GPIO_NUM dan SIOC_GPIO_NUM di camera_pins.h

#define NUM_BUFF 2 // CSV dan SRT
#define MAX_LINE_LEN 128 // Panjang maksimum satu baris telemetri terformat

TaskHandle_t peganganTelemetri = NULL;
bool telemetriGunakan = false;
static int telemetriJeda = 1;
static char* telemetriWadah[NUM_BUFF]; // csv dan srt telemetri penyangga data
static size_t highPoint[NUM_BUFF]; // indeks ke penyangga
static std::atomic<bool> merekam = false;
static char telemetriBerkasNama[FILE_NAME_LEN];
char penyanggaSrt[MAX_LINE_LEN]; // simpan setiap entri srt, untuk streaming subjudul
char csvKepala[MAX_LINE_LEN]; // tajuk kolom bagi berkas CSV
size_t bitaSrt = 0;

/*************** PENGGUNA UNTUK MODE MODIFY DILAKUKAN UNTUK REQUIRED SENSOR ******************/

// kode contoh untuk sensor BMx280 dan MPU9250 I2C 
// jika menggunakan papan GY-91 (kombinasi BMP280 + MPU9250), 
//  Selanjutnya aktifkan dukungan BMx280 dan MPU9250
// GY-91 dengan kekuatan 5V ke VIN (menggunakan LDO internal) daripada langsung 3V3

// pengguna mendefinisikan baris header CSV per perangkat yang digunakan, harus dimulai dengan sebuah koma
#define BMP_CSV ",Temperature (C),Pressure (mb),Altitude (m)"
#define BME_CSV ",Humidity (%)"
#define MPU_CSV ",Pitch°,Roll°,Heading°"
// baris isi SRT per perangkat yang digunakan harus dimulai dengan 2 spasi
#define BMP_SRT "  %0.1fC  %0.1fmb  %0.1fm"
#define BME_SRT "  %0.1fRH "
#define MPU_SRT "  P:%0.1f° R:%0.1f° H:%0.1f°"


static bool apakahBME = false;
static bool punyaBMX = false;
static bool punyaMPU = false;

static bool setupSensors() {
  // setup sensor yang diperlukan
  bool hasilOperasi = false;
#if USE_BMx280  
  if (checkI2Cdevice("BMx280")) {
    apakahBME = identifyBMx();
    strncat(csvKepala, BMP_CSV, MAX_LINE_LEN - strlen(csvKepala) - 1);
    if (apakahBME) strncat(csvKepala, BME_CSV, MAX_LINE_LEN - strlen(csvKepala) - 1);
    punyaBMX = hasilOperasi = true;
  }
#endif

#if USE_MPU
  if (checkI2Cdevice("MPUxxxx")) {
    strncat(csvKepala, MPU_CSV, MAX_LINE_LEN - strlen(csvKepala) - 1);
    punyaMPU = hasilOperasi = true;
  }
#endif

  return hasilOperasi; 
}

static void getSensorData() {
  // dapatkan data sensor dan format sebagai baris csv & masukan srt dalam penyangga
#if USE_BMx280
  if (punyaBMX) {
    float* bmxData = getBMx280();
    highPoint[0] += snprintf(telemetriWadah[0] + highPoint[0], MAX_LINE_LEN, ",%0.1f,%0.1f,%0.1f", bmxData[0], bmxData[1], bmxData[2]);
    highPoint[1] += snprintf(telemetriWadah[1] + highPoint[1], MAX_LINE_LEN, BMP_SRT, bmxData[0], bmxData[1], bmxData[2]);
    if (apakahBME) {
      highPoint[0] += snprintf(telemetriWadah[0] + highPoint[0], MAX_LINE_LEN, ",%0.1f", bmxData[3]);
      highPoint[1] += snprintf(telemetriWadah[1] + highPoint[1], MAX_LINE_LEN, BME_SRT, bmxData[3]);
    } else {
    }
  #if INCLUDE_MQTT
    if (mqtt_Aktif) {
      sprintf(tampunganJson, "{\"Temp\":\"%0.1f\", \"TIME\":\"%s\"}", bmxData[0], esp_log_system_timestamp());
      mqttPublish(tampunganJson);
    }
  #endif
  }
#endif

#if (USE_MPU)
  if (punyaMPU) {
    float* mpuData = getMPUdata();
    highPoint[0] += snprintf(telemetriWadah[0] + highPoint[0], MAX_LINE_LEN, ",%0.1f,%0.1f,%0.1f", mpuData[0], mpuData[1], mpuData[2]); 
    highPoint[1] += snprintf(telemetriWadah[1] + highPoint[1], MAX_LINE_LEN, MPU_SRT, mpuData[0], mpuData[1], mpuData[2]);  
  }
#endif
}

/*************** LEAVE CODE BELOW AS IS UNLESS YOU KNOW WHAT YOURE DOING ******************/

void storeSensorData(bool dariSiaran) {
  // dapat dipanggil dari tugas telemetri atau streaming
  if (dariSiaran) {
    // dipanggil dari tugas streaming
    if (merekam.load(std::memory_order_relaxed)) return; // sebagai sedang disimpan oleh tugas telemetri
    else highPoint[0] = highPoint[1] = 0;
  }
  size_t dataAwal = highPoint[1];
  getSensorData();
  if (!bitaSrt) { 
    bitaSrt = min(highPoint[1] - dataAwal, (size_t)(MAX_LINE_LEN - 1));
    memcpy(penyanggaSrt, telemetriWadah[1] + dataAwal, bitaSrt);
    penyanggaSrt[bitaSrt] = 0;
  }
}

static void telemetryTask(void* pvParameters) {
  uint32_t jedaSampel = 1000 * (telemetriJeda < 1 ? 1 : telemetriJeda);
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    merekam.store(true, std::memory_order_relaxed);
    int srtUrutanNomor = 1;
    uint32_t waktuSrt = 0;
    char waktuTeks[10];
    // buka berkas penyimpanan
    if (STORAGE.exists(TELETEMP)) STORAGE.remove(TELETEMP);
    if (STORAGE.exists(SRTTEMP)) STORAGE.remove(SRTTEMP);
    File telemetriBerkas = STORAGE.open(TELETEMP, FILE_WRITE);
    File berkasSrt = STORAGE.open(SRTTEMP, FILE_WRITE);
    // tulis baris header CSV ke buffer
    highPoint[0] = sprintf(telemetriWadah[0], "Time%s\n", csvKepala); 
    highPoint[1] = 0;
    
    // loop ketika merekam kamera
    while (merekam.load(std::memory_order_relaxed)) {
      uint32_t waktuMulai = millis();
      // tulis header untuk subtitel ini
      formatElapsedTime(waktuTeks, waktuSrt, true);
      highPoint[1] += snprintf(telemetriWadah[1] + highPoint[1], MAX_LINE_LEN, "%d\n%s,000 --> ", srtUrutanNomor++, waktuTeks);
      waktuSrt += jedaSampel;
      formatElapsedTime(waktuTeks, waktuSrt, true);
      highPoint[1] += snprintf(telemetriWadah[1] + highPoint[1], MAX_LINE_LEN,"%s,000\n", waktuTeks);
      // tulis waktu ini untuk baris csv dan masukan srt
      time_t epokKini = getEpoch();
      for (int i = 0; i < NUM_BUFF; i++) highPoint[i] += strftime(telemetriWadah[i] + highPoint[i], 10, "%H:%M:%S", localtime(&epokKini));
      // ambil dan simpan data dari sensor 
      storeSensorData(false);
      // tambah baris baru untuk menyelesaikan baris
      highPoint[0] += sprintf(telemetriWadah[0] + highPoint[0], "\n"); 
      highPoint[1] += sprintf(telemetriWadah[1] + highPoint[1], "\n\n");
      
      // jika penanda overflow buffer, tulis ke penyimpanan
      for (int i = 0; i < NUM_BUFF; i++) {
        if (highPoint[i] >= RAMSIZE) {
          highPoint[i] -= RAMSIZE;
          if (i) berkasSrt.write((uint8_t*)telemetriWadah[i], RAMSIZE);
          else telemetriBerkas.write((uint8_t*)telemetriWadah[i], RAMSIZE);
          // push overflow ke buffer start
          memcpy(telemetriWadah[i], telemetriWadah[i]+RAMSIZE, highPoint[i]);
        }
      }
      // tunggu jeda koleksi berikutnya
     uint32_t berlaluWaktu = millis() - waktuMulai;
     if (berlaluWaktu < jedaSampel) vTaskDelay(pdMS_TO_TICKS(jedaSampel - berlaluWaktu));
    }
    
    // menangkap selesai, menulis sisa penggemar ke penyimpanan 
    if (highPoint[0]) telemetriBerkas.write((uint8_t*)telemetriWadah[0], highPoint[0]);
    if (highPoint[1]) berkasSrt.write((uint8_t*)telemetriWadah[1], highPoint[1]);
    telemetriBerkas.close();
    berkasSrt.close();
    // ganti nama berkas temp ke nama berkas spesifik menggunakan nama berkas avi dengan ekstensi relevan
    changeExtension(telemetriBerkasNama, CSV_EXT);
    STORAGE.rename(TELETEMP, telemetriBerkasNama);
    changeExtension(telemetriBerkasNama, SRT_EXT);
    STORAGE.rename(SRTTEMP, telemetriBerkasNama);
    LOG_INF("Saved %d entries in telemetry files", srtUrutanNomor);
  }
}

void prepTelemetry() {
  // dipanggil oleh aplikasi inisialisasi
  if (telemetriGunakan) {
    telemetriJeda = jedaSrt;
    for (int i=0; i < NUM_BUFF; i++) telemetriWadah[i] = psramFound() ? (char*)ps_malloc(RAMSIZE + MAX_LINE_LEN) : (char*)malloc(RAMSIZE + MAX_LINE_LEN);
    if (setupSensors()) xTaskCreateWithCaps(&telemetryTask, "telemetryTask", TELEM_STACK_SIZE, NULL, TELEM_PRI, &peganganTelemetri, STACK_MEM);
    else telemetriGunakan = false;
    LOG_INF("Telemetry recording %s available", telemetriGunakan ? "is" : "NOT");
    debugMemory("prepTelemetry");
  }
}

bool startTelemetry() {
  // dipanggil ketika rekaman kamera dimulai
  bool hasilOperasi = true;
  if (telemetriGunakan && peganganTelemetri != NULL) xTaskNotifyGive(peganganTelemetri); // bangun tugas
  else hasilOperasi = false;
  return hasilOperasi;
}

void stopTelemetry(const char* namaBerkas) {
  // dipanggil ketika rekaman kamera berhenti
  if (telemetriGunakan) strcpy(telemetriBerkasNama, namaBerkas); 
  merekam.store(false, std::memory_order_relaxed); // Hentikan tugas
}

#endif
