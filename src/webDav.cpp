/*
Akses WebDAV melalui jalur /webdav.
Di Windows, periksa layanan WebClient lalu buka \\<alamat_ip>\webdav.
Di Android, masukkan alamat ESP sebagai host dan webdav sebagai jalur.
Di macOS atau Linux, gunakan alamat perangkat pada klien WebDAV.
Gunakan HTTPS untuk autentikasi. Sebagian klien menolak sandi melalui HTTP.

Mengacu pada https://github.com/d-a-v/ESPWebDAV
s60sc 2024
*/

#include "appGlobals.h"

#if INCLUDE_WEBDAV
#define ALLOW "OPTIONS,PROPFIND,PROPPATCH,LOCK,UNLOCK,MKCOL,DELETE,MOVE,COPY,HEAD,PUT,GET"
#define XML1 "<?xml version=\"1.0\" encoding=\"utf-8\"?><D:multistatus xmlns:D=\"DAV:\">"
#define XML2 "<D:response xmlns:D=\"DAV:\"><D:href>"
#define XML3 "</D:href><D:propstat><D:status>HTTP/1.1 200 OK</D:status><D:prop>"
#define XML4 "</D:prop></D:propstat></D:response>"
#define XML5 "<?xml version=\"1.0\" encoding=\"utf-8\"?><D:prop xmlns:D=\"DAV:\"><D:lockdiscovery><D:activelock><D:locktoken><D:href>"
#define XML6 "</D:href></D:locktoken></D:activelock></D:lockdiscovery></D:prop>"

static char jalurNama[IN_FILE_NAME_LEN];
static httpd_req_t* req;
static char formattedWaktu[80];
static const char* ekstensi[] = {".htm", ".css", ".txt", ".js", ".json", ".png", ".gif", ".jpg", ".ico", ".svg", ".xml", ".pdf", ".zip", ".gz"};
static const char* mimeJenisTotal[] = {"application/octet-stream", "text/html", "text/css", "text/plain", "application/javascript", "application/json", "image/png", "image/gif", "image/jpeg", "image/x-icon", "image/svg+xml", "text/xml", "application/pdf", "application/zip", "application/x-gzip"};

static int getMimeType(const char* path) {
  // menentukan tipe mime untuk ekstensi berkas yang diberikan
  int mimePenunjuk = 1;
  size_t len = strlen(path);
  for (const char* ext : ekstensi) {
    size_t slen = strlen(ext);
    if (len >= slen && !strncmp(path + len - slen, ext, slen)) return mimePenunjuk;
    mimePenunjuk++;
  }
  return 0; // tipe mime baku
}

static void formatTime(time_t t) {
  // waktu format untuk nilai properti XML
  tm* timeinfo = gmtime(&t);
  strftime(formattedWaktu, sizeof(formattedWaktu), "%a, %d %b %Y %H:%M:%S GMT", timeinfo);
}

static bool haveResource(bool ignore = false) {
  // periksa apakah berkas atau folder ada
  if (STORAGE.exists(jalurNama)) return true;
  else if (!ignore) httpd_resp_send_404(req);
  return false;
}

static bool isFolder() {
  // mengidentifikasi jika sumber daya adalah berkas dari folder
  File akar = STORAGE.open(jalurNama);
  bool hasilOperasi = akar.isDirectory();
  akar.close();
  return hasilOperasi;
}

static void sendContentProp(const char* prop, const char* value) {
  // Atur properti XML dalam respons
  char propStr[strlen(prop) * 2 + strlen(value) + 15];
  sprintf(propStr, "<D:%s>%s</D:%s>", prop, value, prop);
  httpd_resp_sendstr_chunk(req, propStr);
  LOG_VRB("propStr %s", propStr);
}

static void sendPropResponse(File& file, const char* payload) {
  // kirim rincian properti SD ke PC
  size_t encodePanjang = 3 + strlen(file.path()) * 2;
  size_t panjangMaksimum = strlen(XML2) + encodePanjang + strlen(XML3);
  char resp[panjangMaksimum + 1];
  snprintf(resp, panjangMaksimum, "%s%s%s", XML2, file.path(), XML3);
  httpd_resp_sendstr_chunk(req, resp);
  LOG_VRB("resp xml: %s", resp);

  formatTime(file.getLastWrite());
  sendContentProp("getlastmodified", formattedWaktu);
  sendContentProp("creationdate", formattedWaktu);

  if (file.isDirectory()) sendContentProp("resourcetype", "<D:collection/>");
  else {
    char fsizeTeks[15];
    sprintf(fsizeTeks, "%u", file.size());
    sendContentProp("getcontentlength", fsizeTeks);
    sendContentProp("getcontenttype", mimeJenisTotal[getMimeType(file.path())]);
    httpd_resp_sendstr_chunk(req, "<resourcetype/>");
  }
  sendContentProp("displayname", file.name());

  if (payload[0]) {
    // kembalikan data kuota jika diminta
    if (strstr(payload, "quota-available-bytes") != NULL || strstr(payload, "quota-used-bytes") != NULL) {
      char nomorUrutTeks[24];
      sprintf(nomorUrutTeks, "%llu", (uint64_t)STORAGE.totalBytes() - (uint64_t)STORAGE.usedBytes());
      sendContentProp("quota-available-bytes", nomorUrutTeks);
      sprintf(nomorUrutTeks, "%llu", (uint64_t)STORAGE.usedBytes());
      sendContentProp("quota-used-bytes", nomorUrutTeks);
    }
  }
  httpd_resp_sendstr_chunk(req, XML4);
}

static bool getPayload(char* payload, size_t panjangMaksimum) {
  // mendapatkan payload dalam pesan PROPFIND
  int bitaBaca = 0;
  size_t ofset = 0;
  size_t psize = req->content_len;
  if (psize >= panjangMaksimum) psize = panjangMaksimum - 1;
  if (psize) {
    while (ofset < psize) {
      bitaBaca = httpd_req_recv(req, payload + ofset, psize - ofset);
      if (bitaBaca < 0) {
        if (bitaBaca == HTTPD_SOCK_ERR_TIMEOUT) {
          delay(10);
          continue;
        } else {
          LOG_WRN("Transfer request failed with status %i", bitaBaca);
          ofset = 0;
          break;
        }
      } else if (bitaBaca == 0) break;
      else ofset += bitaBaca;
    }
    payload[ofset] = 0;
    LOG_VRB("payload: %s\n", payload);
  }
  return bitaBaca < 0 ? false : true;
}

static bool handleProp() {
  // memberikan rincian dari isi SD ke PC
  if (!haveResource()) return false;
  // get header kedalaman
  bool kedalaman = false;
  char value[10];
  if (extractHeaderVal(req, "Depth", value, sizeof(value)) == ESP_OK) kedalaman = (!strcmp(value, "0")) ? false : true;

  // mendapatkan permintaan konten payload jika ada (terbatas untuk menghindari stack overflow)
  char payload[512] = {0};
  if (req->content_len >= sizeof(payload)) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "PROPFIND payload too large");
    return false;
  }
  if (req->content_len) getPayload(payload, sizeof(payload));

  // tajuk umum
  httpd_resp_set_status(req, "207 Multi-Status");
  httpd_resp_set_type(req, "application/xml;charset=utf-8");
  httpd_resp_sendstr_chunk(req, XML1);

  // rincian kembali dari folder yang dipilih
  File akar = STORAGE.open(jalurNama);
  sendPropResponse(akar, payload);
  if (kedalaman && akar.isDirectory()) {
    // jika diminta mengembalikan rincian dari setiap sumber daya dalam folder
    File entry = akar.openNextFile();
    while (entry) {
      sendPropResponse(entry, "");
      entry.close();
      entry = akar.openNextFile();
    }
  }
  akar.close();
  httpd_resp_sendstr_chunk(req, "</D:multistatus>");
  httpd_resp_sendstr_chunk(req, NULL);
  return true;
}

static bool handlePropPatch() {
  // ignore
  httpd_resp_set_status(req, "207 Multi-Status");
  httpd_resp_set_type(req, "application/xml; charset=utf-8");

  const char* response =
      "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
      "<D:multistatus xmlns:D=\"DAV:\">"
      "</D:multistatus>";

  httpd_resp_sendstr(req, response);
  return true;
}

static bool handleOptions() {
  httpd_resp_sendstr(req, NULL);
  return true;
}

static bool handleGet() {
  // transfer file ke PC
  if (!haveResource()) return false;
  if (isFolder()) {
    httpd_resp_send_404(req);
    return false;
  } else {
    httpd_resp_set_type(req, mimeJenisTotal[getMimeType(jalurNama)]);
    strcpy(masukBerkasNama, jalurNama);
    esp_err_t hasilOperasi = fileHandler(req); // isi berkas
    return hasilOperasi == ESP_OK ? true : false;
  }
  return true;
}

static bool handleHead() {
  if (!haveResource()) return false;
  httpd_resp_sendstr(req, NULL);
  return true;
}

static bool handleLock() {
  // menyediakan (dummy) kunci ketika berkas dibuka
  const char* kunciAksesToken = "0123456789012345";
  httpd_resp_set_hdr(req, "Lock-Token", kunciAksesToken);
  char resp[strlen(XML5) + strlen(kunciAksesToken) + strlen(XML6) + 1];
  sprintf(resp, "%s%s%s", XML5, kunciAksesToken, XML6);
  httpd_resp_set_type(req, "application/xml;charset=utf-8");
  httpd_resp_sendstr(req, resp);
  return true;
}

static bool handleUnlock() {
  // membuka kunci berkas ketika ditutup
  httpd_resp_set_status(req, "204 No Content");
  httpd_resp_sendstr(req, NULL);
  return true;
}

static bool handlePut() {
  // transfer file dari PC
  if (isFolder()) return false;
  if (!haveResource(true) || !req->content_len) {
    // jika tidak ada isi, buat masukan berkas saja
    File file = STORAGE.open(jalurNama, FILE_WRITE);
    file.close();
    httpd_resp_set_status(req, "201 Created");
    httpd_resp_sendstr(req, NULL);
  }
  if (req->content_len) {
    // transfer isi berkas ke SD
    strcpy(masukBerkasNama, jalurNama);
    esp_err_t hasilOperasi = uploadHandler(req);
    return hasilOperasi == ESP_OK ? true : false;
  }
  return true;
}

static bool handleDelete() {
  // hapus berkas atau folder
  if (!haveResource()) return false;
  // untuk aplikasi ini, tingkat folder tunggal saja
  deleteFolderOrFile(jalurNama);
  httpd_resp_sendstr(req, NULL);
  return true;
}

static bool handleMkdir() {
  // membuat folder baru
  if (haveResource(true)) return false; // sudah ada
  bool hasilOperasi = STORAGE.mkdir(jalurNama);
  if (hasilOperasi) httpd_resp_set_status(req, "201 Created");
  else httpd_resp_set_status(req, "500 Internal Server Error");
  httpd_resp_sendstr(req, NULL);
  return hasilOperasi;
}

static bool checkSamePath(const char *sumber_Jalur, const char *dest_Jalur) {
  // Bandingkan tapak, tidak termasuk nama berkas
  const char* src_slash = strrchr(sumber_Jalur, '/');
  const char* dest_slash = strrchr(dest_Jalur, '/');

  if (!src_slash && !dest_slash) return true;
  if (!src_slash || !dest_slash) return false;

  size_t src_Panjang = src_slash - sumber_Jalur;
  size_t dest_Panjang = dest_slash - dest_Jalur;
  if (src_Panjang != dest_Panjang) return false;
  
  return strncmp(sumber_Jalur, dest_Jalur, src_Panjang) == 0;
}

static bool handleMove() {
  // ubah nama berkas atau folder, atau ubah lokasi berkas
  bool hasilOperasi = false;
  char dest[IN_FILE_NAME_LEN];
  if (extractHeaderVal(req, "Destination", dest, sizeof(dest)) == ESP_OK) {
    // dapatkan nama berkas tujuan
    hasilOperasi = true;
    urlDecode(dest);
    if (isPathTraversal(dest)) {
      httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "Path traversal not allowed");
      return false;
    }
    char* pos = strstr(dest, WEBDAV);
    if (!pos) {
      httpd_resp_send_404(req);
      return false;
    }
    memmove(dest, pos + strlen(WEBDAV), strlen(pos + strlen(WEBDAV)) + 1);

    // hanya mengijinkan mengubah nama bila folder
    if (isFolder()) hasilOperasi = checkSamePath(jalurNama, dest);
    if (hasilOperasi) {
      hasilOperasi = STORAGE.rename(jalurNama, dest);
      if (hasilOperasi) httpd_resp_set_status(req, "201 Created");
      else httpd_resp_set_status(req, "500 Internal Server Error");
      httpd_resp_sendstr(req, NULL);
      return true;
    }
  }
  httpd_resp_send_404(req);
  return false;
}

static bool handleCopy() {
  // salin folder - tidak terimplementasi
  // berkas dapat disalin dengan aksi salin / tempel
  httpd_resp_send_404(req);
  return false;
}

bool handleWebDav(httpd_req_t* rreq) {
  // ekstrak metode untuk menentukan aksi WebDAV mana yang akan diambil
  req = rreq;
  // tajuk respon umum
  httpd_resp_set_hdr(req, "DAV", "1");
  httpd_resp_set_hdr(req, "Allow", ALLOW);

  if (req->method == HTTP_OPTIONS) return handleOptions(); // opsi yang didukung
 
  snprintf(jalurNama, sizeof(jalurNama), "%s", req->uri + (sizeof(WEBDAV) - 1)); // strip out "/webdav"
  size_t jalurPanjang = strlen(jalurNama);
  if (jalurPanjang > 0 && jalurNama[jalurPanjang - 1] == '/') {
    jalurNama[jalurPanjang - 1] = 0; // hapus akhir/jika ada
    jalurPanjang--;
  }
  if (!jalurPanjang) strcpy(jalurNama, "/"); // bila nama path kosong, gunakan tunggal /
  urlDecode(jalurNama);
  if (isPathTraversal(jalurNama)) {
    httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Path traversal not allowed");
    return false;
  }

  if (req->method != HTTP_OPTIONS && !checkAuth(req)) return false;

  switch(req->method) {
    case HTTP_PUT: return handlePut(); // pembuatan berkas/uploads
    case HTTP_PROPFIND: return handleProp(); // ambil berkas atau properti direktori
    case HTTP_PROPPATCH: return handlePropPatch(); // permintaan mod properti
    case HTTP_GET: return handleGet(); // berkas unduhan
    case HTTP_HEAD: return handleHead(); // properti berkas
    case HTTP_LOCK: return handleLock(); // buka kunci berkas
    case HTTP_UNLOCK: return handleUnlock(); // tutup kunci berkas
    case HTTP_MKCOL: return handleMkdir(); // pembuatan folder
    case HTTP_MOVE: return handleMove(); // ubah nama atau pindahkan berkas atau direktori
    case HTTP_DELETE: return handleDelete(); // hapus berkas atau direktori
    case HTTP_COPY: return handleCopy(); // salin berkas atau direktori
    default: {
      LOG_ERR("Unhandled method %s", HTTP_METHOD_STRING(req->method));
      httpd_resp_send_err(req, HTTPD_404_NOT_FOUND, "Unhandled method");
      return false;
    }
  }
  return true;
}

#endif
