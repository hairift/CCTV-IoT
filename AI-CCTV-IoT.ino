/*
 * Rekam bingkai JPEG dari ESP32-CAM sebagai berkas AVI di kartu SD.
 * Peramban dapat memutar rekaman tersebut melalui aliran MJPEG.
 * s60sc 2020–2026 · Modifikasi AI-CCTV-IoT oleh hairift
 */

#include "AI-CCTV-IoT.h"

void setup() {

  vTaskDelay(pdMS_TO_TICKS(1000)); // Beri jeda agar perangkat siap saat pertama dinyalakan.
  bool hasilOperasi = utilsStartup();
#ifndef AUXILIARY
  if (hasilOperasi) {
    vTaskDelay(pdMS_TO_TICKS(200)); // Tunggu kartu SD dan sistem siap.
    initCam();
    vTaskDelay(pdMS_TO_TICKS(200)); // Tunggu regulator dan pewaktu sensor stabil.
  }
#endif
  // Mulai jaringan Wi-Fi atau Ethernet, lalu jalankan server web.
  if (startNetwork()) {
    if (hasilOperasi) {
      // Jalankan layanan lain setelah perangkat siap.
      appSetup(); 
      checkMemory();
    }
  }
  checkAppReady();
}

void loop() {
  // Pastikan tahap inisialisasi tidak terhenti.
  LOG_INF("=============== Total tasks: %u ===============\n", uxTaskGetNumberOfTasks() - 1);
  vTaskDelay(pdMS_TO_TICKS(1000));
  vTaskDelete(NULL); // Lepaskan 8 KB RAM yang dipakai tugas ini.
}
