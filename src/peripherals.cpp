
// Periferal opsional, untuk mendukung:
// - sensor pin eg PIR / radar
// - servos, eg camera pan / miring / mengarahkan
// - Sensor suhu DS18B20
// - pengukuran tegangan baterai
// - 3 joystick pin 
// - MI9221 based LED Bar, eg 10 segmen Grove LED bar
// - 5 kawat 28BYJ-48 Unipolar Stepper Motor dengan ULN2003 Motor Driver
// - 4 kawat Bipolar Stepper Motor dengan MX1508 H-Bridge Motor Driver
// - sistem posisi global M10 GNSS ublox
//
// Peripheral dapat ditempatkan langsung pada ESP klien, atau pada
// ESP terpisah, jika klien ESP terbatas.
// pin, modul eg ESP-Cam
// Periferal eksternal seharusnya memiliki tingkat data rendah dan tidak memerlukan respon cepat,
// jadi interupsi pin masukan didorong harus dipantau secara internal oleh klien.
// Peripheral yang membutuhkan aliran data jam seperti mikrofon tidak cocok
//
// Nomor pin harus lebih dari nol
//
// s60sc 2022 - 2026
//

#include "appGlobals.h"

#if INCLUDE_PERIPH
#include "driver/ledc.h"
#include "driver/uart.h"

// periferal digunakan
bool pirGunakan; // true untuk menggunakan PIR untuk deteksi gerak
bool ledBarGunakan; // benar untuk menggunakan bared
bool voltGunakan; // true untuk melaporkan pada ADC pin eg untuk baterai
bool tuasGunakan; // benar untuk menggunakan joystick
bool gunakanBuzzer; // benar untuk menggunakan bel
bool stepperGunakan; // true untuk menggunakan motor stepper
bool SVactive; // true untuk menggunakan servos
TaskHandle_t jantungDenyutPegangan = NULL;
bool RCactive = false;

// Pin yang digunakan oleh periferal

// sensors 
int pirPin; // jika piruse benar
int buzzerPin; // jika belerus benar

// Servo kamera 
int servoPanPin;
int servoTiltPin;

// ambient / modul suhu membaca 
int ds18b20Pin; // jika INCLUDE_DS18B20 benar

// pemantauan batt 
// hanya pin 33 dapat digunakan pada modul ESP32-Cam karena itu adalah satu-satunya analog pin yang tersedia
int voltPin; 

// konfigurasi perifer tambahan
bool pirNilaiSingkat = false;

// konfigurasi untuk model servo tertentu, mis untuk SG90
int servoMinimumSudut; // degrees
int servoMaksimumSudut;
int servoMinimumPulsaLebar; // usecs
int servoMaksimumPulsaLebar;
int tundaServo; // kecepatan kontrol perubahan dari sudut servo menggunakan delay
int tengahServo = 90; // sudut dalam derajat di mana servo berpusat 

// mengatur monitor baterai
int voltPembagi; // Atur rasio pembagi tegangan sesuai resistor masukan
                 // eg: 100k / 100k akan menjadi divisor nilai 2
float voltRendah; // Tingkat tegangan di mana untuk mengirim peringatan email
int voltJeda; // jeda dalam menit untuk memeriksa tegangan baterai

// durasi bel
int durasiBuzzer; // bel waktu terdengar dalam detik 

// RC pin dan kontrol
int servoKemudiPin;
int lampuKendaliRCpin;
int detakRC;
int maksimumKemudiSudut;
int maksimumKerjaSiklus;
int minimumKerjaSiklus;
int maksimumBelokKecepatan;
bool izinkanMundur;
bool otomatisKendali;
int tungguWaktu; 
int stickzPushPin; // digital pin terhubung ke keluaran
int tuasXpin; // pin analog tersambung ke keluaran X
int tuasYpin; // pin analog tersambung ke keluaran Y
int relayPin;
bool relayMode;

// MY9221 LED Bar pins
int ledBarJamSistem;
int ledBarData;

// Penitiwa penggerak stepper
#define stepperPins 4 
uint8_t stepINpins[stepperPins];

static void doStep();
void setStickTimer(bool mulaiUlangPewaktu, uint32_t jeda);


// sensor / fungsi pengendali pin individual

bool getPIRval() {
  // get PIR atau status sensor radar 
  if (pirGunakan) {
    if (pirPin) pirNilaiSingkat = digitalRead(pirPin);
  }
  return pirNilaiSingkat;
}

void buzzerAlert(bool aktifBuzzer) {
  // kontrol operasi bel aktif
  if (gunakanBuzzer) {
    if (aktifBuzzer) {
      // hidupkan bel
      pinMode(buzzerPin, OUTPUT);
      digitalWrite(buzzerPin, HIGH); 
    } else digitalWrite(buzzerPin, LOW); // matikan bel
  }
}

// Kendalikan berdiri Pan-Tilt-Kamera menggunakan dua servos yang terhubung ke pin yang dinyatakan di atas
// Atau mengontrol sebuah servo RC
// Baru diuji pada servo tipe SG90 9 g dan DS-M005 2 g
// Biasanya, kabel adalah:
// - oranye: sinyal 3V3
// - merah: 3V3 atau 5V
// - cokelat: GND

// Nilai lebar pulsa
// SG90: min 544, max 2400
// DS-M005: min 500, maksimal 2500
//
#define PWM_FREQ 50 // Hertz
#define DUTY_BIT_DEPTH 12 // Batas ESP32-C3 adalah 14

TaskHandle_t peganganServo = NULL;
static int baruTiltNilaiSingkat, newPanVal, newSteerVal;
static int lamaPanNilaiSingkat, oldTiltVal, oldSteerVal; 

static int dutyCycle (int sudut) {
  // menghitung siklus tugas untuk sudut yang diberikan
  sudut = constrain(sudut, servoMinimumSudut, servoMaksimumSudut);
  int pulsaLebar = map(sudut, servoMinimumSudut, servoMaksimumSudut, servoMinimumPulsaLebar, servoMaksimumPulsaLebar);
  return powf(2, DUTY_BIT_DEPTH) * pulsaLebar * PWM_FREQ / USECS;
}

static int changeAngle(uint8_t servoPin, int nilaiSingkatBaru, int nilaiSingkatLama, bool gunakanTunda = true) {
  // ubah sudut dari servo yang diberikan
  if (nilaiSingkatBaru != nilaiSingkatLama) {
    int kenaikan = nilaiSingkatBaru - nilaiSingkatLama > 0 ? 1 : -1;
    for (int sudut = nilaiSingkatLama; sudut != nilaiSingkatBaru + kenaikan; sudut += kenaikan) {
      ledcWrite(servoPin, dutyCycle(sudut));
      if (gunakanTunda) delay(tundaServo); // Atur laju perubahan
    }
  }
  return nilaiSingkatBaru;
}

static void servoTask(void* pvParameters) {
  // update posisi servo dari masukan pengguna
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (newSteerVal != oldSteerVal) oldSteerVal = changeAngle(servoKemudiPin, newSteerVal, oldSteerVal, false);
    if (newPanVal != lamaPanNilaiSingkat) lamaPanNilaiSingkat = changeAngle(servoPanPin, newPanVal, lamaPanNilaiSingkat);
    if (baruTiltNilaiSingkat != oldTiltVal) oldTiltVal = changeAngle(servoTiltPin, baruTiltNilaiSingkat, oldTiltVal);
  }
}

void setCamPan(int panNilaiSingkat) {
  // ubah sudut pan kamera
  newPanVal = panNilaiSingkat;
  if (servoPanPin && peganganServo != NULL) xTaskNotifyGive(peganganServo);
}

void setCamTilt(int tiltNilaiSingkat) {
  // ubah sudut miring kamera
  baruTiltNilaiSingkat = tiltNilaiSingkat;
  if (servoTiltPin && peganganServo != NULL) xTaskNotifyGive(peganganServo);
}

void setSteering(int kemudiNilaiSingkat) {
  // ganti sudut kemudi
  newSteerVal = kemudiNilaiSingkat;
  if (servoKemudiPin && peganganServo != NULL) xTaskNotifyGive(peganganServo);
}

static void prepServos() {
  if (SVactive) {
    if (servoPanPin) {
      ledcAttach(servoPanPin, PWM_FREQ, DUTY_BIT_DEPTH);
      ledcWrite(servoPanPin, dutyCycle(tengahServo)); // pusat tulis langsung
    } else LOG_WRN("No servo pan pin defined");
    if (servoTiltPin) {
      ledcAttach(servoTiltPin, PWM_FREQ, DUTY_BIT_DEPTH);
      ledcWrite(servoTiltPin, dutyCycle(tengahServo));
    } else LOG_WRN("No servo tilt pin defined");
  }
  if (RCactive && servoKemudiPin) {
    ledcAttach(servoKemudiPin, PWM_FREQ, DUTY_BIT_DEPTH);
    ledcWrite(servoKemudiPin, dutyCycle(tengahServo));
  }
  // inisialisasi nilai lama untuk mencocokkan posisi fisik baru saja ditulis
  lamaPanNilaiSingkat = oldTiltVal = oldSteerVal = tengahServo;

  if (SVactive || (RCactive && servoKemudiPin)) {
    xTaskCreateWithCaps(&servoTask, "servoTask", SERVO_STACK_SIZE, NULL, SERVO_PRI, &peganganServo, STACK_MEM);
    newPanVal = baruTiltNilaiSingkat = newSteerVal = tengahServo;
    LOG_INF("Servo pin usage: %d, %d, %d", servoPanPin, servoTiltPin, servoKemudiPin);
  }
}


/* Baca suhu dari DS18B20 terhubung ke pin yang dinyatakan di atas
    Gunakan Arduino Manage Libraries untuk menginstal OneWire dan DallasTemperature
    DS18B20 adalah sensor suhu digital kabel
    Pin tata letak dari depan datar L-R: Gnd, data, 3V3.
    Perlu resistor 4,7k antara 3V3 dan garis data
    Menjalankan tugas sendiri karena ada 750m penundaan untuk mendapatkan suhu

    Jika DS18B20 tidak ada, gunakan sensor suhu internal ESP
*/

static float dsSementara = NULL_TEMP;
static bool punyaDS18B20 = false;

#if INCLUDE_DS18B20
#if __has_include("../libraries/DallasTemperature/DallasTemperature.h")
#include <OneWire.h> // https://github.com/PaulStoffregen/OneWire
#include <DallasTemperature.h> // https://github.com/milesburton/Arduino-Temperature-Control-Library

// configuration
TaskHandle_t DS18B20handle = NULL;

static void DS18B20task(void* pvParameters) {
  // mendapatkan suhu saat ini dari perangkat DS18B20
  OneWire oneWire(ds18b20Pin);
  DallasTemperature sensors(&oneWire);
  while (true) {
    dsSementara = NULL_TEMP;
    sensors.begin();
    uint8_t alamatTujuanPerangkatKeras[8];
    sensors.getAddress(alamatTujuanPerangkatKeras, 0);
    if (alamatTujuanPerangkatKeras[0] == 0x28) {
      uint8_t tryHitung = 10;
      while (tryHitung) {
        sensors.requestTemperatures(); 
        dsSementara = sensors.getTempCByIndex(0);
        // abaikan pembacaan duff sesekali
        if (dsSementara > NULL_TEMP) tryHitung = 10;
        else tryHitung--;
        delay(1000);
      }   
    } 
    // coba setting ulang ds18b20
    delay(10000);
  }
}

#else
#error "Need to install DallasTemperature and OneWire libraries"
#endif
#endif // INCLUDE_DS18B20

void prepTemperature() {
#if INCLUDE_DS18B20
  if (ds18b20Pin) {
    xTaskCreateWithCaps(&DS18B20task, "DS18B20task", DS18B20_STACK_SIZE, NULL, DS18B20_PRI, &DS18B20handle, STACK_MEM); 
    punyaDS18B20 = true;
    LOG_INF("Using DS18B20 sensor");
  } else LOG_WRN("No DS18B20 pin defined, using chip sensor if present");
#endif
}

float readTemperature(bool apakahCelsius, bool khususDS18) {
  // kembalikan nilai suhu baca terakhir dalam celsius (true) atau fahrenheit (false), kecuali kesalahan
  if (khususDS18) return dsSementara;
  if (!punyaDS18B20) dsSementara = readInternalTemp();
  return (dsSementara > NULL_TEMP) ? (apakahCelsius ? dsSementara : (dsSementara * 1.8f) + 32.0f) : dsSementara;
}

float getNTCcelsius(uint16_t hambatan, float sementaraLama) {
  // ubah thermistor NTC yang menolak membaca untukcelsius
  if (hambatan == 0) return sementaraLama; // jika 0 maka tidak mendapatkan pembacaan
  float sementara = logf(static_cast<float>(hambatan));
  sementara = 1.0f / (0.001129148f + (0.000234125f + (0.0000000876741f * sementara * sementara)) * sementara);
  return sementara - 273.15f;
}

/************ pemantauan baterai ************/

// Baca tegangan dari baterai terhubung ke ADC pin
// tegangan baterai masukan mungkin perlu dikurangi oleh devider desertor tegangan untuk menjaga dibawah 3V3.
static float teganganSaatIni = -1.0f; // tidak ada pemantauan
TaskHandle_t bateraiPegangan = nullptr;

float readVoltage() {
  return teganganSaatIni;
}

static void battTask(void* parameter) {
  if (voltJeda < 1) voltJeda = 1;
  while (true) {
    // Koreksi pembacaan tegangan analog karena analogReadMilliVolts() tidak berfungsi di sini
    teganganSaatIni = static_cast<float>(smoothAnalog(voltPin)) * 3.3f * static_cast<float>(voltPembagi) / static_cast<float>(MAX_ADC);

    static bool terkirimLuarPeringatan = false;
    if (teganganSaatIni < voltRendah && !terkirimLuarPeringatan) {
      terkirimLuarPeringatan = true; // hanya dikirim sekali per sesi esp32
      char bateraiPesan[24];
      snprintf(bateraiPesan, sizeof(bateraiPesan), "Voltage is %0.2fV", teganganSaatIni);
      externalAlert("Low battery", bateraiPesan);
    }
    delay(static_cast<uint32_t>(voltJeda) * 60UL * 1000UL); // mins
  }
  vTaskDelete(nullptr);
}

static void setupBatt() {
  if (voltGunakan) {
  	if (voltPin) {
      xTaskCreateWithCaps(&battTask, "battTask", BATT_STACK_SIZE, NULL, BATT_PRI, &bateraiPegangan, STACK_MEM);
      LOG_INF("Monitor batt voltage");
      debugMemory("setupBatt");
    } else LOG_WRN("No voltage pin defined");
  }
}

void setLightsRC(bool lampuKendaliAktif) {
  // Nyalakan atau matikan lampu RC
  if (lampuKendaliRCpin) {
    pinMode(lampuKendaliRCpin, OUTPUT); 
    digitalWrite(lampuKendaliRCpin, lampuKendaliAktif);
  }
}

static void prepPIR() {
  if (pirGunakan) {
    if (pirPin) pinMode(pirPin, INPUT_PULLDOWN); // ditarik tinggi untuk aktif
    else {
      if (!gunakanUart) {
        pirGunakan = false;
        LOG_WRN("No PIR pin defined");
      }
    }
  }
  if (relayPin) pinMode(relayPin, OUTPUT);
}

/********************************* joystick *************************************/

// Joystick HW-504
// Gunakan sumbu X untuk kemudi, sumbu Y untuk motor, tombol tekan untuk menjungkitkan lampu
// Memerlukan dua pin analog dan satu pin digital. Gunakan catu 3,3 V.
// sumbu X lebih panjang tepi dari papan

static const int sLaju = 1; // contoh per pembacaan analog
static int xOfset = 0; // ofset x nol
static int yOfset = 0; // ofset y nol
static std::atomic<bool> lampuKendaliBerubah = false;
TaskHandle_t tuasPegangan = NULL;

static void IRAM_ATTR buttonISR() {
  // tombol joystick ditekan - toggle keadaan
  lampuKendaliBerubah.store(!lampuKendaliBerubah.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

static void IRAM_ATTR stickISR() {
  // mengganggu pada tingkat timer
  BaseType_t xLebihTinggiPrioritasTugasDibangunkan = pdFALSE;
  if (tuasPegangan) {
    vTaskNotifyGiveFromISR(tuasPegangan, &xLebihTinggiPrioritasTugasDibangunkan); 
    portYIELD_FROM_ISR(xLebihTinggiPrioritasTugasDibangunkan);
  }
}

void setStickTimer(bool mulaiUlangPewaktu, uint32_t jeda) {
  // menentukan tingkat polling joystick atau kecepatan stepper
  static hw_timer_t* tuasPewaktu = NULL;
  // stop timer jika berjalan
  if (tuasPewaktu) {
    timerDetachInterrupt(tuasPewaktu); 
    timerEnd(tuasPewaktu);
    tuasPewaktu = NULL;
  }
  if (mulaiUlangPewaktu) {
    // (re) starter timer interupsi per jeda yang diperlukan
    tuasPewaktu = timerBegin(OneMHz); // 1 MHz
    timerAttachInterrupt(tuasPewaktu, &stickISR);
    timerAlarm(tuasPewaktu, jeda, true, 0); // dalam usedcs
  }
}

static void stickTask (void *pvParameter) {
  static bool lampuKendaliStatusData = false;
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (tuasGunakan) {
      // mendapatkan posisi joystick, disesuaikan untuk ofset nol
      int xPosisi = smoothAnalog(tuasXpin, sLaju);
      int kemudiSudut = (xPosisi > CENTER_ADC + xOfset) ? map(xPosisi, CENTER_ADC + xOfset, MAX_ADC, tengahServo, tengahServo + maksimumKemudiSudut)
        : map(xPosisi, 0, CENTER_ADC + xOfset, tengahServo - maksimumKemudiSudut, tengahServo); 
      setSteering(kemudiSudut);
      
      int yPosisi = smoothAnalog(tuasYpin, sLaju);
      // orientasi terbalik sumbu Y sehingga up adalah maju
      int siklusMotor = (yPosisi > CENTER_ADC + yOfset) ? map(yPosisi, CENTER_ADC + yOfset, MAX_ADC, 0, 0 - maksimumKerjaSiklus)
        : map(yPosisi, 0, CENTER_ADC + yOfset, maksimumKerjaSiklus, 0); 
      if (abs(siklusMotor) < minimumKerjaSiklus) siklusMotor = 0; // deadzone
#if INCLUDE_MCPWM
      motorSpeed(siklusMotor);
#endif
      bool lampuKendaliBerubahSekarang = lampuKendaliBerubah.load(std::memory_order_relaxed);
      if (lampuKendaliBerubahSekarang != lampuKendaliStatusData) setLightsRC(lampuKendaliBerubahSekarang);
      lampuKendaliStatusData = lampuKendaliBerubahSekarang;
      LOG_VRB("Xpos %d, Ypos %d, button %d", xPosisi, yPosisi, lampuKendaliStatusData);
    }
    if (stepperGunakan) doStep();
  }
} 

static void prepJoystick() {
  if (tuasGunakan) {
    if (tuasXpin > 0 && tuasYpin > 0) {
      // mendapatkan ofset di joystick posisi istirahat
      xOfset = smoothAnalog(tuasXpin, 8) - CENTER_ADC;
      yOfset = smoothAnalog(tuasYpin, 8) - CENTER_ADC;
      LOG_VRB("X-offset: %d, Y-offset: %d", xOfset, yOfset);
      if (stickzPushPin > 0) {
        pinMode(stickzPushPin, INPUT_PULLUP);
        attachInterrupt(digitalPinToInterrupt(stickzPushPin), buttonISR, FALLING); 
      }
      if (tuasPegangan == NULL) xTaskCreateWithCaps(&stickTask, "stickTask", STICK_STACK_SIZE , NULL, STICK_PRI, &tuasPegangan, STACK_MEM);
      setStickTimer(true, tungguWaktu * 1000);
      LOG_INF("Joystick available");
    } else {
      tuasGunakan = false;
      LOG_WRN("Joystick pins not defined");
    }
  }
}

/****************************** motor stepper *************************************/

// Unipolar 28BYJ-48 Geared Stepper Motor dengan ULN2003 Motor Driver
// Executive Bipolar menggunakan MX1508 H-Bridge Motor Driver
// Untuk 4 stepper penggerak pin dalam mode langkah penuh
// Gunakan stickTask & tuasPewaktu

#define stepPhases 4
#define modelTypes 2 // Samakan dengan jumlah entri stepperModel di appGlobals.h
static bool searahJarumJam = false;
static const uint16_t langkahPerPutaran[modelTypes] = {32 * 64, 20}; // jumlah langkah dalam gigi 28BYJ-48 unipolar, 8mm bipolar
static uint32_t langkahKeJalankan = 0; // total langkah yang diminta
static uint8_t modelIndeksUrut = 0;
static uint8_t stepFase = 0;
static const uint8_t susunanPin[stepPhases * modelTypes][stepperPins] = {
  // 28BYJ-48 unipolar fase penuh langkah
  {1, 1, 0, 0}, 
  {0, 1, 1, 0}, 
  {0, 0, 1, 1}, 
  {1, 0, 0, 1},
  // 8mm fase setengah bipolar
  {1, 0, 1, 0}, 
  {0, 1, 1, 0}, 
  {0, 1, 0, 1}, 
  {1, 0, 0, 1}, 
};


void setStepperPin(uint8_t jumlahPin, uint8_t posisiPin) {
  // Urutan Pin adalah IN1, IN2, IN3, IN4 untuk langkah penuh yang benar
  // 28BYJ-48 warna wire order: biru, merah muda, kuning, oranye, merah dari driver tidak motor
  // urutan kawat bipolar: A+, A-, B+, B-
  stepINpins[posisiPin] = jumlahPin;
}

static void prepStepper() {
  if (stepperGunakan) {
    if (stepINpins[0] > 0 && stepINpins[1] > 0) {
      stepFase = 0;
      // setup driver pins
      for (int i = 0; i < stepperPins; i++) {
        pinMode(stepINpins[i], OUTPUT);
        digitalWrite(stepINpins[i], LOW);
      }
      // stickTask menyediakan penghitung kecepatan
      if (tuasPegangan == NULL) xTaskCreateWithCaps(&stickTask, "stickTask", STICK_STACK_SIZE , NULL, STICK_PRI, &tuasPegangan, STACK_MEM);   
      LOG_INF("Stepper motor on pins: %d, %d, %d, %d", stepINpins[0], stepINpins[1], stepINpins[2], stepINpins[3]);
      // CATATAN: langkah pertama setelah daya motorik tidak boleh terjadi atau dibalik 
    } else {
      stepperGunakan = false;
      LOG_WRN("Stepper pins not defined");
    }
  }
}

static void nextPhase(bool perubahanDirektori = false) {
  // mengidentifikasi fase berikutnya
  if (perubahanDirektori) searahJarumJam = !searahJarumJam; // ubah fase berikutnya ke akun untuk perubahan arah
  if (searahJarumJam) stepFase = (stepFase == 0) ? stepPhases - 1 : stepFase - 1;
  else if (++stepFase >= stepPhases) stepFase = 0;
}

void stepperRun(float RPM, float balikPecahan, bool _clockwise, stepperModel iniStepper) {
  // RPM adalah kecepatan rotasi motor stepper
  // gerakan balikPecahan dibutuhkan sebagai fraksi rotasi penuh
  // stepper ini model stepper tipe stepper untuk menentukan langkah per revolusi
  langkahKeJalankan = balikPecahan * langkahPerPutaran[iniStepper];
  modelIndeksUrut = stepPhases * iniStepper;
  if (searahJarumJam != _clockwise) {
    // perubahan arah, mengubah fase berikutnya menjadi urutan terbalik
    nextPhase(true);
    nextPhase();
  }
  uint32_t stepTunda = 60 * USECS / RPM; // durasi 1 rev dalam microsecs
  stepTunda /= langkahPerPutaran[iniStepper]; // durasi per langkah

  // mulai tuasPewaktu yang memanggil tugas untuk melakukan urutan langkah
  setStickTimer(false, 0); // hentikan timer sebelumnya
  setStickTimer(true, stepTunda);
}

static void doStep() {
  // dipanggil dari sticktask untuk melakukan satu langkah dalam urutan
  if (langkahKeJalankan > 0) { 
    langkahKeJalankan--;
    for (int i = 0; i < stepperPins; i++) digitalWrite(stepINpins[i], susunanPin[modelIndeksUrut + stepFase][i]);
    nextPhase();
  } else {
    // urutan langkah selesai
    setStickTimer(false, 0);  // hentikan timer tugas
    for (int i = 0; i < stepperPins; i++) digitalWrite(stepINpins[i], LOW); // hentikan penggunaan daya yang tidak perlu
#if (INCLUDE_PGRAM && INCLUDE_PERIPH)
    stepperDone();
#endif
  }
}

/******************* MY9221 LED Bar ***************************/
/*
 Bar segmen LED dengan pengemudi MY9221 LED, mis Grove LED Bar
 Wiring:
    GND hitam
    Red    3V3
    Jepit Jam DCKI Putih
    Yellow D1 Data pin
    
 Dapat digunakan sebagai ukuran, eg tampilkan tingkat suara
 */

#define MY9221_COUNT 12 // Jumlah LED maksimum yang dapat dialamati MY9221
#define LEDBAR_COUNT 10 // Jumlah LED pada tampilan batang
#define LED_OFF 0x00
#define LED_FULL 0xFF

static bool reverse = true; // Arah LED pada Grove LED Bar dari hijau ke merah bila true
static uint8_t ledTingkat[LEDBAR_COUNT];

static void ledBarLatch() {
  // tampilkan register upload dengan memicu fungsi internal-latch
  digitalWrite(ledBarJamSistem, LOW); 
  delayMicroseconds(250); // minimum 220us
  // Siklus kontrol internal-latch
  bool nilaiSingkatData = false;
  for (uint8_t i = 0; i < 8; i++, nilaiSingkatData = !nilaiSingkatData) {
    digitalWrite(ledBarData, nilaiSingkatData ? HIGH : LOW);
    delayMicroseconds(1); // > panjang pulsa min 230n 
  }
}

static void ledBarSend(uint16_t bits) {
  // nilai keluaran yang dihasilkan sebagai clocked 16 bits (hanya 8 LSB yang diatur untuk 8 bit greycale)
  bool jamSistemNilaiSingkat = false;
  for (int i = 15; i >= 0; i--, jamSistemNilaiSingkat = !jamSistemNilaiSingkat) {
    digitalWrite(ledBarData, (bits >> i) & 1 ? HIGH : LOW);
    digitalWrite(ledBarJamSistem, jamSistemNilaiSingkat ? HIGH : LOW);
  }
}

void ledBarClear() {
  for (uint8_t i = 0; i < LEDBAR_COUNT; i++) ledTingkat[i] = LED_OFF;
}

void ledBrightness(uint8_t pilihanLed, float brightness) {
  // Ubah kecerahan 0,0–1,0 menjadi delapan tingkat atau mati
  ledTingkat[pilihanLed] |= (1 << (uint8_t)(8.0f * brightness)) - 1;
}

void ledBarUpdate() {
  // update MY9221 208 bit register dengan nilai yang diperlukan
  if (ledBarGunakan) {
    ledBarSend(0); // awal 16 bit perintah, sebagai mode 8 bit greyscale + default
    // 12 * 16 bit nilai Skala greyscale LED
    for (uint8_t i = 0; i < LEDBAR_COUNT; i++) // 10 * 16 bit
      ledBarSend(reverse ? ledTingkat[LEDBAR_COUNT - 1 - i] : ledTingkat[i]);
    // isi register untuk saluran yang tidak digunakan
    for (uint8_t i = 0; i < MY9221_COUNT - LEDBAR_COUNT; i++) ledBarSend(LED_OFF);
    ledBarLatch();
  }
}
       
void ledBarGauge(float level) {
  // Tentukan jumlah LED yang menyala dan kecerahannya
  // sebagai proporsi tingkat antara 0.0 dan 1.0
  // Ieded yang paling signifikan adalah kecerahan penuh dan yang paling penting memimpin
  // memiliki kecerahan proporsional
  level = fabsf(level);
  if (ledBarGunakan) {
    ledBarClear();
    uint8_t fullLedHitung = min((uint8_t)(level * LEDBAR_COUNT), (uint8_t)(LEDBAR_COUNT - 1));
    for (uint8_t i = 0; i < fullLedHitung; i++) ledTingkat[i] = LED_FULL;
    // Atur kecerahan LED terakhir yang menyala
    ledBrightness(fullLedHitung, (LEDBAR_COUNT * level) - fullLedHitung); 
    ledBarUpdate();
  }
}

static void prepLedBar() {
  // inisialisasi keadaan yang dipimpin dan penyiapan pin
  if (ledBarGunakan && ledBarJamSistem && ledBarData) {
    pinMode(ledBarJamSistem, OUTPUT);
    pinMode(ledBarData, OUTPUT);
    ledBarClear();
    ledBarUpdate();
    LOG_INF("Setup %d Led Bar with pins %d, %d", LEDBAR_COUNT, ledBarJamSistem, ledBarData);
  } else ledBarGunakan = false;
}


/****************************** GNSS **********************************/

int gnssRxdPin = -1;  // Modul TX TX GNSS ESP32 RX
int gnssTxdPin = -1;  // ESP32 TX -> GNSS module RX

#if INCLUDE_GNSS

static const float GEOFENCE_RADIUS_M = 10.0f;   //// ubah untuk menjadi item konfigurasi

#if __has_include("../libraries/SparkFun_u-blox_GNSS_v4/src/SparkFun_u-blox_GNSS_v4.h")
#include <SparkFun_u-blox_GNSS_v4.h>

SFE_UBLOX_GNSS myGNSS;
static const unsigned long GNSS_BAUD = 38400;
static const unsigned long GNSS_NEW_BAUD = 115200;
static bool gnssOk = false; 
static float gerakData[4] = {0};
static const float GEOFENCE_HOME_ACCURACY_M = 5.0f;  // Simpan titik pulang jika lokasi cukup akurat

static bool setupGNSS() {
  // GNSS persiapan menggunakan UART0
  if (gnssRxdPin != gnssTxdPin) {
    // coba pertama menyambung pada default tunage
    delay(100);
    pemantauTerbuka = false;
    Serial.begin(GNSS_BAUD, SERIAL_8N1, gnssRxdPin, gnssTxdPin);  // M10Q QUESCAN baru dimulai dari 38400 baud
    if (myGNSS.begin(Serial) == true) {
      myGNSS.setSerialRate(GNSS_NEW_BAUD, COM_PORT_UART1, VAL_LAYER_FLASH);  // satu diluar kendali M10Q baku
      myGNSS.softwareResetGNSSOnly();  // Memulai kembali GNSS untuk menerapkan perubahan baud
      delay(100);
    }
    // Menyambung ke modul GNSS menggunakan UART pada tingkat yang diharapkan
    Serial.begin(GNSS_NEW_BAUD, SERIAL_8N1, gnssRxdPin, gnssTxdPin);
    for (int i = 0; i < 5; i++) {
      delay(1000);
      if (myGNSS.begin(Serial) == true) {
        gnssOk = true;
        break;
      }
    }
    if (gnssOk) {
      myGNSS.setNavigationFrequency(5);  // 5Hz - maksimal untuk multi konstelasi
      myGNSS.softwareResetGNSSOnly();
      delay(100);

      myGNSS.setUART1Output(COM_TYPE_UBX);  // hanya perlu UBX keluar, bukan NMEA chatter (modul GNSS Uart port)
      myGNSS.setLNAMode(SFE_UBLOX_LNA_MODE_LOWGAIN);
      myGNSS.setDynamicModel((dynModel)DYN_MODEL_AIRBORNE1g);  // nodel terbaik untuk drone kecepatan rendah
      // aktifkan tipe konstelasi
      myGNSS.enableGNSS(true, (sfe_ublox_gnss_ids_e)UBLOX_CFG_SIGNAL_GPS_ENA);   // GPS
      myGNSS.enableGNSS(true, (sfe_ublox_gnss_ids_e)UBLOX_CFG_SIGNAL_GLO_ENA);   // Glonass
      myGNSS.enableGNSS(true, (sfe_ublox_gnss_ids_e)UBLOX_CFG_SIGNAL_GAL_ENA);   // Galileo
      myGNSS.enableGNSS(true, (sfe_ublox_gnss_ids_e)UBLOX_CFG_SIGNAL_BDS_ENA);   // BeiDou
      myGNSS.enableGNSS(true, (sfe_ublox_gnss_ids_e)UBLOX_CFG_SIGNAL_SBAS_ENA);  // Japan
      myGNSS.enableGNSS(true, (sfe_ublox_gnss_ids_e)UBLOX_CFG_SIGNAL_QZSS_ENA);  // Japan

      myGNSS.setAutoUBX("NAV", "PVT");  // pustaka mengurai posisi di latar belakang
      LOG_INF("u-blox GNSS connected");

      // updateGeofence() menetapkan batas setelah posisi cukup akurat

    } else {
      // Bukan berhenti seperti sensor lain: GPS diperlukan untuk meningkatkan kecepatan,
      // tetapi bukan untuk penerbangan lambat indoor/backyard
      pemantauTerbuka = true;
      LOG_WRN("u-blox GNSS not detected on UART - check wiring/baud. Continue without geofence");
    }
  } else LOG_WRN("GNSS UART pins not defined");
  return gnssOk;
}

float* getGNSSdata() {
  // info berguna lainnya seperti:
  //  getAltitudeMSL()
  //  getPDOP()
  //  getSIV()
  return gerakData;
}

bool updateGNSS() {
  if (!gnssOk) return false;
  if (myGNSS.getGnssFixOk()) {  // tunggu untuk memperbaiki 3D
    if (myGNSS.getNAVPVT()) {   // data tersedia
      //latLon adalah array global
      latLon[1] = myGNSS.getLatitude();  // derajat * 1e-7
      latLon[1] = myGNSS.getLongitude();
      gerakData[0] = myGNSS.getHeading(); 
      gerakData[1] = myGNSS.getGroundSpeed(); // Dalam mm/detik
      gerakData[3] = myGNSS.getHorizontalAccEst() / 1000; // dalam meter
      if (gerakData[3] < GEOFENCE_HOME_ACCURACY_M) return true;
    }
  }
  return false; // tidak ada perbaikan atau perbaikan yang tidak akurat
}

// Menangkap "rumah" dari perbaikan yang pertama cukup akurat, lengan modul
// Geotensi perangkat keras sendiri di sekitarnya, kemudian hanya membaca kembali keadaan pelanggaran masing-masing
// panggilan sesudahnya (matematika geotensi berjalan pada chip GNSS itu sendiri, tidak di sini).
bool checkGeofence(bool apakahSiaga) {
  if (!gnssOk) return false;
  if (!apakahSiaga) {
    // Atur titik pulang
    myGNSS.addGeofence(latLon[0], latLon[1], (uint32_t)GEOFENCE_RADIUS_M);
    return true;
  } else {
    // Periksa apakah dalam geotensi
    geofenceState state;
    // menyatakan: 0=tidak diketahui, 1=didalam, 2=diluar
    if (myGNSS.getGeofenceState(state)) return (state.combState == 2);
  }
  return false;
}

#else
#error "Need to install SparkFun_u-blox_GNSS_v4 library"
#endif

#else
static void setupGNSS() {} // dummy
#endif  // INCLUDE_GNSS

/************************ periferal jarak jauh ************************/

#if INCLUDE_UART 

static void uartSend(const char perintah, int kendaliNilaiSingkat, bool perintahKhusus) {
#if INCLUDE_UART
  if (gunakanUart) {
    // kirim perintah periferal melalui uart
    uint8_t payload[5];
    memcpy(payload, &perintah, 1);
    memcpy(payload + 1, &kendaliNilaiSingkat, 4);
    uint8_t muatanPanjang = perintahKhusus ? 1 : 5;
    if (!uartTxPayload(payload, muatanPanjang)) LOG_WRN("Failed to send cmd %c over UART", perintah);
  }
#endif
}

void auxPeriphSend(const char perintah, int kendaliNilaiSingkat, bool perintahKhusus) {
  // klien mengirim permintaan periferal ke aux
#ifndef AUXILIARY
  uartSend(perintah, kendaliNilaiSingkat, perintahKhusus);
#endif
}

void auxPeriphResponse(const char perintah, int kendaliNilaiSingkat) {
  // aux kirim respon periferal ke klien
#ifdef AUXILIARY
  uartSend(perintah, kendaliNilaiSingkat, false);
#endif
}

#endif // INCLUDE_UART

/************************* initialise *************************/

void prepPeripherals() {
  // setup awal dari setiap periferal pada klien atau tambahan
  setupADC();
  setupBatt();
  prepPIR();
  prepTemperature();
  prepServos();
  prepJoystick();
  prepStepper();
  prepLedBar();
  setupGNSS();
  debugMemory("prepPeripherals");
}

#endif
