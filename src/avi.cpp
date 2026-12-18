
/* 
Hasilkan format AVI untuk video rekaman

s60sc 2020, 2022
*/

/* Format berkas AVI:
tajuk:
 310 byte
per jpeg:
 4 byte 00dc marker
 Ukuran 4 byte jpeg
 isi bingkai jpeg
0-3 bytes filler untuk menyelaraskan di batas DWORD
per PCM (berkasaudio)
 4 byte Penanda 01wb
 Ukuran 4 byte pcm
 isi pcm
 0-3 bytes filler untuk menyelaraskan di batas DWORD
kaki:
 4 byte tanda idx1
 4 byte ukuran indeks
 per jpeg:
  4 byte 00dc marker
  4 byte 0.000
  4 byte lokasi jpeg
  Ukuran 4 byte jpeg
 per pcm:
  4 byte Penanda 01wb
  4 byte 0.000
  Lokasi 4 byte pcm
  Ukuran 4 byte pcm
*/

#include "appGlobals.h"

#ifndef AUXILIARY

// Set ke 1 untuk menghilangkan indeks idx1 yang tertinggal (kode melewati indeks akhir menulis ke kartu SD. Waktu tulis yang lebih pendek mengurangi kesempatan untuk melakukan korupsi berkas bila listrik berhenti tiba-tiba.)
#define AVI_OMIT_INDEX 0

// data header avi
const uint8_t dcWadah[4] = {0x30, 0x30, 0x64, 0x63};   // 00dc
const uint8_t wbWadah[4] = {0x30, 0x31, 0x77, 0x62};   // 01wb
static const uint8_t indeks1Wadah[4] = {0x69, 0x64, 0x78, 0x31}; // idx1
static const uint8_t nolWadah[4] = {0x00, 0x00, 0x00, 0x00}; // 0000
static uint8_t* indeksWadah[2] = {NULL, NULL};

uint8_t aviKepala[AVI_HEADER_LEN] = { // Templat header AVI
  0x52, 0x49, 0x46, 0x46, 0x00, 0x00, 0x00, 0x00, 0x41, 0x56, 0x49, 0x20, 0x4C, 0x49, 0x53, 0x54,
  0x16, 0x01, 0x00, 0x00, 0x68, 0x64, 0x72, 0x6C, 0x61, 0x76, 0x69, 0x68, 0x38, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0xe0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4C, 0x49, 0x53, 0x54, 0x6c, 0x00, 0x00, 0x00,
  0x73, 0x74, 0x72, 0x6C, 0x73, 0x74, 0x72, 0x68, 0x30, 0x00, 0x00, 0x00, 0x76, 0x69, 0x64, 0x73,
  0x4D, 0x4A, 0x50, 0x47, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0A, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x73, 0x74, 0x72, 0x66,
  0x28, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x01, 0x00, 0x18, 0x00, 0x4D, 0x4A, 0x50, 0x47, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 
  0x4C, 0x49, 0x53, 0x54, 0x56, 0x00, 0x00, 0x00, 
  0x73, 0x74, 0x72, 0x6C, 0x73, 0x74, 0x72, 0x68, 0x30, 0x00, 0x00, 0x00, 0x61, 0x75, 0x64, 0x73,
  0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x01, 0x00, 0x00, 0x00, 0x11, 0x2B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
  0x11, 0x2B, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x73, 0x74, 0x72, 0x66,
  0x12, 0x00, 0x00, 0x00, 0x01, 0x00, 0x01, 0x00, 0x11, 0x2B, 0x00, 0x00, 0x11, 0x2B, 0x00, 0x00,
  0x02, 0x00, 0x10, 0x00, 0x00, 0x00, 
  0x4C, 0x49, 0x53, 0x54, 0x00, 0x00, 0x00, 0x00, 0x6D, 0x6F, 0x76, 0x69,
};

struct frameSizeStruct {
  uint8_t frameWidth[2];
  uint8_t frameHeight[2];
};
// Urutan jenis bingkai harus sesuai dengan framesize_t di sensor.h
static const frameSizeStruct dataUkuranBingkai[] = {
  {{0x60, 0x00}, {0x60, 0x00}}, // 96X96
  {{0xA0, 0x00}, {0x78, 0x00}}, // qqvga 
  {{0x80, 0x00}, {0x80, 0x00}}, // 128X128
  {{0xB0, 0x00}, {0x90, 0x00}}, // qcif 
  {{0xF0, 0x00}, {0xB0, 0x00}}, // hqvga 
  {{0xF0, 0x00}, {0xF0, 0x00}}, // 240X240
  {{0x40, 0x01}, {0xF0, 0x00}}, // qvga 
  {{0x40, 0x01}, {0x40, 0x01}}, // 320X320
  {{0x90, 0x01}, {0x28, 0x01}}, // cif 
  {{0xE0, 0x01}, {0x40, 0x01}}, // hvga 
  {{0x80, 0x02}, {0xE0, 0x01}}, // vga 
  {{0x20, 0x03}, {0x58, 0x02}}, // svga 
  {{0x00, 0x04}, {0x00, 0x03}}, // xga 
  {{0x00, 0x05}, {0xD0, 0x02}}, // hd
  {{0x00, 0x05}, {0x00, 0x04}}, // sxga
  {{0x40, 0x06}, {0xB0, 0x04}}, // uxga 
  {{0x98, 0x03}, {0x38, 0x04}}, // FHD
  {{0xD0, 0x02}, {0x00, 0x05}}, // P_HD
  {{0x60, 0x03}, {0x00, 0x06}}, // P_3MP
  {{0x00, 0x08}, {0x00, 0x06}}, // QXGA
  {{0x00, 0x0A}, {0xA0, 0x05}}, // QHD
  {{0x00, 0x0A}, {0x40, 0x06}}, // WQXGA
  {{0x38, 0x04}, {0x80, 0x07}}, // P_FHD
  {{0x00, 0x0A}, {0x80, 0x07}}, // QSXGA
  {{0x20, 0x0A}, {0x98, 0x07}}  // 5MP
};

#define IDX_ENTRY 16 // Bita per entri indeks

// indeks terpisah untuk penangkapan gerak dan selang waktu
static size_t indeksPenunjuk[2];
static size_t indeksOfset[2];
static size_t moviUkuranData[2];
static size_t suaraUkuranData;
static size_t indeksUrutPanjang[2];
static File wavBerkas;
bool punyaSuaraBerkasBerkas = false;

void prepAviIndex(bool apakahTL) {
  // prep buffer ke menyimpan data indeks, mendapat appended ke akhir dari berkas
#if !AVI_OMIT_INDEX
  if (indeksWadah[apakahTL] == NULL) {
    indeksWadah[apakahTL] = (uint8_t*)ps_malloc((batasBingkai+2)*IDX_ENTRY); // Sediakan ruang kepala dan indeks audio 
    // Kritis Memory Safety: mencegah kerusakan sistem jika alokasi PSRAM gagal
    if (indeksWadah[apakahTL] == NULL) {
      LOG_ERR("PSRAM allocation failed for AVI index");
      doRestart("PSRAM allocation failed for AVI index");
    }
  }
  memcpy(indeksWadah[apakahTL], indeks1Wadah, 4); // tajuk indeks
  indeksPenunjuk[apakahTL] = CHUNK_HDR;  // tinggalkan 4 byte untuk ukuran indeks
#else
  indeksPenunjuk[apakahTL] = 0; // Indeks diabaikan, penunjuk tidak digunakan
#endif
  moviUkuranData[apakahTL] = indeksUrutPanjang[apakahTL] = 0;
  indeksOfset[apakahTL] = 4; // 4 byte ofset
}

void buildAviHdr(uint8_t FPS, uint8_t jenisBingkai, uint16_t jumlahBingkai, bool apakahTL) {
  // perbarui template header AVI dengan berkas spesifik rincian
#if AVI_OMIT_INDEX
  size_t aviUkuranData = moviUkuranData[apakahTL] + AVI_HEADER_LEN + ((punyaSuaraBerkasBerkas ? 1 : 0) * CHUNK_HDR);
  uint32_t ukuranDataData = moviUkuranData[apakahTL] + ((jumlahBingkai + (punyaSuaraBerkasBerkas ? 1 : 0)) * CHUNK_HDR);
#else
  size_t aviUkuranData = moviUkuranData[apakahTL] + AVI_HEADER_LEN + ((CHUNK_HDR+IDX_ENTRY) * (jumlahBingkai+(punyaSuaraBerkasBerkas?1:0))); // Ukuran konten AVI 
  uint32_t ukuranDataData = moviUkuranData[apakahTL] + ((jumlahBingkai+(punyaSuaraBerkasBerkas?1:0)) * CHUNK_HDR) + 4; 
#endif

  // update aviKepala dengan statistik relevan
  memcpy(aviKepala+4, &aviUkuranData, 4);
  
  // Hitung use usec per bingkai menggunakan aritmetik integer untuk menghindari titik pecahan di atas.
  // Tambahkan FPS/2 untuk mencapai putaran ke integer terdekat. Pengawal terhadap FPS == 0.
  uint32_t usecs = (FPS == 0) ? 0 : (1000000U + (FPS / 2U)) / FPS; 
  memcpy(aviKepala+0x20, &usecs, 4); 
  
  memcpy(aviKepala+0x30, &jumlahBingkai, 2);
  memcpy(aviKepala+0x8C, &jumlahBingkai, 2);
  memcpy(aviKepala+0x84, &FPS, 1);
  memcpy(aviKepala+0x12E, &ukuranDataData, 4); // ukuran data 

  // terapkan bingkai ukuran video ke header avi
  memcpy(aviKepala+0x40, dataUkuranBingkai[jenisBingkai].frameWidth, 2);
  memcpy(aviKepala+0xA8, dataUkuranBingkai[jenisBingkai].frameWidth, 2);
  memcpy(aviKepala+0x44, dataUkuranBingkai[jenisBingkai].frameHeight, 2);
  memcpy(aviKepala+0xAC, dataUkuranBingkai[jenisBingkai].frameHeight, 2);

#if INCLUDE_AUDIO
  uint8_t denganAudio = 2; // peningkatan jumlah arus untuk audio
  if (apakahTL) memcpy(aviKepala+0x100, nolWadah, 4); // tidak ada audio untuk timelapse
  else {
    if (punyaSuaraBerkasBerkas) memcpy(aviKepala+0x38, &denganAudio, 1); 
    memcpy(aviKepala+0x100, &suaraUkuranData, 4); // ukuran data audio
  }
  // terapkan rincian audio ke header avi
  memcpy(aviKepala+0xF8, &SAMPLE_RATE, 4);
  uint32_t bitaPerDetikTunggal = SAMPLE_RATE * 2;
  memcpy(aviKepala+0x104, &bitaPerDetikTunggal, 4); // disarankan ukuran buffer
  memcpy(aviKepala+0x11C, &SAMPLE_RATE, 4);
  memcpy(aviKepala+0x120, &bitaPerDetikTunggal, 4); // byte per detik
#else
  memcpy(aviKepala+0x100, nolWadah, 4);
#endif

  // reset status untuk rekaman selanjutnya
  moviUkuranData[apakahTL] = indeksPenunjuk[apakahTL] = 0;
  indeksOfset[apakahTL] = 4; // 4 byte ofset
}

void buildAviIdx(size_t ukuranDataData, bool apakahGambar, bool apakahTL) {
  // bangun indeks video AVI ke buffer - 16 bytes per bingkai
  // Dipanggil oleh saveFrame() untuk setiap bingkai
  moviUkuranData[apakahTL] += ukuranDataData;
#if !AVI_OMIT_INDEX
  // Amanitas Memori Kritis: pemeriksaan null-pointer untuk mencegah crash jika alokasi gagal
  if (indeksWadah[apakahTL] == NULL) {
    LOG_ERR("AVI index buffer is NULL, skipping index build");
    return;
  }
  if (indeksPenunjuk[apakahTL] + IDX_ENTRY > (batasBingkai+2)*IDX_ENTRY) doRestart("Need to reboot if max frames changed");
  if (apakahGambar) memcpy(indeksWadah[apakahTL]+indeksPenunjuk[apakahTL], dcWadah, 4);
  else memcpy(indeksWadah[apakahTL]+indeksPenunjuk[apakahTL], wbWadah, 4);
  memcpy(indeksWadah[apakahTL]+indeksPenunjuk[apakahTL]+4, nolWadah, 4);
  memcpy(indeksWadah[apakahTL]+indeksPenunjuk[apakahTL]+8, &indeksOfset[apakahTL], 4); 
  memcpy(indeksWadah[apakahTL]+indeksPenunjuk[apakahTL]+12, &ukuranDataData, 4); 
  indeksOfset[apakahTL] += ukuranDataData + CHUNK_HDR;
  indeksPenunjuk[apakahTL] += IDX_ENTRY; 
#endif
}

size_t writeAviIndex(byte* wadahKlien, size_t tampunganUkuranData, bool apakahTL) {
  // tulis lengkap indeks ke berkas avi
  // Dipanggil berulang oleh closeAvi() hingga mengembalikan 0
#if AVI_OMIT_INDEX
  (void)wadahKlien;
  (void)tampunganUkuranData;
  (void)apakahTL;
  return 0;
#else
  if (indeksPenunjuk[apakahTL] < indeksUrutPanjang[apakahTL]) {
    if (indeksUrutPanjang[apakahTL]-indeksPenunjuk[apakahTL] > tampunganUkuranData) {
      memcpy(wadahKlien, indeksWadah[apakahTL]+indeksPenunjuk[apakahTL], tampunganUkuranData);
      indeksPenunjuk[apakahTL] += tampunganUkuranData;
      return tampunganUkuranData;
    } else {
      // bagian akhir dari indeks
      size_t final = indeksUrutPanjang[apakahTL]-indeksPenunjuk[apakahTL];
      memcpy(wadahKlien, indeksWadah[apakahTL]+indeksPenunjuk[apakahTL], final);
      indeksPenunjuk[apakahTL] = indeksUrutPanjang[apakahTL];
      return final;
    }
  }
  return indeksPenunjuk[apakahTL] = 0;
#endif
}
  
void finalizeAviIndex(uint16_t jumlahBingkai, bool apakahTL) {
  // indeks update dengan ukuran
#if !AVI_OMIT_INDEX
  uint32_t ukuranDataOfIndeksUrut = (jumlahBingkai+(punyaSuaraBerkasBerkas?1:0))*IDX_ENTRY;
  memcpy(indeksWadah[apakahTL]+4, &ukuranDataOfIndeksUrut, 4); // ukuran dari indeks 
  indeksUrutPanjang[apakahTL] = ukuranDataOfIndeksUrut + CHUNK_HDR;
  indeksPenunjuk[apakahTL] = 0; // penunjuk ke buffer indeks
#else
  (void)jumlahBingkai;
  (void)apakahTL;
  indeksUrutPanjang[apakahTL] = 0;
#endif
}

bool haveWavFile(bool apakahTL) {
  punyaSuaraBerkasBerkas = false;
  suaraUkuranData = 0;
#if INCLUDE_AUDIO
  if (apakahTL) return false;
  // periksa apakah ada berkas gelombang
  if (!STORAGE.exists(WAVTEMP)) return false; 
  // Buka dan dapatkan ukurannya
  wavBerkas = STORAGE.open(WAVTEMP, FILE_READ);
  if (wavBerkas) {
    size_t ukuranDataBerkas = wavBerkas.size();
    // Integer Underflow Prevention: memastikan berkas lebih besar dari header sebelum pengurangan
    if (ukuranDataBerkas > WAV_HDR_LEN) {
      // tambahkan indeks berkas suara
      suaraUkuranData = ukuranDataBerkas - WAV_HDR_LEN;
#if !AVI_OMIT_INDEX
      buildAviIdx(suaraUkuranData, false, apakahTL); // Perbaikan cacat: ditambah hilang argumen isTL
#endif
      // tambahkan header berkas suara    
      wavBerkas.seek(WAV_HDR_LEN, SeekSet); // lewati tajuk
      punyaSuaraBerkasBerkas = true;
    } else {
      // Berkas terlalu kecil untuk memuat data audio yang valid, bersihkan
      LOG_WRN("WAV file too small, discarding");
      wavBerkas.close();
      STORAGE.remove(WAVTEMP);
    }
  } 
#endif
  return punyaSuaraBerkasBerkas;
}

size_t writeWavFile(byte* wadahKlien, size_t tampunganUkuranData) {
  // baca dalam berkas wav dan tulis ke berkas avi
  // Dipanggil berulang oleh closeAvi() hingga mengembalikan 0
  static size_t ofsetWav = CHUNK_HDR;
  
  // Buffer Overflow Prevention: pastikan tampunganUkuranData cukup besar untuk header chunk
  if (tampunganUkuranData < CHUNK_HDR) {
    LOG_ERR("Buffer too small for WAV chunk header");
    return 0; 
  }

  if (ofsetWav) {
    // tambahkan header berkas suara
    memcpy(wadahKlien, wbWadah, 4);
    memcpy(wadahKlien+4, &suaraUkuranData, 4); 
  } 
  size_t readLen = wavBerkas.read(wadahKlien+ofsetWav, tampunganUkuranData-ofsetWav) + ofsetWav; 
  ofsetWav = 0;
  if (readLen) return readLen; 
  // sampai di sini jika selesai
  wavBerkas.close();
  STORAGE.remove(WAVTEMP);
  ofsetWav = CHUNK_HDR;
  return 0;
}

#endif // AUXILIARY
