
// Bantuan pemasangan awal aplikasi
// Versi awal oleh gemi254
// 
// s60sc 2023, 2026

#include "appGlobals.h"

#if INCLUDE_CERTS

 /*
 Untuk HTTPS gunakan IP tetap. Siapkan pasangan kunci dan sertifikat.
 Contoh untuk Command Prompt di Windows
   set APP_IP="192.168.1.135"

 Buat kunci privat dan sertifikat publik server:
   openssl req -nodes -x509 -sha256 -newkey rsa:2048 -subj "/CN=%APP_IP%" -addext "subjectAltName=IP:%APP_IP%" -extensions v3_ca -keyout prvtkey.pem -out servercert.pem -days 3660


 Unggah servercert.pem dan prvtkey.pem melalui OTA. Aktifkan HTTPS pada
 pengaturan akses. Keduanya harus tersedia. Sertifikat yang ditandatangani
 sendiri memerlukan verifikasi manual pada perangkat pengguna.
 */
#ifndef CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC
#define CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC 1
#endif

/************************************************************************************************************/

#define PRVTKEY DATA_DIR "/prvtkey" ".pem"
#define SERVERCERT DATA_DIR "/servercert" ".pem"

char* certsPeladen[2]; // kunci privat, kunci server
#define NUM_CERTS 2

void loadCerts() {
  if (gunakanHttps) {
    const char* sertifikatDaftarBerkas[NUM_CERTS] = {PRVTKEY, SERVERCERT};
    for (int i = 0; i < NUM_CERTS; i++) {
      File file;
      if (STORAGE.exists(sertifikatDaftarBerkas[i])) {
        file = STORAGE.open(sertifikatDaftarBerkas[i], FILE_READ);
        if (!file || !file.size()) {
          LOG_WRN("Failed to load file %s", sertifikatDaftarBerkas[i]);
          gunakanHttps = false;
        } else {
          // memuat isi
          certsPeladen[i] = psramFound() ? (char*)ps_malloc(file.size() + 1) : (char*)malloc(file.size() + 1); 
          size_t masukBita = file.read((uint8_t*)certsPeladen[i], file.size());
          if (masukBita != file.size()) {
            LOG_WRN("File %s not correctly loaded", sertifikatDaftarBerkas[i]);
            gunakanHttps = false;
          }
        }
        file.close();
      } else {
        LOG_WRN("File %s not found", sertifikatDaftarBerkas[i]);
        gunakanHttps = false;
      }
    }
    if (!gunakanHttps) LOG_WRN("HTTPS not available as server keys not loaded, using HTTP");
  }
}

#endif

/*****************************************************************/

TaskHandle_t periksaDataPegangan = NULL;
static bool batalkanDL = false;

static bool wgetFile(const char* jalurBerkas) {
  // unduh berkas data yang diperlukan dari repositori dan penyimpanan github
  bool hasilOperasi = false;
  if (!STORAGE.exists(jalurBerkas)) {
    // HTTPS saja - sebuah kejatuhan HTTP yang biasa membiarkan MITM menanam JavaScript web UI
    bool apakahAman = true;
    NetworkClientSecure sclient;
    NetworkClient pclient;
    if (!remoteServerConnect(sclient, GITHUB_HOST, HTTPS_PORT, SETASSIST)) return false; // gagal membuat koneksi

    char downloadURL[150];
    snprintf(downloadURL, 150, "%s%s", GITHUB_PATH, jalurBerkas);
    File f = STORAGE.open(jalurBerkas, FILE_WRITE);
    if (f) {
      HTTPClient https;
      if (apakahAman) hasilOperasi = https.begin(sclient, GITHUB_HOST, HTTPS_PORT, downloadURL);
      else hasilOperasi = https.begin(pclient, GITHUB_HOST, HTTP_PORT, downloadURL);
      if (hasilOperasi) {
        LOG_INF("Downloading %s from %s over HTTP%s", jalurBerkas, downloadURL, apakahAman ? "S" : "");
        int httpKode = https.GET();
        int ukuranDataBerkas = 0;
        if (httpKode == HTTP_CODE_OK) {
          ukuranDataBerkas = https.writeToStream(&f);
          if (ukuranDataBerkas <= 0) {
            LOG_WRN("Download failed: writeToStream - %s", https.errorToString(ukuranDataBerkas).c_str());
            httpKode = 0;
          } else LOG_INF("Downloaded %s, size %s", jalurBerkas, fmtSize(ukuranDataBerkas));       
        } else LOG_WRN("Download failed, error: %s", https.errorToString(httpKode).c_str());    
        https.end();
        f.close();
        if (httpKode == HTTP_CODE_OK) {
          if (!strcmp(jalurBerkas, CONFIG_FILE_PATH)) doRestart("Config file downloaded");
          hasilOperasi = true;
        } else {
          LOG_WRN("HTTP Get failed with code: %d", httpKode);
          STORAGE.remove(jalurBerkas);
#ifdef CONFIG_IDF_TARGET_ESP32
          // Perangkat ESP32 mungkin tidak lagi memiliki cukup memori untuk koneksi HTTPS pada aplikasi ini karena peningkatan ukuran arduino-esp32 core memory footprint footprint
          if (httpKode == 301) batalkanDL = true;
#endif
        }
      }
    } else LOG_WRN("Open failed: %s", jalurBerkas);
    apakahAman ? remoteServerClose(sclient) : remoteServerClose(pclient);
  } else hasilOperasi = true;
  return hasilOperasi;
}

static uint32_t terakhirDataBerkasTry = 0;

static void checkDataFilesTask(void* parameter) {
  // coba dan dapatkan setiap berkas remote pada gilirannya
  bool ok = wgetFile(COMMON_JS_PATH);
  delay(100);
  ok = wgetFile(INDEX_PAGE_PATH) && ok;
  delay(100);
  appDataFiles();
  if (batalkanDL) {
    snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "Insufficient memory to download /data folder files, OTA files from local folder");
    LOG_WRN("%s", awalSistemKegagalan);
  } else if (ok) doRestart("Restart after web file download");
  else {
    // Jika GitHub tidak terjangkau, teruskan operasi dan coba lagi tanpa memulai ulang perangkat.
    LOG_WRN("Web file download failed, retry in 5 min");
    terakhirDataBerkasTry = millis();
    dataDaftarBerkasDiperiksa = true; // biarkan startup dilanjutkan tanpa berkas UI web
  }
  periksaDataPegangan = NULL;
  vTaskDelete(NULL);
}

static bool checkFilePresent(const char* jalurBerkas) {
  if (STORAGE.exists(jalurBerkas)) {
    // jika berkas ada tapi kosong, hapus untuk mengijinkan dimuat ulang
    File f = STORAGE.open(jalurBerkas, FILE_READ);
    size_t fUkuranData = f.size();
    f.close();
    if (!fUkuranData) STORAGE.remove(jalurBerkas);
  }
  return STORAGE.exists(jalurBerkas);
}

void checkDataFiles() {
  // periksa apakah berkas yang diperlukan telah diunduh
  // Periksa setiap kali status diperbarui. Ulangi unduhan yang gagal setiap 5 menit.
  // juga digunakan untuk permintaan web aman eksternal lain untuk menyimpan ruang stack
#ifndef IS_ADBLOCKER
  if (aturLuarIP) getExtIP();
#endif
#ifdef ISCAM
  if (aturAmbilNokturnal) getNocturnal();
#endif
  if (dataDaftarBerkasDiperiksa && !terakhirDataBerkasTry) return;
  if (terakhirDataBerkasTry && millis() - terakhirDataBerkasTry < 5 * 60 * 1000) return;
  if (batalkanDL) dataDaftarBerkasDiperiksa = true;
  else {
    bool hasilOperasi = true;
    if (GITHUB_PATH[0]) { 
      hasilOperasi = checkFilePresent(COMMON_JS_PATH);
      if (hasilOperasi) hasilOperasi = checkFilePresent(INDEX_PAGE_PATH);
      if (!hasilOperasi) {
        if (!netIsConnected()) {
          if (jaringanMode == 0 && (WiFi.status() == WL_NO_SSID_AVAIL || WiFi.status() == WL_DISCONNECTED)) LOG_WRN("Need to connect to AP to setup router");
          else snprintf(awalSistemKegagalan, SF_LEN, STARTUP_FAIL "No internet connection to download files");
        } else if (gunakanAman && !waktuSinkron) {
          // HTTPS memerlukan jam yang tepat untuk memverifikasi sertifikat.
          // timeSyncCallback() mengulang pemeriksaan segera setelah NTP tersinkron.
          static bool told = false;
          if (!told) LOG_INF("Web files missing, download starts when the clock is set");
          told = true;
        } else if (periksaDataPegangan == NULL) {
          // terpisah sementara unduh tugas karena penggunaan memori TLS 
          LOG_INF("Download web files then restart");
          xTaskCreate(&checkDataFilesTask, "checkDataFilesTask", CHECK_STACK_SIZE, NULL, CHECK_PRI, &periksaDataPegangan);
        }
        if (awalSistemKegagalan[0]) LOG_WRN("%s", awalSistemKegagalan);
      } // unduhan tidak dibutuhkan jika GITHUB_PATH tidak didefinisikan
    }
    if (hasilOperasi) {
      dataDaftarBerkasDiperiksa = true;
      terakhirDataBerkasTry = 0; // berkas yang ada (diunduh atau diunggah dengan tangan): berhenti mencoba
    }
  }
}

const char* persiapanHalaman_Html = R"~(
<!doctype html>
<html lang="id">
<head>
<meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>Pengaturan AI-CCTV-IoT</title>
<style>
  body{background-color:#e0f7fa;font-family:Arial,sans-serif}
  .dropdown{position:relative;display:inline-block;width:calc(100%)}
  .dropdown-content{display:none;position:absolute;background-color:#fff;width:100%;box-shadow:0 8px 16px 0 rgba(0,0,0,0.2);z-index:1;overflow:hidden;white-space:nowrap}
  .dropdown-content div,.dropdown-content button{color:black;padding:12px 16px;text-decoration:none;display:flex;justify-content:space-between;align-items:center;width:100%;border:0;background:0;cursor:pointer}
  .dropdown-content div:hover,.dropdown-content button:hover{background-color:#f1f1f1}
  .network-details{display:flex;align-items:center;gap:8px}
  .signal-icon{width:16px;height:16px;background-image:url('data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAGAAAAAQCAMAAADeZIrLAAAAJFBMVEX///8AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAADHJj5lAAAAC3RSTlMAIjN3iJmqu8zd7vF8pzcAAABsSURBVHja7Y1BCsAwCASNSVo3/v+/BUEiXnIoXkoX5jAQMxTHzK9cVSnvDxwD8bFx8PhZ9q8FmghXBhqA1faxk92PsxvRc2CCCFdhQCbRkLoAQ3q/wWUBqG35ZxtVzW4Ed6LngPyBU2CobdIDQ5oPWI5nCUwAAAAASUVORK5CYII=');background-size:96px 16px;position:absolute;right:16px}
  .wpa-text{position:absolute;right:64px;font-size:.3em}
  .encryption-icon{position:absolute;right:32px;font-size:1em}
  .input{width:calc(100% - 32px);padding:12px 16px;border:1px solid #ccc;border-radius:4px;box-sizing:border-box;display:inline-block}
  .center-button{display:flex;justify-content:center}
  .styled-button{background-color:#007bff;color:white;border:0;padding:10px 20px;text-align:center;text-decoration:none;display:inline-block;font-size:16px;margin:4px 2px;cursor:pointer;border-radius:4px}
  .styled-button:hover{background-color:#0056b3}
</style>
</head>
<script>
let ssidList=[];

function fetchSSIDs(){
  const ssidSelect=document.getElementById('ST_SSID');
  ssidSelect.placeholder='Memuat...';
  const scanButton=document.getElementById('scan-button');
  if(scanButton){scanButton.textContent='Memindai...';scanButton.disabled=true;}

  fetch('/wifi').then(response=>response.json()).then(data=>{
    ssidList=data.networks;
    updateDropdown();
    ssidSelect.placeholder='Pilih jaringan Wi-Fi';
    if(scanButton){scanButton.textContent='Pindai ulang';scanButton.disabled=false;}
  }).catch(error=>{console.error('Gagal memuat SSID:',error);
  ssidSelect.placeholder='Pilih jaringan Wi-Fi';
  if(scanButton){scanButton.textContent='Pindai ulang';scanButton.disabled=false;}
  });
}

function updateDropdown(){
  const dropdownContent=document.getElementById('dropdown-content');
  dropdownContent.innerHTML='';
  let longestSSID='';
  ssidList.forEach(network=>{if(network.ssid.length>longestSSID.length){longestSSID=network.ssid;}});
  const tempElement=document.createElement('span');
  tempElement.style.visibility='hidden';
  tempElement.style.whiteSpace='nowrap';
  tempElement.textContent=longestSSID;
  document.body.appendChild(tempElement);
  const dropdownWidth=tempElement.offsetWidth+100;
  document.body.removeChild(tempElement);
  dropdownContent.style.width=`${dropdownWidth}px`;
  ssidList.forEach(network=>{
    let signalStrength;
    if(network.strength>=-65){signalStrength=4;}
    else if(network.strength>=-75){signalStrength=3;}
    else if(network.strength>=-85){signalStrength=2;}
    else if(network.strength>=-95){signalStrength=1;}
    else{signalStrength=0;}
    const div=document.createElement('div');
    const encryptionStatus=network.encryption==='Open'?'🔓':'🔒';
    // Masukkan SSID sebagai teks karena nama jaringan ditentukan pihak lain
    const name=document.createElement('span');name.textContent=network.ssid;
    const details=document.createElement('div');details.className='network-details';
    const enc=document.createElement('span');enc.className='encryption-icon';enc.textContent=encryptionStatus;
    const sig=document.createElement('span');sig.className='signal-icon';sig.style.backgroundPosition=`-${signalStrength*16}px 0`;sig.title='Kekuatan sinyal';
    details.append(enc,sig);div.append(name,details);
    div.onclick=()=>{document.getElementById('ST_SSID').value=network.ssid;dropdownContent.style.display='none';};
    dropdownContent.appendChild(div);
  });
  const scanButton=document.createElement('button');
  scanButton.id='scan-button';
  scanButton.textContent='Pindai ulang';
  scanButton.classList.add('center-button');
  scanButton.onclick=fetchSSIDs;
  dropdownContent.appendChild(scanButton);
}

function toggleDropdown(){
  const dropdownContent=document.getElementById('dropdown-content');
  dropdownContent.style.display=dropdownContent.style.display==='block'?'none':'block';
}

function hideDropdown(event){
  const dropdownContent=document.getElementById('dropdown-content');
  if(!event.target.closest('.dropdown')){dropdownContent.style.display='none';}

}

function Config(){
  if(!window.confirm('Mulai ulang perangkat untuk menerapkan pengaturan baru?'))return false;
  // Gunakan encodeURIComponent agar karakter # + % & tetap utuh
  fetch('/control?ST_SSID='+encodeURIComponent(document.getElementById('ST_SSID').value)).then(r=>{
    console.log(r);
    return fetch('/control?ST_Pass='+encodeURIComponent(document.getElementById('ST_Pass').value))}).then(r=>{console.log(r);
    return fetch('/control?save=1')}).then(r=>{console.log(r);
    return fetch('/control?reset=1')}).then(r=>{console.log(r);
  }).catch(e=>console.log(e));
  return false;
}

window.onload=fetchSSIDs;
document.addEventListener('click',hideDropdown);
</script>
<body>
<style>
html{background:#0c1116;color-scheme:dark}html body{margin:10vh auto;padding:24px;max-width:416px;background:#161e25;color:#eff6f7;font:16px/1.5 system-ui!important;border:1px solid #30404c;border-radius:16px;overflow-wrap:anywhere}
header{font-weight:700;letter-spacing:1px;color:#65e3ba}table{width:100%;border-spacing:0 10px}th{text-align:left;font-size:22px}label{display:block;color:#bdd0d6;margin-bottom:6px}
input.input{background:#0c1116;color:white;border:1px solid #41545e;width:100%;font-size:16px}
button.styled-button,input::file-selector-button{background:#65e3ba;color:#071811;font-weight:bold;padding:12px;border:0;border-radius:7px;cursor:pointer}
button.styled-button:hover{background:#a5f5da}button+button.styled-button,a button.styled-button{color:white;background:#30404c}
progress{accent-color:#65e3ba}#appLog{white-space:pre-wrap;font:13px monospace}
</style><header>AI-CCTV-IoT</header>
<br>
<center>
<table border=0>
<tr>
<th colspan=3>Sambungkan kamera ke Wi-Fi</th>
</tr>
<tr>
<td colspan=3></td>
</tr>
<tr>
<td colspan=3>
<label for=ST_SSID>SSID</label>
<div class=dropdown>
<input id=ST_SSID name=ST_SSID placeholder=Memuat... class=input onclick=toggleDropdown() autocomplete=off>
<div id=dropdown-content class=dropdown-content></div>
</div>
</td>
</tr>
<tr>
<td colspan=3>
<label for=ST_Pass>Kata sandi</label>
<input id=ST_Pass name=ST_Pass type=password length=64 placeholder="Kata sandi Wi-Fi" class=input autocomplete=off>
</td>
</tr>
<tr>
<td colspan=3></td>
</tr>
<tr>
<td colspan=3 align=center>
<button type=button class=styled-button onClick="return Config()">Hubungkan</button>
<button type=button class=styled-button onclick=window.location.reload()>Batal</button>
</td>
</tr>
</table>
<br /><br /><a href=/web?OTA.htm><button class=styled-button>Pembaruan OTA</button></a>
</center>
</body>
</html>
)~";

#ifndef IS_ADBLOCKER
const char* otaHalaman_Html = R"~(
<!DOCTYPE html>
<html lang="id">
  <head>
    <meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1"><title>OTA</title>
    <style>
      html body {height: 100%;}
      body {
        font-family: Helvetica  !important;
        background: #181818;
        color: WhiteSmoke;
        font-size: 1rem;; 
      }
    </style>
  </head>
  <body>
<style>
html{background:#0c1116;color-scheme:dark}html body{margin:10vh auto;padding:24px;max-width:416px;background:#161e25;color:#eff6f7;font:16px/1.5 system-ui!important;border:1px solid #30404c;border-radius:16px;overflow-wrap:anywhere}
header{font-weight:700;letter-spacing:1px;color:#65e3ba}table{width:100%;border-spacing:0 10px}th{text-align:left;font-size:22px}label{display:block;color:#bdd0d6;margin-bottom:6px}
input.input{background:#0c1116;color:white;border:1px solid #41545e;width:100%;font-size:16px}
button.styled-button,input::file-selector-button{background:#65e3ba;color:#071811;font-weight:bold;padding:12px;border:0;border-radius:7px;cursor:pointer}
button.styled-button:hover{background:#a5f5da}button+button.styled-button,a button.styled-button{color:white;background:#30404c}
progress{accent-color:#65e3ba}#appLog{white-space:pre-wrap;font:13px monospace}
</style><header>AI-CCTV-IoT</header>
    <br>
    <h3>Unggah berkas data atau .bin ke ESP32</h3>
    <br>
    <a href="javascript:history.back()" style="color: WhiteSmoke;">Kembali</a>
    <br><br><br>
    <form id="upload_form" enctype="multipart/form-data" method="post">
      <input type="file" name="otafile" id="otafile" onchange="otaUploadFile()"><br>
      <br>
      <progress id="progressOta" value="0" max="100" style="width:200px;"></progress>%
      <h3 id="status"></h3>
      <p id="loaded_n_total"></p>
    </form>
    
    <script>
      const defaultPort = window.location.protocol == 'http:' ? 80 : 443; 
      const webPort = !window.location.port ? defaultPort : window.location.port; // jika port diganti
      const webServer = window.location.protocol + '//' + document.location.hostname + ':' + webPort;
      const $ = document.querySelector.bind(document);
   
      async function otaUploadFile() {
        // beri tahu server untuk memulai OTA 
        let file = $("#otafile").files[0];
        const response = await fetch('/control?startOTA=' + file.name);
        if (response.ok) {
          // kirim berkas
          let xhr = new XMLHttpRequest();
          xhr.upload.addEventListener("progress", progressHandler, false);
          xhr.addEventListener("load", completeHandler, false);
          xhr.addEventListener("error", errorHandler, false);
          xhr.addEventListener("abort", abortHandler, false);
          xhr.open("POST", webServer + '/upload');
          xhr.send(file);
        } else alert(response.status + ": " + response.statusText); 
      }

      function progressHandler(event) {
        $("#loaded_n_total").innerHTML = "Terkirim " + event.loaded + " dari " + event.total + " bita";
        let percent = (event.loaded / event.total) * 100;
        $("#progressOta").value = Math.round(percent);
        $("#status").innerHTML = Math.round(percent) + "% terkirim";
        if (event.loaded == event.total) $("#status").innerHTML = 'Terkirim. Tunggu hasil pembaruan.';
      }

      function completeHandler(event) {
        $("#status").innerHTML = event.target.responseText;
        $("#progressOta").value = 0;
      }

      function errorHandler(event) {
        $("#status").innerHTML = "Unggahan gagal";
        $("#progressOta").value = 0;
      }

      function abortHandler(event) {
        $("#status").innerHTML = "Unggahan dibatalkan";
        $("#progressOta").value = 0;
      }
    </script>
  </body>
</html>
)~";

const char* failHalamanS_Html = R"~(
<!DOCTYPE html>
<html lang="id">
  <head>
    <meta charset=utf-8><meta name=viewport content="width=device-width,initial-scale=1"><title>Gagal memulai</title>
    <script>
      function getLog() {
        fetch('/control?displayLog=1')
        .then(response => response.text())
        .then(logdata => { document.getElementById('appLog').innerText = logdata;})
        .catch(error => alert('Gagal memuat log:', error));
      }
    </script>
  </head>
  <body>
<style>
html{background:#0c1116;color-scheme:dark}html body{margin:10vh auto;padding:24px;max-width:416px;background:#161e25;color:#eff6f7;font:16px/1.5 system-ui!important;border:1px solid #30404c;border-radius:16px;overflow-wrap:anywhere}
header{font-weight:700;letter-spacing:1px;color:#65e3ba}table{width:100%;border-spacing:0 10px}th{text-align:left;font-size:22px}label{display:block;color:#bdd0d6;margin-bottom:6px}
input.input{background:#0c1116;color:white;border:1px solid #41545e;width:100%;font-size:16px}
button.styled-button,input::file-selector-button{background:#65e3ba;color:#071811;font-weight:bold;padding:12px;border:0;border-radius:7px;cursor:pointer}
button.styled-button:hover{background:#a5f5da}button+button.styled-button,a button.styled-button{color:white;background:#30404c}
progress{accent-color:#65e3ba}#appLog{white-space:pre-wrap;font:13px monospace}
</style><header>AI-CCTV-IoT</header>
    <h2>
)~";

const char* failHalamanE_Html = R"~(
    </h2>
    <h3><a href="#" onclick="getLog(); return false;"><button class=styled-button>Periksa log</button></a></h3>
    <h3><a href=/control?reset=1><button class=styled-button>Mulai ulang setelah perbaikan</button></a></h3>
    <h3><a href=/web?OTA.htm><button class=styled-button>Pembaruan OTA</button></a></h3>
    <div id="appLog"></div>
  </body>
</html>
)~";

#endif // IS_ADBLOCKER
