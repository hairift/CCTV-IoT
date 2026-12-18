// Pasang pustaka dari https://github.com/rjsachse/ESP32-RTSPServer.git atau pengelola pustaka Arduino

  // Inisialisasi server RTSP
  /**
   * @brief Siapkan server RTSP dengan konfigurasi yang dipilih.
   *
   * Berikan parameter secara langsung atau atur properti objek
   * RTSPServer sebelum memanggil begin().
   * Parameter yang tidak diatur memakai nilai bawaan pustaka.
   *
   * @param transport Jenis aliran. Bawaan VIDEO_AND_SUBTITLES.
   * @param rtspPort Port RTSP, bawaan 554.
   * @param sampleRate Laju sampel wajib diisi bila audio aktif. Bawaan 0.
   * @param port1 Port video, audio atau takarir sesuai jenis aliran. Bawaan 5430.
   * @param port2 Port audio atau takarir sesuai jenis aliran. Bawaan 5432.
   * @param port3 Port takarir, bawaan 5434.
   * @param rtpIp IP multicast RTP, bawaan IPAddress(239, 255, 0, 1).
   * @param rtpTTL TTL paket multicast RTP, bawaan 64.
   * @return true jika berhasil, false jika gagal.
   */
// RjSachse 2025

#include "appGlobals.h"

bool rtspVideo = false;
bool audioRtsp = false;
bool takarirRtsp = false;

#if INCLUDE_RTSP
#if __has_include("../libraries/ESP32-RTSPServer/src/ESP32-RTSPServer.h")
#include <ESP32-RTSPServer.h> 
RTSPServer peladenRtsp;

//Nonaktifkan pembatasan untuk mengizinkan beberapa klien pada semua moda transpor (TCP, UDP, Multicast)
//#define OVERRIDE_RTSP_SINGLE_CLIENT_MODE
int rtspPort;
uint16_t rtpVideoPort;
uint16_t rtpAudioPort;
uint16_t rtpSubtitlesPort;
char RTP_ip[MAX_IP_LEN];
uint8_t rtspMaksimumKlienTotal;
uint8_t rtpTTL;
char RTSP_Name[MAX_HOST_LEN-1] = "";
char RTSP_Pass[MAX_PWD_LEN-1] = "";
bool gunakanAutentikasi;

IPAddress rtpIp;
char transportTeks[30];  // Sesuaikan ukuran yang diperlukan

RTSPServer::TransportType determineTransportType() { 
  if (rtspVideo && audioRtsp && takarirRtsp) { 
    strcpy(transportTeks, "s: Video, Audio & Subtitles");
    return RTSPServer::VIDEO_AUDIO_SUBTITLES; 
  } else if (rtspVideo && audioRtsp) { 
    strcpy(transportTeks, "s: Video & Audio");
    return RTSPServer::VIDEO_AND_AUDIO; 
  } else if (rtspVideo && takarirRtsp) { 
    strcpy(transportTeks, "s: Video & Subtitles");
    return RTSPServer::VIDEO_AND_SUBTITLES; 
  } else if (audioRtsp && takarirRtsp) { 
    strcpy(transportTeks, "s: Audio & Subtitles");
    return RTSPServer::AUDIO_AND_SUBTITLES; 
  } else if (rtspVideo) { 
    strcpy(transportTeks, ": Video");
    return RTSPServer::VIDEO_ONLY; 
  } else if (audioRtsp) { 
    strcpy(transportTeks, ": Audio");
    return RTSPServer::AUDIO_ONLY; 
  } else if (takarirRtsp) { 
    strcpy(transportTeks, ": Subtitles");
    return RTSPServer::SUBTITLES_ONLY; 
  } else { 
    strcpy(transportTeks, ": None!");
    return RTSPServer::NONE; 
  }
}

#if defined(ISCAM) && !defined(AUXILIARY)

static void sendRTSPVideo(void* p) {
  // Kirim bingkai jpeg melalui RTSP pada tingkat bingkai kini
  uint8_t taskNum = 1;
  setStreamFrameActive(taskNum, true);
  while (true) {
    if (semaforBingkai[taskNum] != NULL) {
      if (xSemaphoreTake(semaforBingkai[taskNum], pdMS_TO_TICKS(MAX_FRAME_WAIT)) == pdTRUE) {
        StreamFrame frame = getStreamFrame(taskNum);
        if (frame.owner != nullptr) {
          if (frame.data != nullptr && frame.size && peladenRtsp.readyToSendFrame()) {
            peladenRtsp.sendRTSPFrame(frame.data, frame.size, quality, dataBingkai[fsizePenunjuk].frameWidth, dataBingkai[fsizePenunjuk].frameHeight);
          }
          releaseStreamFrame(taskNum, frame);
        }
      }
    } else delay(100);
  }
  vTaskDelete(NULL);
}

void sendRTSPSubtitles(void* argumen) { 
  char data[100];
  time_t epokKini = getEpoch();
  size_t len = strftime(data, 12, "%H:%M:%S  ", localtime(&epokKini));
  len += sprintf(data + len, "FPS: %lu", peladenRtsp.rtpFps);
#if INCLUDE_TELEM
  // tambahkan data telemetri 
  if (telemetriGunakan) {
    storeSensorData(true);
    if (bitaSrt) len += sprintf(data + len, "%s", (const char*)penyanggaSrt);
    bitaSrt = 0;
  }
#endif
  peladenRtsp.sendRTSPSubtitles(data, len);
}

static void startRTSPSubtitles(void* argumen) {
  peladenRtsp.startSubtitlesTimer(sendRTSPSubtitles); // Periode 1-detik
  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  vTaskDelete(NULL); // tak tercapai
}

#endif // hanya kamera tugas RTSP

static void sendRTSPAudio(void* p) {
#if INCLUDE_AUDIO
  // kirim potongan audio melalui RTSP
  bitaAudio = 0;
  while (true) {
    if (penguatanMic && bitaAudio && peladenRtsp.readyToSendAudio()) {
      peladenRtsp.sendRTSPAudio((int16_t*)penyanggaAudio, bitaAudio);
      bitaAudio = 0;
    } 
    delay(20);
  }
#endif
  vTaskDelete(NULL);
}

static void initRTSP() {
#ifdef ISVC
  // Inisialisasi server RTSP untuk VC menggunakan konstanta
  rtspVideo = takarirRtsp = false;
  audioRtsp = true;
  strcpy(RTP_ip, "239.255.0.1");
  rtspPort = 554;
  rtpAudioPort = 5432; 
  rtpVideoPort = 0; 
  rtpSubtitlesPort = 0;
  rtspMaksimumKlienTotal = 1;
  rtpTTL = 1; 
#endif
}

void prepRTSP() {
  initRTSP();
  gunakanAutentikasi = peladenRtsp.setCredentials(RTSP_Name, RTSP_Pass); // Atur otentikasi RTSP
  RTSPServer::TransportType transport = determineTransportType();
  rtpIp.fromString(RTP_ip);
  peladenRtsp.transport = transport;
#if INCLUDE_AUDIO
  peladenRtsp.sampleRate = SAMPLE_RATE; 
#endif
  peladenRtsp.rtspPort = rtspPort; 
  peladenRtsp.rtpVideoPort = rtpVideoPort; 
  peladenRtsp.rtpAudioPort = rtpAudioPort; 
  peladenRtsp.rtpSubtitlesPort = rtpSubtitlesPort;
  peladenRtsp.rtpIp = rtpIp; 
  peladenRtsp.maxRTSPClients = rtspMaksimumKlienTotal;
  peladenRtsp.rtpTTL = rtpTTL; 
    
  if (transport != RTSPServer::NONE) {
    if (peladenRtsp.init()) { 
      LOG_INF("RTSP server started successfully with transport%s", transportTeks);
      LOG_INF("Connect to: rtsp://%s%s:%d%s", gunakanAutentikasi ? "<username>:<password>@" : "", formatIPstr(), 
        peladenRtsp.rtspPort, gunakanAutentikasi ? " (credentials not shown for security reasons)" : "");

      // mulai tugas RTSP, perlu stack lebih besar untuk video
#if defined(ISCAM) && !defined(AUXILIARY)
      if (rtspVideo) xTaskCreateWithCaps(sendRTSPVideo, "sendRTSPVideo", 1024 * 5, NULL, SUSTAIN_PRI, &sustainPegangan[1], STACK_MEM); 
      if (audioRtsp) xTaskCreateWithCaps(sendRTSPAudio, "sendRTSPAudio", 1024 * 5, NULL, SUSTAIN_PRI, &sustainPegangan[2], STACK_MEM);
      if (takarirRtsp) xTaskCreateWithCaps(startRTSPSubtitles, "startRTSPSubtitles", 1024 * 1, NULL, SUSTAIN_PRI, &sustainPegangan[3], STACK_MEM);
#endif
#ifdef ISVC
      xTaskCreate(sendRTSPAudio, "sendRTSPAudio", 1024 * 5, NULL, 5, NULL);
#endif
    } else LOG_ERR("Failed to start RTSP server"); 
  } else LOG_WRN("RTSP server not started, no transport selected");
}

#else
#error "Need to install ESP32-RTSPServer library"
#endif // has_include

#endif // INCLUDE_RTSP
