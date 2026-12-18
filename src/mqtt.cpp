
// Dikontribusikan oleh gemi254 dan genhand

#include "appGlobals.h"

#if (INCLUDE_HASIO && !INCLUDE_MQTT)
#error "Need INCLUDE_MQTT true"
#endif

#if INCLUDE_MQTT
#ifndef CONFIG_MQTT_PROTOCOL_311
#define CONFIG_MQTT_PROTOCOL_311 1
#endif
#include "mqtt_client.h" 

#if (INCLUDE_HASIO)
#define HASIO_AVAILABILITY "homeassistant/status"
void sendMqttHasDiscovery();
void sendMqttHasState();
#endif 
char mqtt_Perantara[MAX_HOST_LEN] = "";         //Mqtt server IP untuk tersambung.  
char mqtt_port[5] = "";                      //Port server Mqtt untuk tersambung.  
char mqtt_Pengguna[MAX_HOST_LEN] = "";           //Nama pengguna server Mqtt.  
char mqtt_Pengguna_Sandi[MAX_PWD_LEN] = "";       //Sandi server Mqtt.  
char mqtt_Topik_Awalan[FILE_NAME_LEN / 2] = "";  //Topik server Mqtt untuk mempublikasikan muatan.  
char citra_Topik[FILE_NAME_LEN] = "";  //Topik server Mqtt untuk mempublikasikan muatan gambar.

#define MQTT_LWT_QOS 2
#define MQTT_LWT_RETAIN 1
#define MQTT_RETAIN 0
#define MQTT_QOS 1

bool mqtt_Aktif = false;         //Diaktifkan
bool berjalanMqtt = false;         //Apakah tugas mqtt berjalan
bool terhubungMqtt = false;       //Apakah terhubung ke broker?
esp_mqtt_client_handle_t mqtt_Klien = nullptr;
TaskHandle_t mqttTugasPegangan = NULL;
static char jarakJauhKueri[FILE_NAME_LEN * 2] = "";
static char lwt_Topik[FILE_NAME_LEN];
static char perintah_Topik[FILE_NAME_LEN];
static int mqttTugasTunda = 0;
static char mqttTerbitkanTopik[FILE_NAME_LEN] = "";

void mqtt_client_publish(const char* topic, const char* payload){
  if (!mqtt_Klien || !terhubungMqtt) return;
  int id = esp_mqtt_client_publish(mqtt_Klien, topic, payload, strlen(payload), MQTT_QOS, MQTT_RETAIN);
  LOG_VRB("Mqtt pub, topic:%s, ID:%d, length:%i", topic, id, strlen(payload));
  LOG_VRB("Mqtt pub, payload:%s", payload);
}

void mqttPublish(const char* payload) {
  if (!strlen(mqtt_Topik_Awalan)) return; //Dihubungi sebelum konfigurasi dimuat?
  if (!strlen(mqttTerbitkanTopik)) snprintf(mqttTerbitkanTopik, FILE_NAME_LEN, "%ssensor/%s/state", mqtt_Topik_Awalan, namaHost);
  mqtt_client_publish(mqttTerbitkanTopik, payload);
}

void mqttPublishPath(const char* akhiran, const char* payload, const char *device) {
  char topic[2 * FILE_NAME_LEN];
  if (!mqtt_Topik_Awalan[0]) return;
  snprintf(topic, 2 * FILE_NAME_LEN, "%s%s/%s/%s", mqtt_Topik_Awalan, device, namaHost, akhiran);
  mqtt_client_publish(topic, payload);
}

static void mqtt_connected_handler(void *penangan_DaftarArgumen, esp_event_base_t base, int32_t peristiwa_Id, void *peristiwa_Data) {
  LOG_INF("Mqtt connected");
  esp_mqtt_client_publish(mqtt_Klien, lwt_Topik, "online", 0, MQTT_LWT_QOS, MQTT_LWT_RETAIN);
  terhubungMqtt = true;
  int id = esp_mqtt_client_subscribe(mqtt_Klien, perintah_Topik, 1);
  if (id == -1){
    LOG_WRN("Mqtt failed to subscribe: %s", perintah_Topik );
    stopMqttClient();
    return;
  }
  else LOG_VRB("Mqtt subscribed: %s", perintah_Topik );

#if (INCLUDE_HASIO)
  sendMqttHasDiscovery();
  vTaskDelay(pdMS_TO_TICKS(1000));
  sendMqttHasState();
  id = esp_mqtt_client_subscribe(mqtt_Klien, HASIO_AVAILABILITY, 1);
  if (id == -1){
    LOG_WRN("Mqtt failed to subscribe: %s", HASIO_AVAILABILITY );
  } else LOG_VRB("Mqtt subscribed: %s", HASIO_AVAILABILITY );
#endif 
}

static void mqtt_disconnected_handler(void *penangan_DaftarArgumen, esp_event_base_t base, int32_t peristiwa_Id, void *peristiwa_Data) {
  LOG_INF("Mqtt disconnect");
  terhubungMqtt = false;
  //xTaskNotifyGive(mqttTaskHandle); //Unblock task    
}

static void mqtt_data_handler(void *penangan_DaftarArgumen, esp_event_base_t base, int32_t peristiwa_Id, void *peristiwa_Data) {
  esp_mqtt_event_handle_t peristiwa = (esp_mqtt_event_handle_t)peristiwa_Data;
  LOG_VRB("Mqtt topic=%.*s ", peristiwa->topic_len, peristiwa->topic);
  LOG_VRB("Mqtt data=%.*s ", peristiwa->data_len, peristiwa->data);
#if INCLUDE_HASIO
  if(strncmp(peristiwa->topic, HASIO_AVAILABILITY, peristiwa->topic_len) == 0){
    sendMqttHasDiscovery();
    vTaskDelay(pdMS_TO_TICKS(1000));
    sendMqttHasState();
    return; 
  }
#endif
  if(strncmp(peristiwa->topic, perintah_Topik, peristiwa->topic_len) == 0){
    if (!jarakJauhKueri[0]) sprintf(jarakJauhKueri, "%.*s", peristiwa->data_len, (char*)peristiwa->data);            
    terhubungMqtt = true;
    LOG_VRB("Resuming mqtt thread..");
    xTaskNotifyGive(mqttTugasPegangan);
  }
}

static void mqtt_error_handler(void *penangan_DaftarArgumen, esp_event_base_t base, int32_t peristiwa_Id, void *peristiwa_Data) {
  LOG_VRB("Event base=%s, event_id=%ld", base, peristiwa_Id);
  esp_mqtt_event_handle_t peristiwa = (esp_mqtt_event_handle_t)peristiwa_Data;
  LOG_VRB("Mqtt event error %i", peristiwa->msg_id);    
  if (peristiwa->error_handle->error_type == MQTT_ERROR_TYPE_TCP_TRANSPORT) {
    // log_error_if_nonzero("reported from esp-tls", event->error_handle->esp_tls_last_esp_err);
    // log_error_if_nonzero("reported from tls stack", event->error_handle->esp_tls_stack_err);
    // log_error_if_nonzero("captured as transport's socket errno", event->error_handle->esp_transport_sock_errno);
    LOG_WRN("Last err string (%s)", strerror(peristiwa->error_handle->esp_transport_sock_errno));
    terhubungMqtt = false;
  }
}
void sendMqttImage(){
  if (!mqtt_Topik_Awalan[0]) return;
  if (waitForFrame()) {
     const char* picTampungan = (const char*)(alertBuffer);
     int id = esp_mqtt_client_publish(mqtt_Klien, citra_Topik, picTampungan, peringatanPenyanggaUkuranData, MQTT_QOS, 0);
     LOG_VRB("Sent pic, size: %u", peringatanPenyanggaUkuranData);
  }
}

void checkForRemoteQuery() {
  //Execute remote query i.e. dbgVerbose=1;framesize=7;fps=1
  if (jarakJauhKueri[0]) {
    char* kueri = strtok(jarakJauhKueri, ";");
    while (kueri != NULL) {
      char* value = strchr(kueri, '=');
      if (value != NULL) {
        *value = 0; // bagi jarakJauhKueri ke 2 string, pertama adalah nama kunci
        value++; // kedua adalah nilai
        LOG_VRB("Mqtt exec q: %s v: %s", kueri, value);
        //Penanganan ekstra           
        if (!strcmp(kueri, "clockUTC")) { //Set waktu dari jam peramban
            
        } else {  
#ifdef ISCAM
#ifndef AUXILIARY
          //Blokir tugas lain dari mengakses kamera
          if (!strcmp(kueri, "fps")) setFPS(atoi(value));
          else if (!strcmp(kueri, "framesize"))  setFPSlookup(fsizePenunjuk);
#endif
#endif
          updateStatus(kueri, value);
        }          
      } else { //Tidak ada perintah params
        LOG_VRB("Execute cmd: %s", kueri);
        if (!strcmp(kueri, "reset")) { //Reboot
            doRestart("Mqtt remote restart");  
        }else if (!strcmp(kueri, "status")) {
          buildJsonString(false);
          mqttPublishPath("status", tampunganJson);
        } else if (!strcmp(kueri, "status?q")) {
          buildJsonString(true);
          mqttPublishPath("status", tampunganJson);
#if (INCLUDE_HASIO)          
        } else if (!strcmp(kueri, "still")) {
           sendMqttImage();
           sendMqttHasState();
        } else if (!strcmp(kueri, "state")) {
          sendMqttHasState();          
        } else if (!strcmp(kueri, "disc")) {
          sendMqttHasDiscovery();
          vTaskDelay(pdMS_TO_TICKS(1000));
          sendMqttHasState();          
#endif          
        }
      }
      kueri = strtok(NULL, ";");
    }
    jarakJauhKueri[0] = '\0';
  }  
}

static void mqttTask(void* parameter) { 
  LOG_VRB("Mqtt task start"); 
  while (mqtt_Aktif) {
    //LOG_VRB("Waiting for signal..");
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    //LOG_VRB("Wake..");
    if (terhubungMqtt) {
      //Periksa apakah server mengirim perintah remote
      checkForRemoteQuery();
      if (mqttTugasTunda > 0) vTaskDelay(pdMS_TO_TICKS(mqttTugasTunda));
    } else { //Disconnected      
      LOG_WRN("Disconnected, wait..");
      vTaskDelay(pdMS_TO_TICKS(2000));
    }
  }
  berjalanMqtt = false;
  LOG_VRB("Mqtt Task exiting..");  
  mqttTugasPegangan = NULL;
  vTaskDelete(NULL);
}

void stopMqttClient() {
  if (mqtt_Klien == nullptr) return;
  if (terhubungMqtt){
    esp_mqtt_client_publish(mqtt_Klien, lwt_Topik, "offline", 0, MQTT_LWT_QOS, MQTT_LWT_RETAIN);
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_mqtt_client_stop(mqtt_Klien));
  ESP_ERROR_CHECK_WITHOUT_ABORT(esp_mqtt_client_destroy(mqtt_Klien));    
  LOG_VRB("Checking mqtt task");
  if ( mqttTugasPegangan != NULL ) {
    LOG_VRB("Unlock task..");
    xTaskNotifyGive(mqttTugasPegangan); //Buka blokir tugas
    vTaskDelay(pdMS_TO_TICKS(1500));
    LOG_VRB("Deleted task..?");
  }
  LOG_VRB("Exiting..");
  terhubungMqtt = false;
  mqtt_Klien = nullptr;
}

void startMqttClient(void){  
  if (!mqtt_Aktif) {
    LOG_VRB("MQTT not active..");
    return;
  }
  
  if (terhubungMqtt) {
    LOG_VRB("MQTT already running, exiting");
    return;
  }

  if (mqtt_Klien != nullptr) {
    // Klien sudah ada (misalnya masih berhubungan kembali setelah memutuskan sambungan)
    // esp-mqtt retris internal secara baku
    LOG_VRB("MQTT client already exists, letting it reconnect");
    return;
  }
    
  if (!netIsConnected()) {
    terhubungMqtt = false;
    LOG_VRB("Network disconnected.. Retry mqtt on connect");
    return;
  }
  
  char mqtt_uri[FILE_NAME_LEN];
  sprintf(mqtt_uri, "mqtt://%s:%s", mqtt_Perantara, mqtt_port);
  snprintf(lwt_Topik, FILE_NAME_LEN, "%ssensor/%s/lwt", mqtt_Topik_Awalan, namaHost);
  snprintf(perintah_Topik, FILE_NAME_LEN, "%ssensor/%s/cmd", mqtt_Topik_Awalan, namaHost);
  snprintf(citra_Topik, FILE_NAME_LEN, "%ssensor/%s/still", mqtt_Topik_Awalan, namaHost);

  esp_mqtt_client_config_t mqtt_Setelan = {
    .broker = {
      .address = { .uri = mqtt_uri },
    },
    .credentials = {
      .username = mqtt_Pengguna,
      .client_id = namaHost,
      .authentication = { .password = mqtt_Pengguna_Sandi },
    },
    .session = {
      .last_will = {
        .topic = lwt_Topik,
        .msg = "offline",
        .qos = MQTT_LWT_QOS,
        .retain = MQTT_LWT_RETAIN,
      },
    },
  };

  mqtt_Klien = esp_mqtt_client_init(&mqtt_Setelan);
  LOG_INF("Mqtt connect to %s...", mqtt_uri);
  //LOG_INF("Mqtt connect pass: %s...", mqtt_user_Pass);
  if (mqtt_Klien != NULL) {
    if ( mqttTugasPegangan == NULL ) {
      ESP_ERROR_CHECK_WITHOUT_ABORT(esp_mqtt_client_register_event(mqtt_Klien, esp_mqtt_event_id_t::MQTT_EVENT_CONNECTED, mqtt_connected_handler, NULL));
      ESP_ERROR_CHECK_WITHOUT_ABORT(esp_mqtt_client_register_event(mqtt_Klien, esp_mqtt_event_id_t::MQTT_EVENT_DISCONNECTED, mqtt_disconnected_handler, NULL));
      ESP_ERROR_CHECK_WITHOUT_ABORT(esp_mqtt_client_register_event(mqtt_Klien, esp_mqtt_event_id_t::MQTT_EVENT_DATA, mqtt_data_handler, mqtt_Klien));
      ESP_ERROR_CHECK_WITHOUT_ABORT(esp_mqtt_client_register_event(mqtt_Klien, esp_mqtt_event_id_t::MQTT_EVENT_ERROR, mqtt_error_handler, mqtt_Klien));
    } else {
      vTaskDelete(mqttTugasPegangan);
      mqttTugasPegangan = NULL;
    }
    if (ESP_ERROR_CHECK_WITHOUT_ABORT(esp_mqtt_client_start(mqtt_Klien)) != ESP_OK) {
      LOG_WRN("Mqtt start failed");
    } else {
      LOG_VRB("Mqtt started");        
      // Buat sebuah tugas mqtt
      BaseType_t xReturned = xTaskCreateWithCaps(&mqttTask, "mqttTask", MQTT_STACK_SIZE, NULL, MQTT_PRI, &mqttTugasPegangan, STACK_MEM);
      LOG_INF("Created mqtt task: %u", xReturned );
      berjalanMqtt = true;
    }
  }
}

#if (INCLUDE_HASIO)
void sendHasEntities (const char *name, const char *displayNama, const char *units = "",
                      const char *icon = "", const char *category = "", const char *topic = "",
                      const char *muatan_Aktif = "",const char* muatan_Off = ""){
  char* p = tampunganJson;
  *p++ = '{';
  p += sprintf(p, "\"name\":\"%s\",", displayNama);
  p += sprintf(p, "\"uniq_id\":\"%s_%012llX\",", name, ESP.getEfuseMac() );
  //p += sprintf(p, "\"obj_id\":\"%s %s\",", hostName, name);
  if(strlen(units)>0)
    p += sprintf(p, "\"unit_of_meas\":\"%s\",", units);
  if(strlen(icon)>0)
    p += sprintf(p, "\"ic\":\"%s\",", icon);
  
  if(strcmp(category, "camera") == 0 ){
    p += sprintf(p, "\"t\":\"%ssensor/%s/%s\",", mqtt_Topik_Awalan, namaHost, topic);
  
  }else{
    if(strlen(category)>0){  
      p += sprintf(p, "\"ent_cat\":\"%s\",", category);  
    }
    if(strlen(topic))
      p += sprintf(p, "\"stat_t\":\"%ssensor/%s/%s\",", mqtt_Topik_Awalan, namaHost, topic);  
    else
      p += sprintf(p, "\"stat_t\":\"%ssensor/%s/%s\",", mqtt_Topik_Awalan, namaHost, name);  
  
    if(strlen(muatan_Aktif) && strlen(muatan_Off) ){  
      p += sprintf(p, "\"pl_on\":\"%s\",", muatan_Aktif);
      p += sprintf(p, "\"pl_off\":\"%s\",", muatan_Off);
      p += sprintf(p, "\"cmd_t\":\"%ssensor/%s/%s\",", mqtt_Topik_Awalan, namaHost, "cmd");  
    }else if(strlen(muatan_Aktif) && !strlen(muatan_Off) ){
      p += sprintf(p, "\"pl_prs\":\"%s\",", muatan_Aktif);
      p += sprintf(p, "\"cmd_t\":\"%ssensor/%s/%s\",", mqtt_Topik_Awalan, namaHost, "cmd");  
    }
  }
  
  if(strcmp(category, "diagnostic") != 0 && strlen(muatan_Aktif) == 0){
    p += sprintf(p, "\"avty_t\":\"%ssensor/%s/%s\",", mqtt_Topik_Awalan, namaHost, "lwt");    
    p += sprintf(p, "\"pl_avail\":\"%s\",", "online");
    p += sprintf(p, "\"pl_not_avail\":\"%s\",", "offline");
  }
  p += sprintf(p, "\"device\":");
    *p++ = '{';
      p += sprintf(p, "\"name\":\"%s\",", namaHost);
      p += sprintf(p, "\"ids\":[\"%s-%s\"],", namaHost, ESP.getChipModel());
      p += sprintf(p, "\"sw\":\"%s\",", APP_VER);
      p += sprintf(p, "\"cns\":[[ \"mac\",\"%s\"]],", netMacAddress());
      p += sprintf(p, "\"mdl\":\"%s-%i\",", ESP.getChipModel(), ESP.getChipRevision());
      p += sprintf(p, "\"cu\":\"http://%s/\",", formatIPstr());
      p += sprintf(p, "\"mf\":\"%s\"", "esp32cam");
    *p++ = '}';
  *p++ = '}';
  *p = 0;

  char akhiran[FILE_NAME_LEN] = "";  
  sprintf(akhiran, "%s/config", name);
  if(strlen(muatan_Aktif) && strlen(muatan_Off) )
    mqttPublishPath(akhiran, tampunganJson, "switch");
  else if(strlen(muatan_Aktif) && !strlen(muatan_Off))
    mqttPublishPath(akhiran, tampunganJson, "button");
  else if(strcmp(category, "camera") == 0 )
    mqttPublishPath("config", tampunganJson, "camera");
  else
    mqttPublishPath(akhiran, tampunganJson);

}

void sendMqttHasDiscovery(){
  //Sensor Assistant Rumah
  sendHasEntities ("motion", "Motion", "", "mdi:motion-sensor");
  sendHasEntities ("record", "Record","", "mdi:video-check");
  //Diagnostik Assistant Rumah 
  sendHasEntities ("clock", "Camera clock", "", "mdi:clock-outline", "diagnostic", "clock");
  sendHasEntities ("up_time", "Up time", "", "mdi:clock", "diagnostic", "up_time");
  sendHasEntities ("atemp", "Camera temperature", "C", "mdi:coolant-temperature", "diagnostic", "atemp");
  sendHasEntities ("wifi_rssi", "Signal Strength", "dBm", "mdi:wifi", "diagnostic", "wifi_rssi");
  sendHasEntities ("wifi_ip", "Wifi IP", "", "mdi:wifi", "diagnostic", "wifi_ip");
  sendHasEntities ("free_heap",  "Free Heap", "", "mdi:memory", "diagnostic", "free_heap");
  sendHasEntities ("free_psram", "Free PSRAM", "", "mdi:memory", "diagnostic", "free_psram");
  sendHasEntities ("free_bytes", "Free SD", "", "mdi:memory", "diagnostic", "free_bytes");
  //Tombol Assistant Rumah
  sendHasEntities ("led", "Camera led", "", "mdi:led-on", "", "", "lampLevel=15","lampLevel=0");
  sendHasEntities ("forceRecord", "Start Record", "", "mdi:video-check", "", "", "forceRecord=1","forceRecord=0");
  //Tombol Config Assistant Rumah
  sendHasEntities ("still", "Get Picture", "", "mdi:list-status", "config", "", "still");
  sendHasEntities ("state", "Get diagnostics", "", "mdi:list-status", "config", "", "state");
  sendHasEntities ("restart", "Restart device", "", "mdi:restart", "config", "", "reset");
  //Kamera Assistant Rumah
  sendHasEntities (namaHost, "cam", "", "mdi:video", "camera", "still");
  mqttPublishPath("cmd", "still");
  if (sedangMerekam.load(std::memory_order_relaxed)) mqttPublishPath("record", "on");
  else mqttPublishPath("record", "off");
  mqttPublishPath("motion", "off"); 
}
void sendMqttHasState(){
  char* p = tampunganJson;
  char waktuTampungan[20];
  time_t epokKini = getEpoch();
  strftime(waktuTampungan, 20, "%Y-%m-%d %H:%M:%S", localtime(&epokKini));
  mqttPublishPath("clock", waktuTampungan);
  formatElapsedTime(waktuTampungan, millis());
  mqttPublishPath("up_time", waktuTampungan);
  float aSementara = readTemperature(true);
  if (aSementara > -127.0f){    
    sprintf(p, "%0.1f", aSementara);
    mqttPublishPath("atemp", p);
  }
  sprintf(p, "%i", netRSSI());
  mqttPublishPath("wifi_rssi", p);
  sprintf(p, "%s", formatIPstr());
  mqttPublishPath("wifi_ip", p);
  sprintf(p, "%s", fmtSize(ESP.getFreeHeap()) );
  mqttPublishPath("free_heap", p);
  sprintf(p, "%s", fmtSize(ESP.getFreePsram()) );
  mqttPublishPath("free_psram", p);
  sprintf(p, "%s", fmtSize(STORAGE.totalBytes() - STORAGE.usedBytes()) );
  mqttPublishPath("free_bytes", p);
}
#endif // INCLUDE_HASIO
#endif // INCLUDE_MQTT
