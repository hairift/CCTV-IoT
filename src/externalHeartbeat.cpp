
// Disumbangkan oleh alojzjakob

#include "appGlobals.h"

#if INCLUDE_EXTHB

// Detak Jantung Eksternal
char eksternal_Detak_Domain[MAX_HOST_LEN] = "";  //Domain detak jantung eksternal/IP  
char eksternal_Detak_Uri[64] = "";     //Eksternal Heartbeat uri (mis. /mysp32-cam-hub/index.php)
int eksternal_Detak_Port;              //Server detak jantung eksternal akan terhubung.  
char eksternal_Detak_Token[EXTHB_LEN] = "";   //Nama pengguna server Heartbeat eksternal.  

bool eksternal_Detak_Aktif = false;

void sendExternalHeartbeat() {
  
  // eksternal_heartbeat_active~0~2~C~Eternal Heartbeat Server diaktifkan
  // eksternal_heartbeat_domain~~2~T~Heartbeat receiver domain atau IP (mis www.mydomain.com)
  // eksternal_Detak_Uri~~2~T~Heartbeat receiver URI (mis. /exp32cam-hub/index.php)
  // eksternal_heartbeat_port~443~2~N~Heartbeat receiver port
  // eksternal_Detak_Token~~2~T~Heartbeat receiver auth token
  
  // POST ke alamat detak jantung eksternal
  char uri[64 + 10 + EXTHB_LEN] = "";
  strcpy(uri, eksternal_Detak_Uri);
  strcat(uri, "?token=");
  strcat(uri, eksternal_Detak_Token);
  
  NetworkClientSecure hclient;
  
  buildJsonString(false);

  if (remoteServerConnect(hclient, eksternal_Detak_Domain, eksternal_Detak_Port, "", EXTERNALHB)) {
    HTTPClient https;
    int httpKode = HTTP_CODE_NOT_FOUND;
    if (https.begin(hclient, eksternal_Detak_Domain, eksternal_Detak_Port, uri)) {

      https.addHeader("Content-Type", "application/json");
      
      httpKode = https.POST(tampunganJson);
      //httpCode = https.GET();
      if (httpKode == HTTP_CODE_OK) {
        LOG_INF("External Heartbeat sent to: %s%s", eksternal_Detak_Domain, uri);
      } else LOG_WRN("External Heartbeat request failed, error: %s", https.errorToString(httpKode).c_str());
      https.end();     
    }
    remoteServerClose(hclient);
  }
}

#endif
