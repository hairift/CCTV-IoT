/*
Komunikasi UART antara kamera dan papan pendamping.
Hubungkan TX ke RX pada kedua arah dan satukan GND. Atur pin melalui web.
Bingkai terdiri atas 0x55, panjang, muatan, CRC8 panjang dan muatan, lalu 0xAA.

initUart() menyiapkan jalur. uartTxPayload() menyimpan muatan terbaru dalam
antrean satu slot. uartTxTask() memanggil writeFrame() yang menyusun paket
melalui serializePacket() dan menulisnya dengan perlindungan mutex.
uartRxTask() membaca saat ada peristiwa atau setelah 20 ms tanpa aktivitas.
parserFeed() memeriksa CRC. payloadConsumerTask() meneruskan data ke aplikasi.
Jangan gunakan HB_PING atau HB_PONG sebagai bita awal muatan aplikasi.
Setiap bingkai sah memperbarui waktu koneksi. uartLinkUp() melaporkan putus
setelah HB_TIMEOUT_MS. Galat paritas, luapan FIFO dan jeda di tengah bingkai
memaksa pengurai mencari penanda 0x55 berikutnya.

s60sc 2022, 2024, 2026
*/

#include "appGlobals.h"

#if INCLUDE_UART
#if ESP_ARDUINO_VERSION < ESP_ARDUINO_VERSION_VAL(3, 1, 0)
#error uart.cpp must be compiled with arduino-esp32 core v3.1.0 or higher
#endif
#include "driver/uart.h"

#define BUF_SIZE 256
#define PAYLOAD_MAX_LEN 32
#define FRAME_START_BYTE 0x55
#define FRAME_END_BYTE 0xAA
#define RX_IDLE_TIMEOUT_MS 20
#define UART_BAUD_RATE 921600

// Heartbeat
#define HB_INTERVAL_MS 1000
#define HB_TIMEOUT_MS 3000   // Setidaknya 2–3 kali HB_INTERVAL_MS

// Koneksi UART untuk Auxiliary
int uartTxdPin;
int uartRxdPin;
static uart_port_t uartId;

typedef struct {
  uint8_t data[PAYLOAD_MAX_LEN];
  uint8_t length;
} tx_payload_t;

typedef struct {
  uint8_t data[PAYLOAD_MAX_LEN];
  uint8_t length;
} rx_msg_t;

// Struktur komunikasi
static QueueHandle_t uart_Peristiwa_Antrean = NULL;
static QueueHandle_t tx_Paket_Antrean = NULL;  // kedalaman 1, ditulis dengan xQueOverwrite
static QueueHandle_t rx_Pesan_Antrean = NULL;     // kedalaman 1, ditulis dengan xQueOverwrite
static SemaphoreHandle_t uartTxMutex = NULL;  // serialises uart menulis dari uartTxTask dan uartRxTask

// Hanya uartRxTask() yang dapat mengubah status sinyal berkala ini.
static std::atomic<bool> linkUp = false;
static std::atomic<uint32_t> terakhirRxMs = 0;  // waktu dari bingkai terakhir yang valid
static uint8_t hbUrutan = 0;               // klien: nomor urutan ping terakhir
static uint32_t hbTerkirimMs = 0;           // klien: waktu ping terakhir dikirim
static uint32_t hbRttMs = 0;            // client: terakhir diukur waktu perjalanan bulat

#define CHECK_ALLOC(ptr) ESP_ERROR_CHECK((ptr) != NULL ? ESP_OK : ESP_ERR_NO_MEM)

static uint8_t calculateCrc8(const uint8_t *data, size_t length) {
  uint8_t crc = 0x00;
  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];
    for (int j = 0; j < 8; j++) {
      if (crc & 0x80) crc = (crc << 1) ^ 0x31;
      else crc <<= 1;
    }
  }
  return crc;
}

static size_t serializePacket(uint8_t *buffer, const uint8_t* payload, uint8_t muatan_Panjang) {
  if (muatan_Panjang == 0 || muatan_Panjang > PAYLOAD_MAX_LEN) return 0;
  buffer[0] = FRAME_START_BYTE;
  buffer[1] = muatan_Panjang;
  memcpy(&buffer[2], payload, muatan_Panjang);
  buffer[2 + muatan_Panjang] = calculateCrc8(&buffer[1], (size_t)muatan_Panjang + 1);
  buffer[3 + muatan_Panjang] = FRAME_END_BYTE;
  return (size_t)4 + muatan_Panjang;
}

// Buat bingkai dan kirim melalui UART dari uartTxTask() atau uartRxTask().
// Tanpa penyangga TX, uart_write_bytes() menunggu semua bita masuk ke
// FIFO perangkat keras sehingga uart_wait_tx_done() tidak diperlukan. Mutex mencegah bingkai
// dari dua tugas yang saling berhubungan.
static void writeFrame(const uint8_t *payload, uint8_t len) {
  uint8_t wire_Bingkai[PAYLOAD_MAX_LEN + 4];
  size_t bita_Ke_Send = serializePacket(wire_Bingkai, payload, len);
  if (bita_Ke_Send == 0 || uartTxMutex == NULL) return;
  xSemaphoreTake(uartTxMutex, portMAX_DELAY);
  int bita_Written = uart_write_bytes(uartId, (const void *)wire_Bingkai, bita_Ke_Send);
  xSemaphoreGive(uartTxMutex);
  if (bita_Written < 0) {
    LOG_ERR("Driver error: TX failed completely");
  } else if ((size_t)bita_Written < bita_Ke_Send) {
    LOG_WRN("Short TX write: %u of %u", (unsigned)bita_Written, (unsigned)bita_Ke_Send);
  }
}

// --------------------------------------------------------------------
// Frame parser. Keadaan adalah file-statis, jadi TIDAK reentrant: hanya
// uartRxTask() may call parserFeed()/parserReset()/parserIsIdle().
// --------------------------------------------------------------------
typedef enum { STATE_START, STATE_LEN, STATE_PAYLOAD, STATE_CRC, STATE_END } parser_state_t;

static parser_state_t p_Keadaan = STATE_START;
static uint8_t p_Crc_Penyangga[PAYLOAD_MAX_LEN + 1];
static uint8_t p_Muatan_IndeksUrut = 0;
static uint8_t p_Diharapkan_Panjang = 0;
static uint8_t p_Diterima_Crc = 0;

static void parserReset(void) {
  p_Keadaan = STATE_START;
  p_Muatan_IndeksUrut = 0;
  p_Diharapkan_Panjang = 0;
  p_Diterima_Crc = 0;
}

static bool parserIsIdle(void) {
  return p_Keadaan == STATE_START;
}

// Proses satu bita. Tulis muatan ke msg->data segera setelah diterima
// CRC (CR), jadi msg hanya boleh digunakan ketika ini kembali benar.
static bool parserFeed(uint8_t incoming, rx_msg_t *msg) {
  switch (p_Keadaan) {
    case STATE_START:
      if (incoming == FRAME_START_BYTE) p_Keadaan = STATE_LEN;
    break;
    case STATE_LEN:
      if (incoming > 0 && incoming <= PAYLOAD_MAX_LEN) {
        p_Diharapkan_Panjang = incoming;
        p_Crc_Penyangga[0] = incoming;
        p_Muatan_IndeksUrut = 0;
        p_Keadaan = STATE_PAYLOAD;
      } else if (incoming == FRAME_START_BYTE) {
        // Back-to-back start bytes: yang satu ini mungkin awal yang sebenarnya, tetap menempatkan
      } else {
        p_Keadaan = STATE_START;
      }
    break;
    case STATE_PAYLOAD:
      msg->data[p_Muatan_IndeksUrut] = incoming;
      p_Crc_Penyangga[1 + p_Muatan_IndeksUrut] = incoming;
      p_Muatan_IndeksUrut++;
      if (p_Muatan_IndeksUrut >= p_Diharapkan_Panjang) p_Keadaan = STATE_CRC;
    break;
    case STATE_CRC:
      p_Diterima_Crc = incoming;
      p_Keadaan = STATE_END;
    break;
    case STATE_END:
      p_Keadaan = STATE_START;
      if (incoming == FRAME_END_BYTE) {
        uint8_t calculated_crc = calculateCrc8(p_Crc_Penyangga, (size_t)p_Diharapkan_Panjang + 1);
        if (calculated_crc == p_Diterima_Crc) {
          msg->length = p_Diharapkan_Panjang;
          return true;
        }
        LOG_WRN("CRC mismatch");
      } else if (incoming == FRAME_START_BYTE) {
        // Akhir byte buruk, tapi byte ini dapat mulai bingkai berikutnya: resync di atasnya
        p_Keadaan = STATE_LEN;
      }
    break;
  }
  return false;
}

// --------------------------------------------------------------------
// TX
// --------------------------------------------------------------------
static void uartTxTask(void *pvParameters) {
  tx_payload_t OutgoingPacket;
  while (1) {
    if (xQueueReceive(tx_Paket_Antrean, &OutgoingPacket, portMAX_DELAY) == pdTRUE)
      writeFrame(OutgoingPacket.data, OutgoingPacket.length);
  }
}

// --------------------------------------------------------------------
// Heartbeat
// --------------------------------------------------------------------

// Hanya dipanggil oleh uartRxTask() sehingga status sinyal berkala tidak perlu dikunci.
// Klien: mengirim ping setiap HB_INTERVAL_MS.
// Kedua peran: update status link dan transisi log.
static void heartbeatTick() {
  uint32_t sekarang = millis();

  if (sekarang - hbTerkirimMs >= HB_INTERVAL_MS) {
    hbTerkirimMs = sekarang;
    uint8_t ping[2] = { HB_PING, ++hbUrutan };
    writeFrame(ping, sizeof(ping));
  }

  bool up = (sekarang - terakhirRxMs.load(std::memory_order_relaxed)) < HB_TIMEOUT_MS;
  bool tautanTersambungSekarang = linkUp.load(std::memory_order_relaxed);
  if (up != tautanTersambungSekarang) {
    linkUp.store(up, std::memory_order_relaxed);
    if (up) LOG_INF("UART link UP (rtt %lu ms)", (unsigned long)hbRttMs);
    else LOG_WRN("UART link DOWN: no frames for %d ms", HB_TIMEOUT_MS);
  }
}

// Benar jika bingkai yang valid diterima dalam HB_TIMEOUT_MS (klien dan ekstra)
bool uartLinkUp(void) {
  return linkUp.load(std::memory_order_relaxed);
}

// --------------------------------------------------------------------
// RX
// --------------------------------------------------------------------

// Membaca semuanya yang saat ini disangga dalam driver dan menjalankannya melalui parser.
// Drain dengan panjang buffer (bukan event.size) terus sinkronisasi walaupun driver
// turun sebelumnya peristiwa UART_DATA. Mengembalikan jumlah byte yang dikonsumsi.
static size_t drainRxBuffer(rx_msg_t *msg) {
  static uint8_t rx_Potongan[BUF_SIZE];  // static: menjaga dari stack tugas
  size_t total = 0;
  while (1) {
    size_t buffered = 0;
    if (uart_get_buffered_data_len(uartId, &buffered) != ESP_OK || buffered == 0) break;
    if (buffered > sizeof(rx_Potongan)) buffered = sizeof(rx_Potongan);

    int n = uart_read_bytes(uartId, rx_Potongan, (uint32_t)buffered, 0);  // data sudah ada
    if (n <= 0) break;
    total += (size_t)n;

    for (int i = 0; i < n; i++) {
      if (parserFeed(rx_Potongan[i], msg)) {
        terakhirRxMs.store(millis(), std::memory_order_relaxed);  // bingkai yang valid adalah bukti kehidupan
        if (msg->length == 2 && msg->data[0] == HB_PING) {
          // echo nomor urutan kembali
          uint8_t pong[2] = { HB_PONG, msg->data[1] };
          writeFrame(pong, sizeof(pong));
        } else if (msg->length == 2 && msg->data[0] == HB_PONG) {
          // pong untuk ping terakhir memberikan waktu pulang-pergi
          if (msg->data[1] == hbUrutan) hbRttMs = terakhirRxMs.load(std::memory_order_relaxed) - hbTerkirimMs;
        } else {
          LOG_VRB("Valid packet received! Length: %u", (unsigned)msg->length);
          xQueueOverwrite(rx_Pesan_Antrean, msg);  // latest wins; consumer gets data + length
        }
      }
    }
  }
  return total;
}

static void uartRxTask(void *pvParameters) {
  uart_event_t peristiwa;
  rx_msg_t msg;
  memset(&msg, 0, sizeof(msg));
  parserReset();

  // mulai dengan link bawah, ping pertama keluar segera
  terakhirRxMs.store(millis() - HB_TIMEOUT_MS, std::memory_order_relaxed);
  hbTerkirimMs = millis() - HB_INTERVAL_MS;
  while (1) {
    if (xQueueReceive(uart_Peristiwa_Antrean, (void *)&peristiwa, pdMS_TO_TICKS(RX_IDLE_TIMEOUT_MS)) == pdTRUE) {
      switch (peristiwa.type) {
        case UART_DATA:
          drainRxBuffer(&msg);
        break;
        case UART_FIFO_OVF:
        case UART_BUFFER_FULL:
          LOG_WRN("RX overflow (type %d), resyncing", (int)peristiwa.type);
          uart_flush_input(uartId);
          xQueueReset(uart_Peristiwa_Antrean);
          parserReset();
        break;
        case UART_FRAME_ERR:
        case UART_PARITY_ERR:
        case UART_BREAK:
          LOG_VRB("RX line error (type %d), resyncing", (int)peristiwa.type);
          uart_flush_input(uartId);
          xQueueReset(uart_Peristiwa_Antrean);
          parserReset();
        break;
        default:
        break;
      }
    } else {
      // Saat waktu tunggu habis, baca bita yang peristiwa UART_DATA-nya terlewat.
      // Garisnya benar-benar diam dan kita berada di pertengahan rangka, meninggalkan sebagian bingkai.
      if (drainRxBuffer(&msg) == 0 && !parserIsIdle()) {
        LOG_WRN("RX idle mid-frame, parser reset");
        parserReset();
      }
    }
#ifdef AUXILIARY
  heartbeatTick();  // juga berjalan selama lalu lintas
#endif
  }
}

// ====================================================================
// TASK CONTSUMER: blok sampai muatan yang valid diterbitkan, selalu melihat yang terbaru
// ====================================================================

static void payloadConsumerTask(void *pvParameters) {
  // panggilan app spesifik penangan ke proses permintaan dan menyediakan respon
  rx_msg_t local;
  while (1) {
    if (xQueueReceive(rx_Pesan_Antrean, &local, portMAX_DELAY) == pdTRUE) {
#ifdef AUXILIARY
    // proses divais tambahan permintaan dan respon bila diperlukan
      auxProcess(local.data, local.length);
#else
      // perangkat klien memproses respon apapun dari tambahan
      auxResponse(local.data, local.length);
#endif
    }
  }
}

// ====================================================================
// API Publik
// ====================================================================
void prepUart(void) {
  // setup uart jika Auxiliary sedang digunakan
  if (gunakanUart) {
    if (uartTxdPin && uartRxdPin) {
      LOG_INF("Prepare UART on pins Tx %d, Rx %d", uartTxdPin, uartRxdPin);

      uart_config_t uart_Konfigurasi = {};
      uart_Konfigurasi.baud_rate = UART_BAUD_RATE;
      uart_Konfigurasi.data_bits = UART_DATA_8_BITS;
      uart_Konfigurasi.parity = UART_PARITY_DISABLE;
      uart_Konfigurasi.stop_bits = UART_STOP_BITS_1;
      uart_Konfigurasi.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
      uart_Konfigurasi.source_clk = UART_SCLK_DEFAULT;

      // memasang penggerak dan menata pin
#if CONFIG_IDF_TARGET_ESP32C3 || CONFIG_IDF_TARGET_ESP32S2
      uartId = UART_NUM_1;
#else // ESP32 dan ESP32S3. Pin bawaan UART_NUM_1 pada ESP32 bertabrakan dengan memori flash.
      uartId = UART_NUM_2;
#endif

      // Tanpa penyangga TX, uart_write_bytes() menunggu data masuk FIFO perangkat keras
      esp_err_t hasilOperasi = uart_driver_install(uartId, BUF_SIZE, 0, 20, &uart_Peristiwa_Antrean, 0);
      if (hasilOperasi == ESP_OK) hasilOperasi = uart_param_config(uartId, &uart_Konfigurasi);
      if (hasilOperasi == ESP_OK) hasilOperasi = uart_set_pin(uartId, uartTxdPin, uartRxdPin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
      // Buat semua antrian dan bisukan sebelum tugas apapun yang menggunakannya dimulai
      tx_Paket_Antrean = xQueueCreate(1, sizeof(tx_payload_t));
      CHECK_ALLOC(tx_Paket_Antrean);
      rx_Pesan_Antrean = xQueueCreate(1, sizeof(rx_msg_t));
      CHECK_ALLOC(rx_Pesan_Antrean);
      uartTxMutex = xSemaphoreCreateMutex();
      CHECK_ALLOC(uartTxMutex);

      // Ukuran stack berada dalam byte pada ESP-IDF. 
      // Tugas penerima juga menangani sinyal berkala dan writeFrame() sehingga perlu ruang tambahan
      BaseType_t ok;
      ok = xTaskCreate(uartRxTask, "uartRx", 2560, NULL, 5, NULL);
      ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
      ok = xTaskCreate(uartTxTask, "uartTx", 2048, NULL, 5,  NULL);
      ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
      ok = xTaskCreate(payloadConsumerTask, "msgConsumer", 2048, NULL, 5,  NULL);
      ESP_ERROR_CHECK(ok == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
    } else LOG_WRN("At least one uart pin not defined");
  }
}

// Antrikan muatan untuk transmisi. Mengembalikan kesalahan pada argumen buruk atau jika tidak diinisialisasi.
// CATATAN: Antrian TX memiliki kedalaman 1 dan menggunakan overwrite, sehingga muatan yang lebih tua tidak dikirim adalah
// diganti dengan data lebih baru. Ini sesuai untuk status dan telemetri. Jika semua perintah harus
// diterima, perbesar antrean dan kembalikan hasil xQueueSend().
// Muatan byte pertama tidak boleh HB_PING atau HB/PONG (dilayani untuk detak jantung).
bool uartTxPayload(const uint8_t *payload, uint8_t length) {
  if (payload == NULL || length == 0 || length > PAYLOAD_MAX_LEN || tx_Paket_Antrean == NULL) return false;
  tx_payload_t butir;
  butir.length = length;
  memcpy(butir.data, payload, length);
  xQueueOverwrite(tx_Paket_Antrean, &butir);
  return true;
}

#endif // INCLUDE_UART
