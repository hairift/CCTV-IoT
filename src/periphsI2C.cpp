
// Driver I2C dan perangkat
//
// Tampilan OLED SSD1306 128*64
// PCF8591 ADC
// Suhu BM*280, tekanan, ketinggian untuk BMP280 , + kelembaban untuk BME280
// Aksel sumbu MPU6050 6 & gyro
// MPU9250 (MPU6500 + AK8963) 9 sumbu aksel & gyro
// Sensor jarak VL53L1X TOF
// DS3231 RTC
// LCD 1602 tampilan 2*16 
//
// Aktifkan makro USE_* perangkat di AI-CCTV-IoT.h
//
// s60sc 2023, 2024, 2025, 2026
// Memuat kontribusi rjsachse

#include "appGlobals.h"

#if INCLUDE_I2C

#define SENSOR_TIMEOUT 100 // Batas waktu respons sensor dalam ms
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#define I2C0_CLOCK_HZ 400000
#else
#define I2C0_CLOCK_HZ 100000
#endif
#define I2C1_CLOCK_HZ 400000

#include <Wire.h>

// Pilih pin bus I2C saat memanggil initializeI2C()
// jika pin tidak didefinisikan dengan benar untuk papan, hasil spurious akan terjadi
int I2C0sda = -1;
int I2C0scl = -1;
int I2C1sda = -1;
int I2C1scl = -1;
static byte I2CDATA[10]; // simpan data I2C yang diterima atau dikirim 
static int I2C0devices = -1;
static int I2C1devices = -1;
static bool apakahBersama = false;
  
// I2C nama perangkat, diindeks oleh alamat
static bool statusDataPerangkatKeras[128] = {false}; // apakah perangkat ada
static const char* namaKlien[128] = {
  "", "", "", "", "", "", "", "", "", "", "", "", "AK8963", "", "", "",
  "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "PY260",
  "", "", "", "", "", "", "", "LCD1602", "", "VL531LX", "", "", "", "", "", "",
  "OV2640", "", "", "", "", "", "", "", "", "", "", "", "OV5640/SSD1306", "SSD1306", "", "",
  "", "", "", "", "", "", "", "", "PCF8591", "", "", "", "", "", "", "",
  "", "", "", "", "", "", "", "", "", "", "", "", "", "", "", "",
  "OV2640", "OV2640", "", "", "", "", "", "", "MPUxxxx/DS3231", "MPUxxxx", "", "", "", "", "", "",
  "", "", "", "", "", "", "MS5611/BMx280", "BMx280/MS5611", "OV5640", "OV5640", "", "", "", "", "", ""};

static void prepI2Cdevices();

/********************* Utilitas I2C Generik ***********************/

static bool doTransmission(int alamatPerangkatKlien, bool scanning, int pilihanI2C = 0, TwoWire *iniWire = &Wire) {
  // fungsi umum digunakan untuk mengirim permintaan ke perangkat I2C dan menentukan hasil
  byte hasilAkhir = iniWire->endTransmission(true);
    /*1: data terlalu panjang untuk muat dalam buffer mengirimkan
      2: diterima NACK saat mengirimkan alamat
      3: diterima NACK saat mengirimkan data
      4: other error, e.g. switched off 
      5.2c sibuk 
      8: status pcf8591 tidak diketahui */
  if (!scanning && hasilAkhir > 0) LOG_WRN("Client %s on I2C%d at addr 0x%02X with connection error: %d", 
      namaKlien[alamatPerangkatKlien], pilihanI2C, alamatPerangkatKlien, hasilAkhir);
  return hasilAkhir == 0;
}

static void scanI2C(int pilihanI2C = 0, TwoWire *iniWire = &Wire) {
  // temukan rincian dari perangkat I2C aktif
  LOG_INF("I2C%d device scanning", pilihanI2C);
  for (byte address = 1; address < 127; address++) {
    iniWire->beginTransmission(address);
    // hanya laporkan error jika perangkat klien yang dimaksudkan untuk hadir
    if (doTransmission(address, true, pilihanI2C, iniWire)) {
      LOG_INF("I2C device %s present on I2C%d at address: 0x%02X", namaKlien[address], pilihanI2C, address);
      pilihanI2C ? I2C1devices++ : I2C0devices++;
      statusDataPerangkatKeras[address] = true;
    }
  }
  LOG_INF("I2C%d devices found: %d", pilihanI2C, pilihanI2C ? I2C1devices : I2C0devices);
}

static bool getI2Cdata(uint8_t alamatPerangkatKlien, uint8_t kendaliBitaTunggal, uint8_t jumlahBita, int pilihanI2C = 0, TwoWire *iniWire = &Wire) {
  // kirim perintah ke klien I2C dan terima respon
  // Alamat klien adalah alamat I2C
  // kontrol Byte adalah instruksi kontrol
  // jumlahBita adalah jumlah dari bytes untuk diminta
  iniWire->beginTransmission(alamatPerangkatKlien);  // pilih klien mana yang akan digunakan
  iniWire->write(kendaliBitaTunggal);             // kirim perintah perangkat
  if (doTransmission(alamatPerangkatKlien, true, pilihanI2C, iniWire)) {
    // get jumlah yang diperlukan dari byte
    iniWire->requestFrom(alamatPerangkatKlien, jumlahBita);
    iniWire->readBytes(I2CDATA, jumlahBita);
    return doTransmission(alamatPerangkatKlien, false, pilihanI2C, iniWire);
  }
  return false;
}

static bool sendI2Cdata(int alamatPerangkatKlien, uint8_t kendaliBitaTunggal, uint8_t jumlahBita, int pilihanI2C = 0, TwoWire *iniWire = &Wire) {
  // kirim data ke perangkat I2C
  // Alamat klien adalah alamat I2C
  // kontrol Byte adalah instruksi kontrol
  // numBYtes adalah jumlah bytes yang akan dikirim
  iniWire->beginTransmission(alamatPerangkatKlien);
  if (kendaliBitaTunggal) iniWire->write(kendaliBitaTunggal);
  for (int i=jumlahBita-1; i>=0; i--) iniWire->write(I2CDATA[i]);
  return doTransmission(alamatPerangkatKlien, false, pilihanI2C, iniWire);
}

bool shareI2C(int sdaBerbagi, int sclBerbagi) {
  // menerapkan definisi pin kamera jika I2C0 untuk dibagikan dengan kamera
  /* perlu arduino-esp32 core v3.3.0 atau lebih tinggi */
  if (I2C0sda < 0) { 
    // I2C bus berbagi dengan kamera periferal lain, eg
    I2C0sda = sdaBerbagi;
    I2C0scl = sclBerbagi;
    apakahBersama = true;
    Wire.begin(sdaBerbagi, sclBerbagi); // Bergabunglah dengan bus I2C sebagai master
    Wire.setClock(I2C0_CLOCK_HZ);
    LOG_INF("I2C bus shared with camera");
  }
  return apakahBersama;
}

static bool setupI2C0() {
  // mulai port I2C0 jika tidak dibagi
  if (I2C0sda == I2C0scl) {
    LOG_WRN("I2C0 pins not defined: %d, %d", I2C0sda, I2C0scl);
    return false;
  }
  if (!apakahBersama) {
    Wire.begin(I2C0sda, I2C0scl);  // Bergabunglah dengan bus I2C sebagai master
    Wire.setClock(I2C0_CLOCK_HZ);  // baku 100kHz, maksimal 400kHza
  }
  LOG_INF("%sI2C0 initialised at %ldkHz using pins SDA: %d, SCL: %d", apakahBersama ? "Shared " : "", 
      Wire.getClock() / 1000, I2C0sda, I2C0scl);
  I2C0devices = 0;
  scanI2C(0, &Wire);
  return I2C0devices > 0 ? true : false;
}

static bool setupI2C1() {
  // mulai port I2C1 jika bukan EXP32C3
#if defined(CONFIG_IDF_TARGET_ESP32C3)
  return false;
#else
  // mulai I2C1 jika pin didefinisikan
  if (I2C1sda == I2C1scl) {
    LOG_WRN("I2C1 pins not defined: %d, %d", I2C1sda, I2C1scl);
    return false;
  }
  // Peniti I2C1 didefinisikan
  Wire1.begin(I2C1sda, I2C1scl);  // Bergabunglah dengan bus I2C sebagai master
  Wire1.setClock(I2C1_CLOCK_HZ);  // baku 100kHz, maksimal 400kHza
  LOG_INF("I2C1 initialised at %ldkHz using pins SDA: %d, SCL: %d", Wire.getClock() / 1000, I2C1sda, I2C1scl);
  I2C1devices = 0;
  scanI2C(1, &Wire1);
  return I2C1devices > 0 ? true : false;
#endif
}

bool prepI2C() {
  if (!setupI2C0() && !setupI2C1()) {
    LOG_WRN("No I2C devices available");
    return false;
  } else prepI2Cdevices();
  return true;
}


/***************************************** Tampilan OLED *************************************/

#define SSD1306_BIaddr 0x3d // OLED bawaan
#define SSD1306_Extaddr 0x3c // OLED eksternal, alamat juga dipakai OV5640
#if USE_SSD1306

#if __has_include("../libraries/ESP8266_and_ESP32_OLED_driver_for_SSD1306_displays/src/SSD1306Wire.h")
#include "SSD1306Wire.h"  // https://github.com/ThingPulse/esp8266-oled-ssd1306

SSD1306Wire oledBI(SSD1306_BIaddr);
SSD1306Wire oledExt(SSD1306_Extaddr);
SSD1306Wire* iniOled;

static bool oledOK = false;
bool balikkanOled = false; // benar jika pin berorientasi di atas tampilan

// Tampilan OLED SSD1306 128*64
void oledLine(const char* msg, int hpos, int vpos, int msgwidth, int fontsize) { 
  // tampilkan pesan teks di tampilan SSD1306 OLED 
  // untuk menghindari berkedip-kedip, hanya panggilan secara berkala
  // args: string pesan, awal piksel horizontal, awal vertikal pikler, lebar untuk membersihkan, jenis font
  // bersihkan baris asli
  if (oledOK) {
    iniOled->setTextAlignment(TEXT_ALIGN_LEFT);
    iniOled->setColor(BLACK);
    iniOled->fillRect(hpos, vpos, msgwidth, fontsize*5/4); // memungkinkan ekor pada fonta
    // tampilkan teks yang diberikan, ukuran huruf 10, 16, 24, dimulai dari piksel horiz hpos & piklex vertikal vpos
    iniOled->setFont(ArialMT_Plain_10);
    if (fontsize == 16) iniOled->setFont(ArialMT_Plain_16);
    if (fontsize == 24) iniOled->setFont(ArialMT_Plain_24);
    iniOled->setColor(WHITE);
    iniOled->drawString(hpos, vpos, msg);
  }
}

static void tellTale() { 
  static bool ledKeadaan = false;
  ledKeadaan = !ledKeadaan;
  static const char* tellTaleTeks[] = {"*", ""}; // menunjukkan bahwa oled (& I2C) sedang berjalan
  oledLine(tellTaleTeks[ledKeadaan],124,60,4,10); 
}

void oledDisplay() {
  if (oledOK) {
    tellTale();   // Burung hantu bertubi-tubi
    iniOled->display();
  }
}

static bool setupOled() {
  if (!oledOK) {
    oledOK = true;
    if (statusDataPerangkatKeras[SSD1306_BIaddr]) iniOled = &oledBI;
    else if (statusDataPerangkatKeras[SSD1306_Extaddr]) iniOled = &oledExt;
    else oledOK = false;
    if (oledOK) {
      iniOled->end();
      if (iniOled->init()) { if (balikkanOled) iniOled->flipScreenVertically(); }
      else oledOK = false;
    }
    if (!oledOK) LOG_WRN("SSD1306 oled not available");
  }
  return oledOK;
}

void finalMsg(const char* finalTxt) {
  if (oledOK) {
    // tampilkan pesan pada layar oled persisten sebelum esp32 tertidur
    iniOled->resetDisplay();
    oledLine(finalTxt,0,0,128,16);
    iniOled->display();
    delay(2000); // tampilkan tag
  }
}

#else
#error "Need to install ESP8266_and_ESP32_OLED_driver_for_SSD1306_displays library"
#endif

#endif // USE_SSD1306

/*********************** PCF8591 ************************/

#define PCF8591addr 0x48 // ADC PCF8591

byte* getPCF8591() { // kanal analog
/*   
   Modul YL-40
   kembalikan 4 ADC channel 8 bit nilai, menggunakan instruksi kontrol peningkatan otomatis
   Perintah PC8591:
   bits 0-1: channel 0 (00) -> 3 (11)
   bit 3: autoincrement
   bit 4-5: input pemrograman, input terpisah (00), dll
   bit 6: analog diluar aktif
  */
  static byte PCF8591[4] = {0}; 
  if (statusDataPerangkatKeras[PCF8591addr]) {
    if (getI2Cdata(PCF8591addr, 0x44, 5)) {
      // perlu membaca 5 byte, tetapi abaikan pertama karena ini adalah kanal 0 sebelumnya
      // order high -> low channels 3 2 1 0
      for (int i = 0; i < 4; i++) PCF8591[i] = smoothAnalog(I2CDATA[i + 1]);
    } 
  } else LOG_WRN("PCF8591 ADC not available");
  return PCF8591;
}

/******************************* BMP280 / BME280 ******************************/

#define BMx280_Def 0x76 // Alamat bawaan BMX280
#define BMx280_Alt 0x77 // Alamat alternatif BMX280
static bool BMx280ok = false;

#if USE_BMx280
#define IS_POLLABLE

#define BME_ID 0x60
#define BMP_ID 0x58
#define STD_PRESSURE 1013.25f // Tekanan acuan permukaan laut dalam mB atau hPa
#define DEGREE_SYMBOL "\xC2\xB0"

#if __has_include("../libraries/SparkFun_BME280/src/SparkFunBME280.h")
#include <SparkFunBME280.h>

static float BMx280[4] = {0};
static bool apakahBME = false;
static float pressureMSL = STD_PRESSURE;
BME280 bmp;

#define EXT_MSL_HOST "api.open-meteo.com"
#define EXT_MSL_PATH "/v1/forecast?latitude=%0.6f&longitude=%0.6f&current=pressure_msl"

static float getSeaLevelPressure() {
  // Dapatkan Tekanan Tingkat Laut yang Mean untuk lokasi yang diberikan
  NetworkClient hclient;
  char nilaiSingkatJson[FILE_NAME_LEN] = "";
  if (remoteServerConnect(hclient, EXT_MSL_HOST, HTTP_PORT, GETEXTMSL)) {
    HTTPClient http;
    int httpKode = HTTP_CODE_NOT_FOUND;
    char luarMslJalur[100];
    sprintf(luarMslJalur, EXT_MSL_PATH, latLon[0], latLon[1]);
    if (http.begin(hclient, EXT_MSL_HOST, HTTP_PORT, luarMslJalur)) {
      httpKode = http.GET();
      if (httpKode == HTTP_CODE_OK) {
        String payload = http.getString();
        if (!getJsonValue(payload.c_str(), "pressure_msl", nilaiSingkatJson, nullptr, 2)) LOG_WRN("'pressure_msl' field not present");
      } else LOG_WRN("MSL pressure request failed, error: %s", http.errorToString(httpKode).c_str());    
      http.end();
    }
    remoteServerClose(hclient);
  }
  return nilaiSingkatJson[0] ? atof(nilaiSingkatJson) : STD_PRESSURE; // Dalam hPa atau bar
}

static bool setupBMx() {
  // setup BMx280 jika tersedia
  if (!BMx280ok) {
    BMx280ok = true;
    int bmpAlamatPerangkat = 0;
    if (statusDataPerangkatKeras[BMx280_Def]) bmpAlamatPerangkat = BMx280_Def;
    else if (statusDataPerangkatKeras[BMx280_Alt]) bmpAlamatPerangkat = BMx280_Alt;
    else BMx280ok = false;
    if (BMx280ok) {
      bmp.setI2CAddress(bmpAlamatPerangkat);
      BMx280ok = bmp.beginI2C(Wire);
      if (BMx280ok) {
        uint8_t chipID = bmp.begin();  // frig untuk mendapatkan mengidentifikasi chip
        if (chipID == BME_ID) apakahBME = true;
        else if (chipID != BMP_ID) BMx280ok = false;
        if (BMx280ok) {
          // pengaturan yang berlaku
          bmp.setFilter(1);              // 0 sampai 4 valid. Naikkan jika perlu pengurangan cuci prop
          bmp.setStandbyTime(0);         // 0.5ms
          bmp.setTempOverSample(1);      // 0 sampai 16 valid. 0 menonaktifkan penginderaan suhu.
          bmp.setPressureOverSample(4);  // 0 sampai 16 valid. 0 menonaktifkan penginderaan tekanan.
          if (apakahBME) bmp.setHumidityOverSample(1);
          bmp.setMode(MODE_NORMAL);  //MODE_SLEEP, MODEFORCED, MIDE_NORMAL valid.
          pressureMSL = getSeaLevelPressure();
          bmp.setReferencePressure(pressureMSL * 100.0);
          LOG_INF("BM%c280 settings complete, local MSL pressure %0.1fhPa @ Lat %0.6f / Lon %0.6f",
                        apakahBME ? 'E' : 'P', pressureMSL, latLon[0], latLon[1]);
        } else LOG_WRN("Unknown BMx280 chip id 0x%02X", chipID);
      }
    }
    if (!BMx280ok) LOG_WRN("BM%c280 not available - check wiring", apakahBME ? 'E' : 'P');
  }
  return BMx280ok;
}

float* updateBMx280() {
  // mendapatkan dan tekanan toko, suhu, ketinggian, kelembaban
  if (BMx280ok) {
    BMx280[0] = bmp.readTempC();                     // celsius
    BMx280[1] = bmp.readFloatPressure() / 100.0f;     // hPa / mb
    BMx280[2] = bmp.readFloatAltitudeMeters();       // ketinggian dalam meter
    if (apakahBME) BMx280[3] = bmp.readFloatHumidity();  // % Kelembaban relatif
  }
  return BMx280;
}

float* getBMx280() {
  return BMx280;
}

bool identifyBMx() {
  return apakahBME;
}

#else
#error "Need to install SparkFun_BME280 library"
#endif // __has_include

#endif // USE_BMx280


/**************************** MPU6050 / MPU9250 ******************************/

#define MPUxxxx_HIGH 0x69 // Alamat I2C MPU6050 atau MPU9250 saat AD0 tinggi
#define MPUxxxx_LOW 0x68  // Alamat I2C MPU6050 atau MPU9250 saat AD0 terhubung ke ground
static bool MPU9250ok = false;
static bool MPU6050ok = false;

#if USE_MPU
#define IS_POLLABLE

// Identifier model MPU
#define MPU9250_ID 0x71
#define MPU9255_ID 0x73
#define MPU6500_ID 0x70
#define MPU6050_ID 0x68
#define WHOAMI_REG 0x75

static float mpuData[11] = {0};
static char mpuModel[10] = "Unknown";
static bool punyaMag = false;
static uint8_t MPUaddr;

/********************************* MPU9250 ********************************/

/*
MPU9250 on GY-91
VIN: Voltage Supply Pin for > 3V3, if not used can be connected to pull high SDO/SAO or CSB
3V3: 3.3v Keluaran Regulator / atau 3V 3 masukan
GND: 0V Power Supply
SCL: Jam I2C 
SDA: Data I2C 
SDO/SAO: I2C Pilihan Alamat MPU9250, tarik tinggi untuk addr Alt
NCS: n/a
CSB: I2C Pilihan Alamat BMP280, tarik tinggi untuk alt addr
*/

#if __has_include("../libraries/MPU9250_WE/src/MPU9250_WE.h")
#include <MPU9250_WE.h>
#define USE_MPU9250

MPU9250_WE mpuLo_0 = MPU9250_WE(&Wire, MPUxxxx_LOW);
MPU9250_WE mpuHi_0 = MPU9250_WE(&Wire, MPUxxxx_HIGH);
#if !defined(CONFIG_IDF_TARGET_ESP32C3)
MPU9250_WE mpuLo_1 = MPU9250_WE(&Wire1, MPUxxxx_LOW);
MPU9250_WE mpuHi_1 = MPU9250_WE(&Wire1, MPUxxxx_HIGH);
#endif
MPU9250_WE *mpu;

// Orientasi sumbu accel di GY-91:
// - X: sisi pendek (pitch)
// - Y: sisi panjang (roll)
// Sumbu Z ke atas, sudut arah terhadap utara sejati
// Catatan internal AK8963 magnetometer berada di alamat 0x0C
#define LOCAL_MAG_DECLINATION 0.0f // Dapat diatur manual tanpa pembaruan web
#define EXT_MAG_HOST "geomag.bgs.ac.uk"
#define EXT_MAG_PATH "/web_service/GMModels/wmm/2025/?latitude=%0.6f&longitude=%0.6f&format=json"
static float magDecl = LOCAL_MAG_DECLINATION;

static float getMagneticDeclination() {
  // Dapatkan Dobrak Magnetik untuk lokasi diberikan untuk kompas magnetik benar untuk True North
  NetworkClient hclient;
  char nilaiSingkatJson[FILE_NAME_LEN] = "";
  float tandaNilai = 1.0f;
  float sudut = 0.0f;
  if (remoteServerConnect(hclient, EXT_MAG_HOST, HTTP_PORT, GETEXTMAG)) {
    HTTPClient http;
    int httpKode = HTTP_CODE_NOT_FOUND;
    char luarMagJalur[100];
    sprintf(luarMagJalur, EXT_MAG_PATH, latLon[0], latLon[1]);
    if (http.begin(hclient, EXT_MAG_HOST, HTTP_PORT, luarMagJalur)) {
      httpKode = http.GET();
      if (httpKode == HTTP_CODE_OK) {
        String payload = http.getString();
        if (getJsonValue(payload.c_str(), "declination", nilaiSingkatJson, "value")) {
          sudut = atof(nilaiSingkatJson);
          if (getJsonValue(payload.c_str(), "declination", nilaiSingkatJson, "units")) {
            if (strstr(nilaiSingkatJson, "west")) tandaNilai = -1.0f;
          }
        } else LOG_WRN("'declination' field not present");
      } else LOG_WRN("Magnetic declination request failed, error: %s", http.errorToString(httpKode).c_str());    
      http.end();
    }
    remoteServerClose(hclient);
  }
  return nilaiSingkatJson[0] ? tandaNilai * sudut : LOCAL_MAG_DECLINATION; // dalam derajat
}

static float m00, m01, m10, m11;   // kendaraan x = m00*sx + m01*sy, kendaraan y = m10*s x m11*sy

#ifdef GY91_ORIENTATION
void setGY91orientation() {
  // Arah ke arah GY-91 MPU9250 X sumbu menghadap relatif untuk host gerak maju
  switch (GY91_ORIENTATION) {
    case 0: m00 = 1; m01 = 0; m10 = 0; m11 = 1; break; // forward 
    case 1: m00 = 0; m01 = -1; m10 = 1; m11 = 0; break; // right
    case 2: m00 = -1; m01 = 0; m10 = 0; m11= -1; break; // rear
    case 3: m00 = 0; m01 = 1; m10 = -1; m11 = 0; break; // left
  }
}
#endif

static inline float fastAtan2(float y, float x) {   
  // error dibawah 0.1 derajat
  float ax = fabsf(x), ay = fabsf(y);
  float mx = fmaxf(ax, ay), mn = fminf(ax, ay);
  if (mx == 0.0f) return 0.0f;
  float a = mn / mx, s = a * a;
  float r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
  if (ay > ax) r = 1.57079637f - r;
  if (x < 0.0f) r = 3.14159274f - r;
  return (y < 0.0f) ? -r : r;
}

float* updateMPU9250data() {
  // mendapatkan data dari MPU9250 dan kembali sebagai array
  if (MPU9250ok) {
    xyzFloat s = mpu->getGValues();
    xyzFloat sg = mpu->getGyrValues();

    float ax = m00*s.x + m01*s.y;
    float ay = m10*s.x + m11*s.y;
    float az = s.z;
    float gx = m00*sg.x + m01*sg.y;
    float gy = m10*sg.x + m11*sg.y;
    float gz = sg.z;
    float yz2 = ay*ay + az*az;

    mpuData[0] = fastAtan2(-ax, sqrtf(yz2)) * RAD_TO_DEG;  // pitch
    mpuData[1] = fastAtan2(ay, az) * RAD_TO_DEG;  // roll
    mpuData[3] = mpu->getTemperature();
    mpuData[4] = gx;  
    mpuData[5] = gy;  
    mpuData[6] = gz;
    mpuData[7] = ax;  
    mpuData[8] = ay;  
    mpuData[9] = az;
    mpuData[10] = sqrtf(yz2 + ax*ax); // resultantG(a);
#if !INCLUDE_DRONE
    xyzFloat m = mpu->getMagValues();
    // Asumsikan X = Timur, Y = Utara, Z = tingkat vertikal dan perangkat (tidak miring)
    const float degrees = atan2(m.x, m.y) * 180 / PI;
    mpuData[2] = magDecl + fmod(fmod(degrees, 360.0f) + 360.0f, 360.0f); // kompas utara
#endif
  }
  return mpuData;
}

static bool setupMPU9250(int whichI2c = 0) {
  if (!MPU9250ok) {
    if (whichI2c == 0) mpu = (MPUaddr) == MPUxxxx_HIGH ? &mpuHi_0 : &mpuLo_0; // default 12C0
#if !defined(CONFIG_IDF_TARGET_ESP32C3)
    else mpu = (MPUaddr) == MPUxxxx_HIGH ? &mpuHi_1 : &mpuLo_1; // I2C1
#endif
    if (mpu->init()) {
      delay(1000);  // Periode kalibrasi - drone harus berada di tingkat dan masih
      mpu->autoOffsets();
      mpu->enableGyrDLPF();
      mpu->setGyrDLPF(MPU9250_DLPF_2);           // 92Hz filter bandwidth
      mpu->setGyrRange(MPU9250_GYRO_RANGE_500);  // 500 deg/detik
      mpu->enableAccDLPF(true);
      mpu->setAccDLPF(MPU9250_DLPF_4);         // 20Hz filter bandwidth
      mpu->setAccRange(MPU9250_ACC_RANGE_4G);  // dengung kecepatan rendah
      mpu->setSampleRateDivider(4);            // Tingkat keluaran 250Hz
#if !INCLUDE_DRONE
      // persiapan magnetometer
      magDecl = getMagneticDeclination();
      if (mpu->initMagnetometer()) {
        mpu->setMagOpMode(AK8963_CONT_MODE_8HZ);  // terus menerus di 8Hz

        LOG_INF("MPU magnetometer calibrated, local magnetic declination %0.3f° @ Lat %0.6f / Lon %0.6f", magDecl, latLon[0], latLon[1]);
      } else punyaMag = false;
#endif
      MPU9250ok = true;
      LOG_INF("%s calibrated and settings applied", mpuModel);
    } else LOG_WRN("%s not available - check wiring", mpuModel);
  } 
  return MPU9250ok;
}

#else
#error "Need to install MPU9250 library"
#endif // __has_include

#ifndef USE_MPU9250
static bool setupMPU9250(int pilihanI2C) {return false;} // dummy
#endif

/********************************* MPU6050 ********************************/

// Untuk penggunaan sederhana sebagai sensor gerak atau sudut miring MPU6050 akselerometer dapat digunakan tanpa pustaka
// Definisi MPU6050 - bukan giroskop
#define SENS_2G (32768.0/2.0) // Pembagi sensitivitas 2G
#define ACCEL_BYTES 6 // Dua bita per sumbu
#define CONFIG 0x1A
#define ACCEL_CONFIG 0x1C
#define ACCEL_XOUT_H 0x3B
#define PWR_MGMT_1 0x6B

bool sleepMPU6050(bool jalankanTidur) {
  // matikan atau bangunkan MPU6050 
  I2CDATA[0] = jalankanTidur ? 0x40 : 0x01;
  // Atur register PWR_MGMT_1 ke mode tidur
  return sendI2Cdata(MPUaddr, PWR_MGMT_1, 1);
}

static bool setupMPU6050() {
  if (!MPU6050ok) {
    // Gunakan rentang penuh
    I2CDATA[0] = 0x00; 
    MPU6050ok = sendI2Cdata(MPUaddr, CONFIG, 1);
    // membangunkan sensor 
    if (MPU6050ok) MPU6050ok = sleepMPU6050(false);
  } 
  return MPU6050ok;
}

static void updateMPU6050data() {
  // mendapatkan data dari MPU6050 dan menyimpan dalam array
  if (MPU6050ok) {
    if (getI2Cdata(MPUaddr, ACCEL_XOUT_H, ACCEL_BYTES+2)) { 
      // baca 3 sumbu akselerometer & suhu
      int16_t raw[4]; // X, Y, Z, Temp
      float axes[4];
      for (int i=0; i<4; i++) raw[i] = I2CDATA[i*2] << 8 | I2CDATA[(i*2)+1]; 
      // setiap nilai kekuatan G sumbu, lurus ke bawah adalah 1.0 jika stasioner
      for (int i=0; i<3; i++) axes[i] = (float)raw[i] / SENS_2G;
      // menentukan gravitasi dari semua 3 sumbu (tidak ada kecepatan linear)
      float gXYZ = sqrt(pow(axes[0],2)+pow(axes[1],2)+pow(axes[2],2));
      LOG_VRB("gXYZ should be close to 1, is: %0.2f", gXYZ);
      // pitch dalam derajat - sumbu X
      float rasio = axes[0] / gXYZ;
      mpuData[0] = (float)((rasio < 0.5) ? 90-fabsf(asin(rasio)*RAD_TO_DEG) : fabsf(acos(rasio)*RAD_TO_DEG));
      // roll dalam derajat - sumbu Y 
      rasio = axes[1] / gXYZ;
      mpuData[1] = (float)((rasio < 0.5) ? 90-fabsf(asin(rasio)*RAD_TO_DEG) : fabsf(acos(rasio)*RAD_TO_DEG));
      // yaw dalam derajat - sumbu Z (tidak akurat sebagai gravitasi adalah konstan)
      rasio = axes[2] / gXYZ;
      mpuData[2] = (float)((rasio < 0.5) ? 90-fabsf(asin(rasio)*RAD_TO_DEG) : fabsf(acos(rasio)*RAD_TO_DEG));
      // temperatur dalam derajat celsius
      mpuData[3] = ((float)raw[3] / 340.0) + 36.53; 
    }
  }
}

/********************************* MPU umum ********************************/

static bool setupMPU(int pilihanI2C = 0) {
  // identifikasi model MPU
  bool MPUok = true;
  if (statusDataPerangkatKeras[MPUxxxx_HIGH]) MPUaddr = MPUxxxx_HIGH;
  else if (statusDataPerangkatKeras[MPUxxxx_LOW]) MPUaddr = MPUxxxx_LOW;
  else MPUok = false;
  if (MPUok) {
    if (pilihanI2C == 0) MPUok = getI2Cdata(MPUaddr, WHOAMI_REG, 1);
#if !defined(CONFIG_IDF_TARGET_ESP32C3)
    if (pilihanI2C == 0) MPUok = getI2Cdata(MPUaddr, WHOAMI_REG, 1, 1, &Wire1);
#endif
    if (MPUok) {
      // menentukan model IMU menggunakan register whoami
      byte iData = I2CDATA[0];
      if (iData == MPU6050_ID) strcpy(mpuModel, "MPU6050");
      if (iData == MPU6500_ID) strcpy(mpuModel, "MPU6520");
      if (iData == MPU9250_ID) {
        strcpy(mpuModel, "MPU9250");
        punyaMag = true;
      }
      if (iData == MPU9255_ID) {
        strcpy(mpuModel, "MPU9255");
        punyaMag = true;
      }
    }
    MPUok = punyaMag ? setupMPU9250(pilihanI2C) : setupMPU6050();
    if (MPUok) LOG_INF("%s available", mpuModel);
    else LOG_WRN("%s not available", mpuModel);
  } else LOG_WRN("MPU not found on I2C%d - check wiring", pilihanI2C);
  return MPUok;
}

float* getMPUdata() {
  return mpuData;
}

bool identifyMPU(char* _mpuModel) {
  strcpy(_mpuModel, mpuModel);
  return punyaMag;
}

#endif // USE_MPU

/********************************* VL53L1X TOF ************************************/

#define TOF_ADDR 0x29

#if USE_VL53L1X

#if __has_include("../libraries/SparkFun_VL53L1X_4m_Laser_Distance_Sensor/src/SparkFun_VL53L1X.h")
#include <SparkFun_VL53L1X.h>

SFEVL53L1X tof[2];
static bool tofOK[2] = {false, false};

static bool setupTOF(uint8_t pilihanI2C = 0) {
  if (statusDataPerangkatKeras[TOF_ADDR]) {
    if (pilihanI2C == 0) tofOK[0] = tof[0].begin(Wire);
    else tofOK[1] = tof[1].begin(Wire1);
    tofOK[pilihanI2C] = !tofOK[pilihanI2C]; // sebagai imbalan 0 baik
    if (tofOK[pilihanI2C]) {
      tof[pilihanI2C].setDistanceModeLong();
      tof[pilihanI2C].setTimingBudgetInMs(33);        // ~33 ms per pengukuran
      tof[pilihanI2C].setIntermeasurementPeriod(33);  // Minimal sebesar alokasi waktu pengukuran
      tof[pilihanI2C].startRanging();                 // mulai rangsang terus-menerus
    }
  }
  if (!tofOK[pilihanI2C]) LOG_WRN("VL53L1X on I2C%d not found - check wiring", pilihanI2C);
  return tofOK[pilihanI2C];
}

uint16_t getTofData(uint8_t pilihanI2C) {
  static uint16_t rentangMm = 0;
  if (tofOK[pilihanI2C]) {
    if (tof[pilihanI2C].checkForDataReady()) {
      rentangMm = tof[pilihanI2C].getDistance();
      tof[pilihanI2C].clearInterrupt(); // diperlukan setelah setiap membaca untuk memicu pengukuran berikutnya
    }
  } else rentangMm = 0; // tanda tidak tersedia
  return rentangMm; // pembacaan sebelumnya digunakan bila yang baru tidak diterima
}

#else
#error "Need to install SparkFun_VL53L1X_4m_Laser_Distance_Sensor library"
#endif

#endif  // USE_VL53L1X


/********************************* DS3231 RTC ************************************/

#define DS3231_RTC 0x68 // Jam waktu nyata, alamat dapat bertabrakan dengan MPU6050
#if USE_DS3231
#include "driver/rtc_io.h"
#if __has_include("../libraries/Rtc_by_Makuna/src/RtcDS3231.h")
#include <RtcDS3231.h> // https://github.com/Makuna/Rtc/wiki

RtcDS3231<TwoWire> Rtc(Wire);
static bool DS3231ok = false;
static std::atomic<bool> RTCalarmFlag = false;

static void IRAM_ATTR RTCalarmISR() {
  RTCalarmFlag.store(true, std::memory_order_relaxed);
}

static bool setupRTC() {
  // CONNECTIONS:
  // DS3231 SDA --> SDA
  // DS3231 SCL --> SCL
  // VCC DS3231 ke 3,3 V atau 5 V
  // DS3231 GND --> GND
  // DS3231 SQW --> Alarm Interrupt Pin - needs pullup

  // Atur pin interupsi sebagai masukan dengan resistor penarik ke atas
  static int SQWpin = -1; // perlu item konfigurasi
  if (!DS3231ok) {
    if (statusDataPerangkatKeras[DS3231_RTC]) {
      pinMode(SQWpin, INPUT_PULLUP);

      Rtc.Begin();
      RtcDateTime compiled = RtcDateTime(__DATE__, __TIME__); // waktu kompilasi
      if (!Rtc.IsDateTimeValid()) {
        LOG_WRN("RTC lost confidence in the DateTime");
        Rtc.SetDateTime(compiled);
      }

      if (!Rtc.GetIsRunning()) {
        LOG_WRN("RTC was not actively running, starting now");
        Rtc.SetIsRunning(true);
      }

      RtcDateTime sekarang = Rtc.GetDateTime();
      if (sekarang < compiled) {
        LOG_WRN("RTC is older than compile time, updating DateTime");
        Rtc.SetDateTime(compiled);
      }
      
      Rtc.Enable32kHzPin(false);
      Rtc.SetSquareWavePin(DS3231SquareWavePin_ModeAlarmBoth); // Atur sebagai keluaran alarm
      Rtc.LatchAlarmsTriggeredFlags();  // membuang keadaan alarm lama
      // mengganggu pengaturan alarm 
      attachInterrupt(digitalPinToInterrupt(SQWpin), RTCalarmISR, FALLING);
      
      DS3231ok = true;
    } else DS3231ok = false;
  }
  if (!DS3231ok) LOG_WRN("DS3231 RTC not available");
  return DS3231ok;
}

int cycleRange(int nilaiSingkatKini, int nilaiSingkatMinimum, int nilaiSingkatMaksimum) {
  // nilai putaran siklus
  if (nilaiSingkatKini < nilaiSingkatMinimum) return nilaiSingkatMaksimum;
  if (nilaiSingkatKini > nilaiSingkatMaksimum) return nilaiSingkatMinimum;
  return nilaiSingkatKini;
}

void setRTCintervalAlarm(int jamAlarm, int minimumAlarm) {
  // Alarm 1 dapat sekali per detik, atau pada waktu tertentu - detik akurasi
  // Digunakan di sini untuk mengulangi waktu jeda (jam & menit jeda) - jadi atur beberapa kali
  // Jalankan pada detik ke-30 agar tidak bertabrakan dengan setRTCrolloverAlarm()
  // args adalah jam dan mins terjadi setelah waktu saat ini
  if (DS3231ok) {
    int menitTotal = Rtc.GetDateTime().Minute() + minimumAlarm;
    int berikutMinimum   = menitTotal % 60;
    int berikutJam  = cycleRange(Rtc.GetDateTime().Hour() + jamAlarm + menitTotal / 60, 0, 23);
    DS3231AlarmOne alarm1(0, berikutJam, berikutMinimum, 30, DS3231AlarmOneControl_HoursMinutesSecondsMatch);
    Rtc.SetAlarmOne(alarm1);
  }
}

void setRTCspecificAlarm(int jamAlarm, int minimumAlarm) {
  // Alarm 1 dapat sekali per detik, atau pada waktu tertentu - detik akurasi
  // Digunakan di sini untuk waktu tertentu (jam & menit hari) - jadi dapat diatur beberapa kali
  // Jalankan pada detik ke-30 agar tidak bertabrakan dengan setRTCrolloverAlarm()
  // args adalah jam dan menit tertentu dari hari untuk terjadi
  if (DS3231ok) {
    DS3231AlarmOne alarm1(0, jamAlarm, minimumAlarm, 30, DS3231AlarmOneControl_HoursMinutesSecondsMatch);
    Rtc.SetAlarmOne(alarm1);
  }
}

void setRTCrolloverAlarm(int jamAlarm, int minimumAlarm) {
  // Alarm 2 dapat sekali per menit, atau pada keakuratan waktu tertentu - menit
  // Digunakan di sini untuk rollover harian alarm - set sekali
  if (DS3231ok) {
    DS3231AlarmTwo alarm2(0, jamAlarm, minimumAlarm, DS3231AlarmTwoControl_HoursMinutesMatch);
    Rtc.SetAlarmTwo(alarm2);
  }
}

uint32_t getRTCtime() {
  // mendapatkan waktu RTC saat ini sebagai epoch
  if (DS3231ok) {
    if (!Rtc.IsDateTimeValid()) LOG_WRN("RTC lost confidence in the DateTime!");
    return Rtc.GetDateTime().Unix32Time();
  }
  return 0;
}

int RTCalarmed() {
  // periksa apakah alarm RTC terjadi dan kembalikan nomor alarm
  int wasDipicu = 0;
  if (DS3231ok) {
    if (RTCalarmFlag.exchange(false, std::memory_order_relaxed)) {
      DS3231AlarmFlag penanda = Rtc.LatchAlarmsTriggeredFlags(); // yang alarm dipicu dan reset untuk berikutnya
      if (penanda & DS3231AlarmFlag_Alarm1) wasDipicu = 1; 
      if (penanda & DS3231AlarmFlag_Alarm2) wasDipicu = 2;
    }
  }
  return wasDipicu;
}

float RTCtemperature() {
  // suhu internal DS3231
  if (DS3231ok) {
    RtcTemperature sementara = Rtc.GetTemperature();
    return sementara.AsFloatDegC();
  }
  return 0;
}

void RTCdatetime(char* datestring, int datestringPanjang) {
  // kembalikan RTC tanggal string waktu yang terformat
  if (DS3231ok) {
    if (!Rtc.IsDateTimeValid()) LOG_WRN("RTC lost confidence in the DateTime!");
    RtcDateTime dt = Rtc.GetDateTime(); // detik sejak 1 Januari 2000
    snprintf(datestring, datestringPanjang, "%02u/%02u/%04u %02u:%02u:%02u",
      dt.Day(), dt.Month(), dt.Year(), dt.Hour(), dt.Minute(), dt.Second());
  }
}

#else
#error "Need to install Rtc_by_Makuna library"
#endif

#endif // USE_DS3231

/**************************** LCD1602 ******************************/
// Tampilan LCD I2C: 2 baris, 16 kols 
// Diadaptasi dari https://github.com/arduino-libraries/LiquidCrystal

#define LCD1602 0x27 // LCD dua baris dengan 16 karakter per baris
#if USE_LCD1602

// commands
#define LCD_CLEARDISPLAY 0x01
#define LCD_RETURNHOME 0x02
#define LCD_ENTRYMODESET 0x04
#define LCD_DISPLAYCONTROL 0x08
#define LCD_CURSORSHIFT 0x10
#define LCD_FUNCTIONSET 0x20
#define LCD_SETCGRAMADDR 0x40
#define LCD_SETDDRAMADDR 0x80

// tanda untuk mode entri tampilan
#define LCD_ENTRYRIGHT 0x00
#define LCD_ENTRYLEFT 0x02
#define LCD_ENTRYSHIFTINCREMENT 0x01
#define LCD_ENTRYSHIFTDECREMENT 0x00

// tanda untuk ditampilkan pada/off kontrol
#define LCD_DISPLAYON 0x04
#define LCD_DISPLAYOFF 0x00
#define LCD_CURSORON 0x02
#define LCD_CURSOROFF 0x00
#define LCD_BLINKON 0x01
#define LCD_BLINKOFF 0x00

// tanda untuk pergeseran tampilan/kursor
#define LCD_DISPLAYMOVE 0x08
#define LCD_CURSORMOVE 0x00
#define LCD_MOVERIGHT 0x04
#define LCD_MOVELEFT 0x00

// tanda untuk fungsi ditata
#define LCD_8BITMODE 0x10
#define LCD_4BITMODE 0x00
#define LCD_2LINE 0x08
#define LCD_1LINE 0x00
#define LCD_5x10DOTS 0x04
#define LCD_5x8DOTS 0x00

// flags untuk kontrol lampu latar
#define LCD_BACKLIGHT 0x08
#define LCD_NOBACKLIGHT 0x00

#define En 0b00000100  // Bit pengaktifan
#define Rw 0b00000010  // Bit baca dan tulis
#define Rs 0b00000001  // Bit pemilihan register

#define NUM_ROWS 2
#define NUM_COLS 16

static bool LCD1602ok = false;
static uint8_t displaycontrol;
static uint8_t displaymode;
static uint8_t backlightval;

static void lcdWrite(uint8_t data) {
  if (LCD1602ok) {
    I2CDATA[0] = data | backlightval;
    sendI2Cdata(LCD1602, 0, 1); 
  }
}

static void writeNibble(uint8_t value) {
	lcdWrite(value);
	lcdWrite(value | En);	  // En tinggi
	delayMicroseconds(1);		// pulse
	lcdWrite(value & ~En);	// En rendah
	delayMicroseconds(50);	// Perintah memerlukan waktu lebih dari 37 µs
}

static void lcdSend(uint8_t value, uint8_t mode = 0) {
  // tulis perintah (mode = 0) atau data, sebagai nilai dua 4 bit
  if (LCD1602ok) {
    writeNibble((value & 0xf0) | mode);
    writeNibble(((value << 4 ) & 0xf0) | mode); 
  }
}

void lcdBacklight(bool aktifCahaya) {
  // Matikan lampu latarnya/matikan
  backlightval = (aktifCahaya) ? LCD_BACKLIGHT : LCD_NOBACKLIGHT;
  lcdWrite(backlightval);
}

void lcdClear() {
  // tampilkan jelas, atur posisi kursor ke nol
  lcdSend(LCD_CLEARDISPLAY);
  delayMicroseconds(2000);  
}

void lcdHome() {
  // Kembalikan posisi kursor ke nol
  lcdSend(LCD_RETURNHOME);  
  delayMicroseconds(2000); 
}

void lcdDisplay(bool aturDisplay) {
  // Aktifkan tampilan pada / mati (bukan lampu latar)
  if (aturDisplay) displaycontrol |= LCD_DISPLAYON;
  else displaycontrol &= ~LCD_DISPLAYON;
  lcdSend(LCD_DISPLAYCONTROL | displaycontrol);
}

static bool setupLCD1602() {  
  if (!LCD1602ok) {
    if (statusDataPerangkatKeras[LCD1602]) {
      LCD1602ok = true;
      delay(50); 
      lcdBacklight(false);
      delay(1000);
  
      // hanya dapat menggunakan mode 4 bit dengan PCF8574 sebagai pin tidak cukup untuk HD44780 8 bit.
      // gunakan urutan ajaib untuk mengaturnya
      writeNibble(0x03 << 4);
      delayMicroseconds(4500); // tunggu min 4.1m
      writeNibble(0x03 << 4);
      delayMicroseconds(4500); // tunggu min 4.1m
      writeNibble(0x03 << 4);
      delayMicroseconds(150);
      writeNibble(0x02 << 4);
    
       // Atur format tampilan awal
      lcdSend(LCD_FUNCTIONSET | LCD_4BITMODE | LCD_2LINE | LCD_5x8DOTS);  
      
      // tampilkan tampilan dan isi yang jelas
      displaycontrol = LCD_DISPLAYON | LCD_CURSOROFF | LCD_BLINKOFF; 
      lcdDisplay(true);
      lcdClear();
      
      // Atur mode entri dan tempatkan kursor di kiri atas
      displaymode = LCD_ENTRYLEFT | LCD_ENTRYSHIFTDECREMENT;
      lcdSend(LCD_ENTRYMODESET | displaymode); 
      lcdHome();
      lcdBacklight(true); 
    } else LCD1602ok = false;
    if (!LCD1602ok) LOG_WRN("LCD1602 display not available");
  }
  return LCD1602ok;
}

void lcdPrint(const char* str) {
  // tulis string ke lcd
  int len = strlen(str);
  for (int i=0; i<len; i++) lcdSend((uint8_t)str[i], Rs);
}

void lcdSetCursorPos(uint8_t barisData, uint8_t col) {
  // Atur baris dan kolom kursor
	int barisData_Offsets[] = {0x00, 0x40, 0x14, 0x54}; 
  if (barisData >= NUM_ROWS) barisData = NUM_ROWS - 1;
  if (col >= NUM_COLS) col = NUM_COLS - 1;
	lcdSend(LCD_SETDDRAMADDR | (col + barisData_Offsets[barisData]));
}

void lcdLineCursor(bool tampilkanBaris) {
  // Aktifkan kursor garis bawah pada / mati
  if (tampilkanBaris) displaycontrol |= LCD_CURSORON;
  else displaycontrol &= ~LCD_CURSORON;
	lcdSend(LCD_DISPLAYCONTROL | displaycontrol);
}

void lcdBlinkCursor(bool tampilkanBlink) {
  // Aktifkan kursor berkedip pada / mati
  if (tampilkanBlink) displaycontrol |= LCD_BLINKON;
  else displaycontrol &= ~LCD_BLINKON;
	lcdSend(LCD_DISPLAYCONTROL | displaycontrol);
}

void lcdScrollText(bool scrollKiri) {
  // geser posisi kiri atau kanan tampilan kini (tidak ada pembungkus)
  uint8_t gerakDirektori = (scrollKiri) ? LCD_MOVELEFT : LCD_MOVERIGHT;
  lcdSend(LCD_CURSORSHIFT | LCD_DISPLAYMOVE | gerakDirektori);
}

void lcdTextDirection(bool scrollKiri) {
  // tulis teks kedepan atau kebelakang dari kursor 
  if (scrollKiri) displaymode &= ~LCD_ENTRYLEFT;
  else displaymode |= LCD_ENTRYLEFT;
	lcdSend(LCD_ENTRYMODESET | displaymode);
}

void lcdAutoScroll(bool otomatisScroll) {
  // Ketika setiap karakter masuk pada kursor, geser teks sebelumnya ke kiri
	if (otomatisScroll) displaymode |= LCD_ENTRYSHIFTINCREMENT; 
  else displaymode &= ~LCD_ENTRYSHIFTINCREMENT; 
	lcdSend(LCD_ENTRYMODESET | displaymode);
}

void lcdLoadCustom(uint8_t charLoc, uint8_t charmap[]) {
  // Muat karakter gubahan
  // Buat karakter melalui https://maxpromer.github.io/LCD-Character-Creator/
  // array dari 8 baris dari 5 bit, di mana bit mewakili piksel pada / mati
  // eg definisikan karakter ubahan & load (degrees celsius simbol)
  // uint8_t celsius[] = {B01000, B10100, B01011, B00100, B00100, B00100, B00011, B00000};
  // enum customChar {CELSIUS, CC1, CC2, CC3, CC4, CC5, CC6, CC7};
  // lcdLoadCustom(CELSIUS, celsius);
  // lcdWriteCustom(CELSIUS);
  if (charLoc > 7) LOG_WRN("custom char number %u out of range", charLoc);
  else {
  	charLoc &= 0x7; // Lokasi CGRAM untuk dimuat 0 - 7
  	lcdSend(LCD_SETCGRAMADDR | (charLoc << 3));
  	for (int i=0; i<8; i++)	lcdSend(charmap[i], Rs);
  }
}

void lcdWriteCustom(uint8_t charLoc) {
  // tulis salah satu dari 8 karakter kustom 
  if (charLoc > 7) LOG_WRN("custom char number %u out of range", charLoc);
  else lcdSend(charLoc, Rs);
}

#endif // USE_LCD1602


/************** Perangkat polls untuk data ***************/

bool akselerometerGunakan = false;
int akselerometerDerajat = 2;

static bool punyaPergerakan = false;

bool checkAccelMove() {
  return punyaPergerakan;
}

#if !INCLUDE_DRONE // Drone memiliki perulangan sendiri di camDrone.cpp
#ifdef IS_POLLABLE

static TaskHandle_t sensorJajakPegangan = NULL;
static int jajakJeda = 1; // jeda polling dalam detik

#if USE_MPU && defined(ISCAM)

static void getAccelMove() {
  // menentukan apakah pergerakan accelerometer yang cukup telah terjadi
  punyaPergerakan = false;
  static int posisiData[2][3];
  int gerakKini = 0;
  for (int i = 0; i < 3; i++) {
    posisiData[0][i] = (int)mpuData[i];
    gerakKini += abs(posisiData[0][i] - posisiData[1][i]);
    posisiData[1][i] = posisiData[0][i];
  }
  if (gerakKini > akselerometerDerajat) punyaPergerakan = true;
}

#endif // ISCAM

static void sensorPollTask(void* p) {
  uint32_t jedaSampel = 1000 * (jajakJeda < 1 ? 1 : jajakJeda);
  while (true) {
    uint32_t waktuMulai = millis();
#if USE_MPU
 #ifdef USE_MPU9250
    if (MPU9250ok) updateMPU9250data();
 #endif
    if (MPU6050ok) updateMPU6050data();
  #ifdef ISCAM
    if (akselerometerGunakan) getAccelMove();
  #endif
#endif
#if USE_BMx280
    if (BMx280ok) updateBMx280();
#endif
    // tunggu jeda koleksi berikutnya
    uint32_t berlaluWaktu = millis() - waktuMulai;
    if (berlaluWaktu < jedaSampel) vTaskDelay(pdMS_TO_TICKS(jedaSampel - berlaluWaktu));
  }
}

static void startPollTask() {
  // jajak pendapat sensor masukan untuk data
#if USE_TELEM
  jajakJeda = jedaSrt;
#endif
  if (sensorJajakPegangan == NULL) xTaskCreateWithCaps(sensorPollTask, "sensorPollTask", SENSOR_STACK_SIZE, NULL, SENSOR_PRI, &sensorJajakPegangan, STACK_MEM); 
}

#endif  // IS_POLLABLE

#endif // !INCLUDE_DRONE

/**************************** Setup ******************************/

bool checkI2Cdevice(const char* perangkatNama) {
  // get status perangkat saat ini
  if (!strcmp(perangkatNama, "SSD1306")) return statusDataPerangkatKeras[SSD1306_BIaddr] || statusDataPerangkatKeras[SSD1306_Extaddr] ? true : false;
  if (!strcmp(perangkatNama, "PCF8591")) return statusDataPerangkatKeras[PCF8591addr];
  if (!strcmp(perangkatNama, "BMx280")) return statusDataPerangkatKeras[BMx280_Def] || statusDataPerangkatKeras[BMx280_Alt] ? true : false;
  if (!strcmp(perangkatNama, "MPUxxxx")) return statusDataPerangkatKeras[MPUxxxx_HIGH] || statusDataPerangkatKeras[MPUxxxx_LOW]  ? true : false;
  if (!strcmp(perangkatNama, "DS3231")) return statusDataPerangkatKeras[DS3231_RTC];
  if (!strcmp(perangkatNama, "LCD1602")) return statusDataPerangkatKeras[LCD1602];
  if (!strcmp(perangkatNama, "VL53L1X")) return statusDataPerangkatKeras[TOF_ADDR];
  LOG_WRN("Device name %s not recognised", perangkatNama);
  return false;
}

static void prepI2Cdevices() {
  // setup perangkat I2C yang tersedia 
#if USE_SSD1306
  setupOled();
#endif
#if USE_BMx280
  setupBMx();
#endif
#if USE_VL53L1X
 #if USE_DRONE && !defined(AUXILIARY)
  setupTOF(1);
 #else
  setupTOF(0);
 #endif
#endif
#if USE_MPU
  setupMPU();
#endif
#if USE_DS3231
  setupRTC();
#endif
#if USE_LCD1602
  setupLCD1602();
#endif
#if !INCLUDE_DRONE && defined(IS_POLLABLE)
  startPollTask();
#endif
}

#endif // INCLUDE_I2C
