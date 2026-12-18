// streamServer menangani streaming, putar kembali, berkas unduhan
// setiap aktivitas berkelanjutan menggunakan tugas terpisah jika tersedia
// - streaming web, putar kembali, berkas mengunduh menggunakan tugas 0
// - streaming video menggunakan tugas 1
// - streaming audio menggunakan tugas 2
// - Sub judul streaming menggunakan tugas 3
//
// s60sc 2022 - 2025

#include "appGlobals.h"

#ifndef AUXILIARY

#include <lwip/sockets.h>
#include <errno.h>

// pemisah arus
#define STREAM_CONTENT_TYPE "multipart/x-mixed-replace;boundary=" BOUNDARY_VAL
#define JPEG_BOUNDARY "\r\n--" BOUNDARY_VAL "\r\n"
#define JPEG_TYPE "Content-Type: image/jpeg\r\nContent-Length: %10u\r\n\r\n"
// Naik ke 128 untuk dengan aman memegang batas gabungan dan header.
#define HDR_BUF_LEN 128
#define END_WAIT 100

static bool paksaPemutaran = false; // status putar kembali peramban
bool gambarSiaran = false;
bool suaraSiaran = false;
bool srtSiaran = false;
static bool apakahMenyiarkan[MAX_STREAMS] = {false};
uint16_t sustainId = 0;
uint8_t jumlahAliran = 1;
uint8_t gambarAliran = 1;
int jedaSrt = 1; // Interval subtitel dalam detik

TaskHandle_t sustainPegangan[MAX_STREAMS]; 
struct httpd_sustain_req_t {
  httpd_req_t* req = NULL;
  uint8_t taskNum; 
  char activity[16];
  bool inUse = false; 
};
httpd_sustain_req_t sustainReq[MAX_STREAMS];

// Tunggu peristiwa dengan semafor sebagai pengganti pemeriksaan berkala
SemaphoreHandle_t audioSiapSemafor = NULL;
static SemaphoreHandle_t siaranBerhentiSemafor[MAX_STREAMS] = {NULL};
static SemaphoreHandle_t tugasBebasSemafor[MAX_STREAMS] = {NULL};

static void showPlayback(httpd_req_t* req) {
  // berkas putar keluaran ke peramban
  esp_err_t hasilOperasi = ESP_OK; 
  stopPlaying("Already playing");
  paksaPemutaran = true;
  if (STORAGE.exists(masukBerkasNama)) {
    if (stopPlayback.load(std::memory_order_relaxed)) LOG_WRN("Playback refused - capture in progress");
    else {
      LOG_INF("Playback enabled (SD file selected)");
      jalankanPemutaran = true;
    }
  } else LOG_WRN("File %s doesn't exist when Playback requested", masukBerkasNama);

  if (jalankanPemutaran) {
    // putar mjpeg dari SD
    mjpegStruct mjpegData;
    
    // Header keluaran bagi permintaan putar kembali.
    // Mencegah peramban dan penggaruk proksi untuk menghindari kelelahan ingatan.
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache, no-store, must-revalidate");
    httpd_resp_set_hdr(req, "Pragma", "no-cache");
    httpd_resp_set_hdr(req, "Expires", "0");
    // Pastikan koneksi yang terus menerus untuk transfer yang terus-menerus.
    httpd_resp_set_hdr(req, "Connection", "keep-alive");
    // Lengkapi konfigurasi CORS untuk embedding video lintas-origin.
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, OPTIONS");
    // Atur tipe MIME untuk streaming MJPEG.
    httpd_resp_set_type(req, STREAM_CONTENT_TYPE);
    
    char hdrWadah[HDR_BUF_LEN];
    openSDfile(masukBerkasNama);
    mjpegData = getNextFrame(true);
    
    while (jalankanPemutaran) {
      size_t jpgPanjang = mjpegData.buffLen;
      size_t buffOffset = mjpegData.buffOffset;
      if (!jpgPanjang && !buffOffset) {
        // lengkapi mjpeg streaming putar
        hasilOperasi = httpd_resp_sendstr_chunk(req, JPEG_BOUNDARY);
        jalankanPemutaran = false; 
      } else {
        if (jpgPanjang) {
          if (mjpegData.jpegSize) { // awal bingkai
            // Kirim gabungan batasan dan header MJPEG.
            snprintf(hdrWadah, sizeof(hdrWadah), JPEG_BOUNDARY JPEG_TYPE, mjpegData.jpegSize);
            if (hasilOperasi == ESP_OK) hasilOperasi = httpd_resp_sendstr_chunk(req, hdrWadah);   
          } 
          // kirim buffer 
          if (hasilOperasi == ESP_OK) hasilOperasi = httpd_resp_send_chunk(req, (const char*)iSDbuffer+buffOffset, jpgPanjang);
        }
        if (hasilOperasi == ESP_OK) mjpegData = getNextFrame(); 
        else {
          // ketika peramban menutup pemutaran mendapatkan kesalahan kirim
          LOG_VRB("Playback aborted due to error: %s", espErrMsg(hasilOperasi));
          stopPlaying("Browser closed");
		  break; // Loop keluar aman untuk mencegah loop tak terbatas pada kesalahan pengiriman.
        }
      }
    }
    if (hasilOperasi == ESP_OK) httpd_resp_sendstr_chunk(req, NULL);
    sustainId = epokKini;
  } 
  if (!jalankanPemutaran && paksaPemutaran) {
    // matikan pemutaran pada peramban
    paksaPemutaran = false;
    wsAsyncSendJson("ustatus", "\"forcePlayback\":0");
  }
}

static void showStream(httpd_req_t* req, uint8_t taskNum) {
  // mulai streaming hidup ke peramban
  esp_err_t hasilOperasi = ESP_OK; 
  size_t jpgPanjang = 0;
  uint8_t* jpgBuf = NULL;
  uint32_t waktuMulai = millis();
  uint32_t jumlahBingkai = 0;
  uint32_t mjpegPanjang = 0;
  
  apakahMenyiarkan[taskNum] = true;
  setStreamFrameActive(taskNum, true);
  if (!taskNum) {
    gerakanJpegPanjang = 0;
  }
  
  // Header keluaran untuk permintaan streaming.
  // Mencegah peramban dan penggaruk proksi untuk menghindari kelelahan ingatan.
  httpd_resp_set_hdr(req, "Cache-Control", "no-cache, no-store, must-revalidate");
  httpd_resp_set_hdr(req, "Pragma", "no-cache");
  httpd_resp_set_hdr(req, "Expires", "0");
  // Pastikan koneksi yang terus menerus untuk transfer yang terus-menerus.
  httpd_resp_set_hdr(req, "Connection", "keep-alive");
  // Lengkapi konfigurasi CORS untuk embedding video lintas-origin.
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Methods", "GET, OPTIONS");
  // Atur tipe MIME untuk streaming MJPEG.
  httpd_resp_set_type(req, STREAM_CONTENT_TYPE);
  
  char hdrWadah[HDR_BUF_LEN];
  int sockfd = httpd_req_to_sockfd(req);
  uint32_t beruntunBatasWaktuTotal = 0;
  
  while (apakahMenyiarkan[taskNum]) {
    // stream dari kamera pada laju bingkai kini
    if (xSemaphoreTake(semaforBingkai[taskNum], pdMS_TO_TICKS(MAX_FRAME_WAIT)) == pdFAIL) {
      beruntunBatasWaktuTotal++;

      // Periksa apakah socket klien masih tersambung
      if (sockfd >= 0) {
        char probe;
        int r = recv(sockfd, &probe, 1, MSG_PEEK | MSG_DONTWAIT);
        if (r == 0 || (r < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
          LOG_VRB("Stream client disconnected (sockfd %d, r=%d, errno=%d)", sockfd, r, errno);
          apakahMenyiarkan[taskNum] = false;
          break;
        }
      }

      // Jika belum menerima bingkai untuk 10 timeout berturut-turut (~12s)
      if (beruntunBatasWaktuTotal >= 10) {
        LOG_WRN("Stream task %u stalled: 10 consecutive frame timeouts, aborting stream", taskNum);
        apakahMenyiarkan[taskNum] = false;
        break;
      }
      continue;
    }
    
    beruntunBatasWaktuTotal = 0;
    StreamFrame frame = {};
    const bool gerakanDiagnostikSiaran = debugGerakan && !taskNum;
    
    if (gerakanDiagnostikSiaran) {
      frame = getStreamFrame(taskNum);
      if (frame.owner != nullptr) releaseStreamFrame(taskNum, frame);
      // stream pelacakan gerak pada tugas 0 saja, tunggu gambar pemetaan bergerak baru
      if (xSemaphoreTake(semaforGerakan, pdMS_TO_TICKS(MAX_FRAME_WAIT)) == pdFAIL) {
        // Tetap catat pemberitahuannya sampai JPEG bergerak siap.
        xSemaphoreGive(semaforBingkai[taskNum]);
        // Hasil minimal yang aman untuk mencegah loop ketat, bukan penundaan sewenang-wenang
        vTaskDelay(pdMS_TO_TICKS(1));
        continue;
      }
      
      // Gunakan gambar hasil checkMotion()
      jpgPanjang = gerakanJpegPanjang;
      if (!jpgPanjang) {
        xSemaphoreGive(semaforGerakan);
        xSemaphoreGive(semaforBingkai[taskNum]);
        // Hasil minimal yang aman untuk mencegah loop ketat
        vTaskDelay(pdMS_TO_TICKS(1));
        continue;
      }
      jpgBuf = jpegGerakan;
    } else {
      frame = getStreamFrame(taskNum);
      if (frame.owner == nullptr) continue;
      if (frame.data == nullptr || !frame.size) {
        releaseStreamFrame(taskNum, frame);
        continue;
      }
      jpgPanjang = frame.size;
      jpgBuf = frame.data;
    }
    
    if (hasilOperasi == ESP_OK) {
      // Kirim gabungan batasan dan header MJPEG.
      snprintf(hdrWadah, sizeof(hdrWadah), JPEG_BOUNDARY JPEG_TYPE, jpgPanjang);
      hasilOperasi = httpd_resp_sendstr_chunk(req, hdrWadah);
    }
    
    if (hasilOperasi == ESP_OK) {
      // Kirim data gambar.
      hasilOperasi = httpd_resp_send_chunk(req, (const char*)jpgBuf, jpgPanjang);
      jumlahBingkai++;
    }
    
    mjpegPanjang += (uint32_t)jpgPanjang;
    
    if (hasilOperasi != ESP_OK) {
      // Dapatkan kesalahan ketika peramban menutup stream atau waktu keluar.
      LOG_VRB("Streaming aborted due to error: %s", espErrMsg(hasilOperasi));
      apakahMenyiarkan[taskNum] = false;
      if (gerakanDiagnostikSiaran) {
        xSemaphoreGive(semaforGerakan);
      } else releaseStreamFrame(taskNum, frame);
      break; // Penyatuan keluar dengan aman.
    }
    if (gerakanDiagnostikSiaran) {
      gerakanJpegPanjang = 0;
      xSemaphoreGive(semaforGerakan);
    } else releaseStreamFrame(taskNum, frame);
    jpgPanjang = 0;
  }
  
  setStreamFrameActive(taskNum, false);
  if (hasilOperasi == ESP_OK) {
    httpd_resp_sendstr_chunk(req, NULL);
  }
  
  uint32_t mjpegWaktu = millis() - waktuMulai;
  float mjpegWaktuF = (float)mjpegWaktu / 1000.0f; // seconds
  float fps = (mjpegWaktuF > 0.0f) ? ((float)jumlahBingkai / mjpegWaktuF) : 0.0f;
  
  LOG_INF("MJPEG: %lu frames, total %s in %0.1fs @ %0.1ffps", 
          (unsigned long)jumlahBingkai, fmtSize(mjpegPanjang), mjpegWaktuF, fps);
}

static void audioStream(httpd_req_t* req, uint8_t taskNum) {
  // keluaran arus audio WAV ke NVR jauh
#if INCLUDE_AUDIO
  if (penguatanMic) {
    esp_err_t hasilOperasi = ESP_OK;
    httpd_resp_set_type(req, "audio/wav");
    httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*");
    apakahMenyiarkan[taskNum] = true;
    uint32_t sampelTotalTotal = 0;
    bitaAudio = WAV_HDR_LEN;
    updateWavHeader();
    while (apakahMenyiarkan[taskNum]) {
      if (bitaAudio) {
        sampelTotalTotal += bitaAudio / 2; // Sampel 16 bit. Hitung sebelum mengosongkan penghitung bita audio.
        hasilOperasi = httpd_resp_send_chunk(req, (const char*)penyanggaAudio, bitaAudio); 
        bitaAudio = 0;
      } else {
        // Didorong-malat menunggu buffer audio dimuat, dengan cadangan aman
        if (audioSiapSemafor != NULL) {
          // CATATAN: Tugas pengambilan audio/ISR harus memanggil xSemaphoreGiveDiodioReadySemaphore) 
          // (atau xSemaphoreGiveFreISR) ketika data audio baru tersedia untuk membangunkan tugas ini.
          xSemaphoreTake(audioSiapSemafor, pdMS_TO_TICKS(50));
        } else {
          delay(20); // Kumpul pengaman: Izinkan waktu buffer dimuat.
        }
      }
      if (hasilOperasi != ESP_OK) {
        apakahMenyiarkan[taskNum] = false; // Koneksi klien ditutup.
      }
    }
    bitaAudio = 1; // berhenti memuat buffer
    if (hasilOperasi == ESP_OK) httpd_resp_sendstr_chunk(req, NULL);
    LOG_INF("WAV: sent %lu samples", sampelTotalTotal);
  } else LOG_WRN("No ESP mic defined or mic is off");
#else 
  httpd_resp_sendstr(req, NULL);
#endif
}

static void srtStream(httpd_req_t* req, uint8_t taskNum) {
  // buat masukan subtitel untuk streaming, terdiri dari timestamp
  // Ditambah data telemetri jika telemetri diaktifkan
  esp_err_t hasilOperasi = ESP_OK;
  apakahMenyiarkan[taskNum] = true;
  httpd_resp_set_type(req, "text/plain");
  httpd_resp_set_hdr(req, "Access-Control-Allow-Origin", "*"); 
  int srtUrutanNomor = 0;
  uint32_t waktuSrt = 0;
  const uint32_t jedaSampel = 1000 * (jedaSrt < 1 ? 1 : jedaSrt);
  char srtHdr[100];
  char waktuTeks[10];
  while (apakahMenyiarkan[taskNum]) {
    srtUrutanNomor++;
    uint32_t waktuMulai = millis();
    formatElapsedTime(waktuTeks, waktuSrt, true);
    size_t penunjukSrt = sprintf(srtHdr, "%d\n%s --> ", srtUrutanNomor, waktuTeks);
    waktuSrt += jedaSampel;
    formatElapsedTime(waktuTeks, waktuSrt, true);
    penunjukSrt += sprintf(srtHdr + penunjukSrt, "%s\n", waktuTeks);
    time_t epokKini = getEpoch();
    penunjukSrt += strftime(srtHdr + penunjukSrt, 12, "%H:%M:%S  ", localtime(&epokKini));
    httpd_resp_send_chunk(req, (const char*)srtHdr, penunjukSrt);
#if INCLUDE_TELEM
    // tambahkan data telemetri 
    if (telemetriGunakan) {
      storeSensorData(true);
      if (bitaSrt) hasilOperasi = httpd_resp_send_chunk(req, (const char*)penyanggaSrt, bitaSrt);
      bitaSrt = 0;
    }
#endif
    if (hasilOperasi == ESP_OK) hasilOperasi = httpd_resp_sendstr_chunk(req, "\n\n");
    if (hasilOperasi != ESP_OK) {
      apakahMenyiarkan[taskNum] = false; // koneksi klien ditutup
    } else {
      uint32_t tersisaWaktu = jedaSampel - (millis() - waktuMulai);
      if (tersisaWaktu > 0 && apakahMenyiarkan[taskNum]) {
        // Didorong-pertunjukan tunggu dengan waktu habis untuk memungkinkan bangun langsung bila streaming berhenti
        if (siaranBerhentiSemafor[taskNum] != NULL) {
          xSemaphoreTake(siaranBerhentiSemafor[taskNum], pdMS_TO_TICKS(tersisaWaktu));
        } else {
          vTaskDelay(pdMS_TO_TICKS(tersisaWaktu)); // Mundur dengan aman
        }
      }
    }
  }
  if (hasilOperasi == ESP_OK) httpd_resp_sendstr_chunk(req, NULL);
  LOG_INF("SRT: sent %d subtitles", srtUrutanNomor);
}

void stopSustainTask(int idTugas) {
  apakahMenyiarkan[idTugas] = false;
  if (idTugas < gambarAliran && semaforBingkai[idTugas] != NULL) xSemaphoreGive(semaforBingkai[idTugas]);
  
  // Bangun setiap tugas menunggu saat stream stop atau tugas bebas
  if (idTugas < MAX_STREAMS) {
    if (siaranBerhentiSemafor[idTugas] != NULL) xSemaphoreGive(siaranBerhentiSemafor[idTugas]);
    if (tugasBebasSemafor[idTugas] != NULL) xSemaphoreGive(tugasBebasSemafor[idTugas]);
  }
}

// Fungsi pembantu untuk menunggu tugas menjadi bebas, menggantikan jajak pendapat
static void waitForTaskFree(uint8_t taskNum) {
  if (tugasBebasSemafor[taskNum] != NULL) {
    xSemaphoreTake(tugasBebasSemafor[taskNum], pdMS_TO_TICKS(2000));
  } else {
    // Jatuh kembali ke delay polling jika semaphore tidak tersedia
    for (int w = 0; w < 40 && sustainReq[taskNum].inUse; w++) delay(50);
  }
}

static void sustainTask(void* p) {
  // Tangani permintaan HTTP dan HTTPS berkelanjutan dalam tugas terpisah.
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    uint8_t i = *(uint8_t*)p; // mengidentifikasi nomor tugas
    if (i == 0) {
      if (!strcmp(sustainReq[i].activity, "download")) fileHandler(sustainReq[i].req, true); 
      else if (!strcmp(sustainReq[i].activity, "playback")) showPlayback(sustainReq[i].req);
      else if (!strcmp(sustainReq[i].activity, "stream")) showStream(sustainReq[i].req, i);
    } 
    else if (i == 1) showStream(sustainReq[i].req, i);
    else if (i == 2) audioStream(sustainReq[i].req, i);
    else if (i == 3) srtStream(sustainReq[i].req, i);
    // pembersihan sebagai permintaan sekarang lengkap saat kembali
    if (httpd_req_async_handler_complete(sustainReq[i].req) != ESP_OK) LOG_ERR("Failed to free req for sustain task: %i", i);
    sustainReq[i].inUse = false; 
    // Beritahu setiap penangan menunggu bahwa tugas sekarang bebas
    if (tugasBebasSemafor[i] != NULL) xSemaphoreGive(tugasBebasSemafor[i]);
  }
  vTaskDelete(NULL);
}

void startSustainTasks() {
  // mulai httpd melanjutkan tugas
  if (gambarSiaran || rtspVideo) jumlahAliran = gambarAliran = 2;
  if (suaraSiaran || audioRtsp) jumlahAliran = 3;
  if (srtSiaran || takarirRtsp) jumlahAliran = 4;
  if (jumlahAliran > MAX_STREAMS) {
    LOG_WRN("numStreams %d exceeds MAX_STREAMS %d", jumlahAliran, MAX_STREAMS);
    jumlahAliran = MAX_STREAMS;
  }
  
  // Inisialisasikan objek-show-driven tunggu semaphores
  for (int i = 0; i < MAX_STREAMS; i++) {
    if (siaranBerhentiSemafor[i] == NULL) siaranBerhentiSemafor[i] = xSemaphoreCreateBinary();
    if (tugasBebasSemafor[i] == NULL) tugasBebasSemafor[i] = xSemaphoreCreateBinary();
  }
  if (audioSiapSemafor == NULL) audioSiapSemafor = xSemaphoreCreateBinary();

  for (int i = 0; i < jumlahAliran; i++) {
    sustainReq[i].taskNum = i; // jadi tugas tahu nomor
    if ((i == 1 && rtspVideo) || (i == 2 && audioRtsp) || (i == 3 && takarirRtsp)) continue; // Tugas RTSP dibuat di rtsp.cpp
    uint16_t siaranTumpukanUkuranData = i == 0 ? SUSTAIN0_STACK_SIZE : SUSTAINn_STACK_SIZE;
    xTaskCreateWithCaps(sustainTask, "sustainTask", siaranTumpukanUkuranData, &sustainReq[i].taskNum, SUSTAIN_PRI, &sustainPegangan[i], STACK_MEM);
  }
  
  LOG_INF("Started %d sustain tasks", jumlahAliran);
  debugMemory("startSustainTasks");
}

esp_err_t appSpecificSustainHandler(httpd_req_t* req) {
  // pemeriksaan pertama bila otentikasi diperlukan & dilewati
  esp_err_t hasilOperasi = ESP_FAIL;
  if (checkAuth(req)) { 
    // menangani permintaan berjalan panjang sebagai tugas terpisah
    // memperoleh rincian dari string query
	char variabel[FILE_NAME_LEN]; // Lingkup lokal untuk mencegah permintaan korupsi yang bersamaan.
    char value[FILE_NAME_LEN];    // Lingkup lokal untuk mencegah permintaan korupsi yang bersamaan.
    if (extractQueryKeyVal(req, variabel, value, sizeof(value)) == ESP_OK) {
      // putar, unduh, streaming web menggunakan tugas 0
      // remote streaming eg video menggunakan tugas 1, tugas audio 2, srt tugas 3
      uint8_t taskNum = 99;
      if (!strcmp(variabel, "download")) taskNum = 0;
      else if (!strcmp(variabel, "playback")) taskNum = 0;
      else if (!strcmp(variabel, "stream")) taskNum = 0;
      else if (!strcmp(variabel, "video") && !rtspVideo) taskNum = 1;
      else if (!strcmp(variabel, "audio") && !audioRtsp) taskNum = 2;
      else if (!strcmp(variabel, "srt") && !takarirRtsp) taskNum = 3;
      if (taskNum < jumlahAliran) {
        if (taskNum == 0) {
          if (req->method == HTTP_HEAD) { 
            // cek permintaan tugas dari halaman web aplikasi
            if (sustainReq[taskNum].inUse) {
              // tugas tidak bebas, coba menghentikannya untuk arus baru
              if (!strcmp(variabel, "stream")) {
                apakahMenyiarkan[taskNum] = false;
                if (!taskNum) jalankanPemutaran = false; // hanya untuk tugas 0
                if (taskNum < gambarAliran && semaforBingkai[taskNum] != NULL) xSemaphoreGive(semaforBingkai[taskNum]);
                waitForTaskFree(taskNum);
               }
            } 
            if (sustainReq[taskNum].inUse) {
              LOG_WRN("Task %d not free", taskNum);
              httpd_resp_set_status(req, "500 No free task");
            }
            else {
              sustainId = epokKini; // tugas tersedia
              hasilOperasi = ESP_OK;
            }
            httpd_resp_sendstr(req, NULL);
            return hasilOperasi;
          }
        } else {
          // stop streaming remote bila sedang aktif
          if (taskNum < MAX_STREAMS) {
            if (sustainReq[taskNum].inUse) {
              apakahMenyiarkan[taskNum] = false;
              if (taskNum < gambarAliran && semaforBingkai[taskNum] != NULL) xSemaphoreGive(semaforBingkai[taskNum]);
              waitForTaskFree(taskNum);
            }
          }
        }
            
        // permintaan aksi jika tugas tersedia
        if (sustainReq[taskNum].inUse && taskNum == 0 && !strcmp(variabel, "stream")) {
          // Jika tugas 0 sedang digunakan ketika memulai stream baru, ijinkan hingga 2 detik untuk stream sebelumnya untuk melepaskan
          waitForTaskFree(taskNum);
        }
        if (!sustainReq[taskNum].inUse) {
          // buat salinan data permintaan dan pass permintaan tugas diindeks berdasarkan permintaan
          uint8_t i = taskNum;
          httpd_req_t* copy = NULL;
          if ((hasilOperasi = httpd_req_async_handler_begin(req, &copy)) != ESP_OK) {
            LOG_ERR("Failed to copy req for sustain task: %i", i);
            return hasilOperasi;
          }
		  sustainReq[i].inUse = true; // Atur hanya setelah penanganan yang sukses mulai mencegah kebocoran sumber daya.
          sustainReq[i].req = copy;
          strncpy(sustainReq[i].activity, variabel, sizeof(sustainReq[i].activity) - 1); 
          // aktifkan tugas yang relevan
          xTaskNotifyGive(sustainPegangan[i]);
          return ESP_OK;
        } else httpd_resp_set_status(req, "500 No free task");
      } else {
        if (taskNum < MAX_STREAMS) LOG_WRN("Task not created for stream: %s, numStreams %d", variabel, jumlahAliran);
        else LOG_WRN("Invalid: %s, as using RTSP", variabel);
        httpd_resp_set_status(req, "400 Invalid url");
      }
    } else httpd_resp_set_status(req, "400 Bad URL");
    httpd_resp_sendstr(req, NULL);
  } 
  return hasilOperasi;
}

#else

// dummies
esp_err_t appSpecificSustainHandler(httpd_req_t* req) {return ESP_OK;}

#endif // AUXILIARY