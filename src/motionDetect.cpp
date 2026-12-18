/*
Bandingkan bingkai berurutan pada citra 96 × 96. RGB membutuhkan
tiga kali ruang penyimpanan skala abu-abu. Pada FPS tinggi selisih antarbingkai
mengecil sehingga kepekaan mungkin perlu dinaikkan. Perubahan resolusi OV2640
dapat memicu deteksi palsu. Model opsional menyaring gerak menurut kelas objek
yang dilatih, misalnya orang, hewan, atau kendaraan.

s60sc 2020, 2023, 2025
*/

#include "appGlobals.h"

#ifndef AUXILIARY

#if INCLUDE_TINYML
#include TINY_ML_LIB
#endif

#define INACTIVE_COLOR 96 // Warna piksel tanpa gerakan
#define JPEG_QUAL 80 // Persentase kualitas JPEG hasil deteksi gerak
  
// parameter rekaman gerak
bool debugGerakan = false;
int deteksiGerakanBingkaiTotal = 5; // urutan min dari bingkai berubah untuk mengkonfirmasi gerak 
int deteksiMalamBingkaiTotal = 10; // bingkai kegelapan sequential untuk menghindari pergantian hari / malam
// Tentukan area deteksi dengan mengecualikan bagian atas dan bawah gambar bila perlu
// bagi gambar ke mendeteksi Band horizontal Nomor, definisikan awal dan akhir band bunga, 1 = atas
int deteksiJumlahZona = 10;
int deteksiAwalJalur = 3;
int deteksiAkhirJalur = 8; // inclusive
int deteksiPerubahanAmbang = 15; // perbedaan min dalam perbandingan piksel untuk mengindikasikan sebuah perubahan
uint8_t warnaKedalaman; // Ditentukan oleh pengaturan kedalaman warna
bool mlGunakan = false; // apakah menggunakan ML untuk deteksi gerak, membutuhkan INCLUDE_TINYML bernilai true
float mlProbabilitas = 0.8f; // probabilitas minimum (0.0 - 1.0) untuk klasifikasi positif

uint8_t lightLevel; // Aras cahaya lingkungan saat ini 
uint8_t sakelarMalam = 20; // tingkat putih awal % untuk pergantian malam/hari
float nilaiGerak = 8.0f; // pengaturan sensitivitas gerak awal
uint8_t* jpegGerakan = nullptr;
size_t gerakanJpegPanjang = 0;

#if INCLUDE_NEW_JPG
// gunakan esp_new_jpeg library daripada dibangun di
// menggunakan lebih banyak memori sebagai tidak hard dikodekan ke dalam ROM
// Unduh dari https://components.espressif.com/components/espressif/esp_new_jpeg
// Konversi menjadi pustaka Arduino mengikuti https://github.com/s60sc/ESP32-CAM_MJPEG2SD/discussions/661#discussioncomment-14507339
#include "esp_jpeg_dec.h"
#include "esp_jpeg_enc.h"

struct esp_jpeg_stream {
    jpeg_dec_handle_t       jpeg_dec;
    jpeg_dec_io_t*          jpeg_io;
    jpeg_dec_header_info_t* out_info;
    jpeg_pixel_format_t     output_type;
};
typedef struct esp_jpeg_stream* esp_jpeg_stream_handle_t;

static void jpgReduce(int masukLebar, int masukTinggi, uint8_t downsize, int* keluarLebar, int* keluarTinggi);
static bool jpg2rgbOpen(esp_jpeg_stream_handle_t jpegHandle, uint16_t width, uint16_t height);
static bool jpg2rgb(esp_jpeg_stream_handle_t jpegHandle, uint8_t* wadahMasukan, int panjangMasukan, uint8_t* wadahKeluaran);
static bool jpg2rgbClose(esp_jpeg_stream_handle_t jpegHandle);
static size_t rgb2jpg(uint8_t* rgb888, int width, int height, int mutu, uint8_t* wadahKeluaran);
#else
// dibangun dalam
static bool jpg2rgb(const uint8_t* src, size_t src_Panjang, uint8_t* keluar, uint8_t scale);
#endif

/**********************************************************************************/

bool isNight(uint8_t sakelarMalam) {
  // Periksa apakah waktu malam untuk menghentikan rekaman atau untuk mengubah relay jika diaktifkan.
  static bool waktuMalam = false;
  static uint16_t nightCnt = 0;
  
  // Baca variabel global LightLevel sekali untuk memastikan evaluasi yang konsisten.
  const uint8_t cahayaSaatIni = lightLevel;
  
  // Mencegah periode debounce yang tidak valid yang menyebabkan perubahan keadaan langsung.
  const uint16_t amanModeMalamBingkaiTotal = (deteksiMalamBingkaiTotal > 0) ? static_cast<uint16_t>(deteksiMalamBingkaiTotal) : 1;

  if (waktuMalam) {
    if (cahayaSaatIni > sakelarMalam) {
      if (nightCnt > 0) {
        nightCnt--; // Mendeduksi counter.
      }
      if (nightCnt == 0) {
        waktuMalam = false; // Transisi ke waktu hari.
        LOG_INF("Day time");
      }
    } else {
      nightCnt = amanModeMalamBingkaiTotal; // Pertahankan keadaan malam dan atur ulang penghitung debounce.
    }
  } else {
    if (cahayaSaatIni < sakelarMalam) {
      nightCnt++; // Masukkan penghitung debounce.
      if (nightCnt > amanModeMalamBingkaiTotal) {
        waktuMalam = true; // Transisi ke waktu malam.
        nightCnt = amanModeMalamBingkaiTotal; // Reset counter ke nilai debounce maksimum.
        LOG_INF("Night time");
      }
    } else {
      if (nightCnt > 0) {
        nightCnt--; // Membongkar debounce counter pada alarm palsu.
      }
    }
  } 
  return waktuMalam;
}

// Interpolasi Bilinear dari empat piksel tetangga menggunakan 16 bit pecahan titik tetap
static inline uint8_t interpolatePixel(
    uint8_t a, uint8_t b, uint8_t c, uint8_t d,
    uint32_t xFrac8, uint32_t yFrac8)
{
    constexpr uint32_t FRACTION_TO_8BIT_SHIFT = 8;
    constexpr uint32_t ROUNDING_OFFSET = 0x8000; // titik tengah bulat untuk 16-bit titik tetap
    constexpr int32_t MIN_COLOR_VALUE = 0;
    constexpr int32_t MAX_COLOR_VALUE = 255;
    constexpr uint32_t FIXED_POINT_SHIFT = 16;

    // Ubah sampel 8-bit ke signed 32-bit untuk aritmatika
    const int32_t nilaiSingkat_A = a;
    const int32_t nilaiSingkat_B = b;
    const int32_t nilaiSingkat_C = c;
    const int32_t nilaiSingkat_D = d;

    // Ubah masukan pecahan ke signed 32-bit
    const int32_t xFrac = static_cast<int32_t>(xFrac8);
    const int32_t yFrac = static_cast<int32_t>(yFrac8);

    // delta horisontal untuk baris atas dan bawah
    const int32_t beda_Ab = nilaiSingkat_B - nilaiSingkat_A;
    const int32_t beda_Cd = nilaiSingkat_D - nilaiSingkat_C;

    // Interpolasi horisontal dari baris atas dan bawah dalam titik-tetap 8 bit
    const int32_t top = (nilaiSingkat_A << FRACTION_TO_8BIT_SHIFT) + beda_Ab * xFrac;
    const int32_t bot = (nilaiSingkat_C << FRACTION_TO_8BIT_SHIFT) + beda_Cd * xFrac;

    // Interpolasi vertikal antara atas dan bawah
    const int32_t bedaY = bot - top;
    const int32_t hasilOperasi = (top << FRACTION_TO_8BIT_SHIFT) + (bedaY * yFrac);

    // Ubah kembali ke 8 bit dengan membulatkan
    const int32_t final_NilaiSingkat = (hasilOperasi + ROUNDING_OFFSET) >> FIXED_POINT_SHIFT;

    // Jepit ke jangkauan warna yang valid
    return static_cast<uint8_t>(
        final_NilaiSingkat > MAX_COLOR_VALUE ? MAX_COLOR_VALUE :
        (final_NilaiSingkat < MIN_COLOR_VALUE ? MIN_COLOR_VALUE : final_NilaiSingkat));
}

// Skalakan ulang gambar menggunakan interpolasi bilinear dengan langkah melangkah titik tetap
static void rescaleImage(const uint8_t* __restrict input, int lebarMasukan, int tinggiMasukan,
    uint8_t* __restrict output, int lebarKeluaran, int tinggiKeluaran,
    uint8_t warnaKedalaman)
{
    // Parameter minimum valid dan konstanta titik tetap
    constexpr int MIN_VALID_DIMENSION = 1;
    constexpr int MIN_VALID_COLOR_DEPTH = 1;
    constexpr uint32_t FIXED_POINT_SHIFT = 16;
    constexpr uint32_t FIXED_POINT_MASK = 0xFFFF;
    constexpr uint32_t FRACTION_TO_8BIT_SHIFT = 8;
    constexpr uint8_t RGB_COLOR_DEPTH = 3;
    constexpr uint32_t ADJACENT_PIXEL_OFFSET = 1;

    // Tolak penyangga atau dimensi tidak valid
    if (!input || !output ||
        lebarMasukan < MIN_VALID_DIMENSION || tinggiMasukan < MIN_VALID_DIMENSION ||
        lebarKeluaran < MIN_VALID_DIMENSION || tinggiKeluaran < MIN_VALID_DIMENSION ||
        warnaKedalaman < MIN_VALID_COLOR_DEPTH) {
        return;
    }

    // Path cepat: dimensi identik → salinan langsung
    if (lebarMasukan == lebarKeluaran && tinggiMasukan == tinggiKeluaran) {
        if (input != output) {
            const size_t totalBytes =
                static_cast<size_t>(lebarMasukan) *
                static_cast<size_t>(tinggiMasukan) *
                warnaKedalaman;
            memcpy(output, input, totalBytes); // salinan blok mentah
        }
        return;
    }

    // Compute skala titik tetap skala untuk X/Y
    const uint32_t xStep =
        (static_cast<uint32_t>(lebarMasukan) << FIXED_POINT_SHIFT) /
        static_cast<uint32_t>(lebarKeluaran);
    const uint32_t yStep =
        (static_cast<uint32_t>(tinggiMasukan) << FIXED_POINT_SHIFT) /
        static_cast<uint32_t>(tinggiKeluaran);

    // Indeks piksel sumber terakhir yang valid untuk pencarian bilinear
    const uint32_t maksimum_Y = static_cast<uint32_t>(tinggiMasukan) - ADJACENT_PIXEL_OFFSET;
    const uint32_t maksimum_X = static_cast<uint32_t>(lebarMasukan) - ADJACENT_PIXEL_OFFSET;

    // Langkah byte per baris untuk masukan/keluaran
    const size_t barisDataStride = static_cast<size_t>(lebarMasukan) * warnaKedalaman;
    const size_t keluarBarisDataStride = static_cast<size_t>(lebarKeluaran) * warnaKedalaman;

    const size_t warnaKedalamanSz = warnaKedalaman; // hindari cast berulang

    // Path skala abu-abu tunggal
    if (warnaKedalaman == MIN_VALID_COLOR_DEPTH) {
        uint32_t yPosisi = 0;
        for (int i = 0; i < tinggiKeluaran; ++i) {
            const uint32_t yL = yPosisi >> FIXED_POINT_SHIFT; // baris sumber rendah
            const uint32_t yFrac8 =
                (yPosisi & FIXED_POINT_MASK) >> FRACTION_TO_8BIT_SHIFT; // pecahan vertikal
            uint32_t yH = yL + ADJACENT_PIXEL_OFFSET;
            yH = (yH > maksimum_Y) ? maksimum_Y : yH; // baris tinggi klem

            const uint8_t* barisDataL = input + static_cast<size_t>(yL) * barisDataStride;
            const uint8_t* barisDataH = input + static_cast<size_t>(yH) * barisDataStride;
            uint8_t* keluarBarisData = output + static_cast<size_t>(i) * keluarBarisDataStride;

            uint32_t xPosisi = 0;
            for (int j = 0; j < lebarKeluaran; ++j) {
                const uint32_t xL = xPosisi >> FIXED_POINT_SHIFT; // col sumber rendah
                const uint32_t xFrac8 =
                    (xPosisi & FIXED_POINT_MASK) >> FRACTION_TO_8BIT_SHIFT; // fraksi horisontal
                uint32_t xH = xL + ADJACENT_PIXEL_OFFSET;
                xH = (xH > maksimum_X) ? maksimum_X : xH; // klem col tinggi

                // Empat sampel skala abu-abu tetangga
                const uint8_t* pLL = barisDataL + xL;
                const uint8_t* pLH = barisDataL + xH;
                const uint8_t* pHL = barisDataH + xL;
                const uint8_t* pHH = barisDataH + xH;

                keluarBarisData[j] = interpolatePixel(
                    *pLL, *pLH, *pHL, *pHH, xFrac8, yFrac8); // contoh bilinear

                xPosisi += xStep; // maju posisi horizontal
            }
            yPosisi += yStep; // majukan posisi vertikal
        }
    }
    // Path RGB 3-channel dengan increments penunjuk teroptimasi
    else if (warnaKedalaman == RGB_COLOR_DEPTH) {
        uint32_t yPosisi = 0;

        for (int i = 0; i < tinggiKeluaran; ++i) {
            const uint32_t yL = yPosisi >> FIXED_POINT_SHIFT;
            const uint32_t yFrac8 =
                (yPosisi & FIXED_POINT_MASK) >> FRACTION_TO_8BIT_SHIFT;

            uint32_t yH = yL + ADJACENT_PIXEL_OFFSET;
            yH = (yH > maksimum_Y) ? maksimum_Y : yH;

            const uint8_t* barisDataL = input + static_cast<size_t>(yL) * barisDataStride;
            const uint8_t* barisDataH = input + static_cast<size_t>(yH) * barisDataStride;
            uint8_t* keluarBarisData = output + static_cast<size_t>(i) * keluarBarisDataStride;

            uint32_t xPosisi = 0;

            for (int j = 0; j < lebarKeluaran; ++j) {
                const uint32_t xL = xPosisi >> FIXED_POINT_SHIFT;
                const uint32_t xFrac8 =
                    (xPosisi & FIXED_POINT_MASK) >> FRACTION_TO_8BIT_SHIFT;

                uint32_t xH = xL + ADJACENT_PIXEL_OFFSET;
                xH = (xH > maksimum_X) ? maksimum_X : xH;

                // Benar LL/HL penunjuk (didasarkan pada xL)
                const uint8_t* pLL = barisDataL + static_cast<size_t>(xL) * RGB_COLOR_DEPTH;
                const uint8_t* pHL = barisDataH + static_cast<size_t>(xL) * RGB_COLOR_DEPTH;

                // Benar LH/HH penunjuk (didasarkan pada xH)
                const uint8_t* pLH = barisDataL + static_cast<size_t>(xH) * RGB_COLOR_DEPTH;
                const uint8_t* pHH = barisDataH + static_cast<size_t>(xH) * RGB_COLOR_DEPTH;

                uint8_t* pKeluar = keluarBarisData + static_cast<size_t>(j) * RGB_COLOR_DEPTH;

                // Penjemuan bilinear Per-channel
                pKeluar[0] = interpolatePixel(pLL[0], pLH[0], pHL[0], pHH[0], xFrac8, yFrac8); // R
                pKeluar[1] = interpolatePixel(pLL[1], pLH[1], pHL[1], pHH[1], xFrac8, yFrac8); // G
                pKeluar[2] = interpolatePixel(pLL[2], pLH[2], pHL[2], pHH[2], xFrac8, yFrac8); // B

                xPosisi += xStep;
            }

            yPosisi += yStep;
        }
    }
    // Path multi kanal generik untuk warnaDapt sewenang-wenang
    else {
        uint32_t yPosisi = 0;
        for (int i = 0; i < tinggiKeluaran; ++i) {
            const uint32_t yL = yPosisi >> FIXED_POINT_SHIFT;
            const uint32_t yFrac8 =
                (yPosisi & FIXED_POINT_MASK) >> FRACTION_TO_8BIT_SHIFT;
            uint32_t yH = yL + ADJACENT_PIXEL_OFFSET;
            yH = (yH > maksimum_Y) ? maksimum_Y : yH;

            const uint8_t* barisDataL = input + static_cast<size_t>(yL) * barisDataStride;
            const uint8_t* barisDataH = input + static_cast<size_t>(yH) * barisDataStride;
            uint8_t* keluarBarisData = output + static_cast<size_t>(i) * keluarBarisDataStride;

            uint32_t xPosisi = 0;
            for (int j = 0; j < lebarKeluaran; ++j) {
                const uint32_t xL = xPosisi >> FIXED_POINT_SHIFT;
                const uint32_t xFrac8 =
                    (xPosisi & FIXED_POINT_MASK) >> FRACTION_TO_8BIT_SHIFT;
                uint32_t xH = xL + ADJACENT_PIXEL_OFFSET;
                xH = (xH > maksimum_X) ? maksimum_X : xH;

                // Ofset byte untuk piksel multi kanal
                const size_t xL_off = static_cast<size_t>(xL) * warnaKedalamanSz;
                const size_t xH_off = static_cast<size_t>(xH) * warnaKedalamanSz;
                const size_t j_off = static_cast<size_t>(j) * warnaKedalamanSz;

                // Empat piksel multi kanal di sebelah
                const uint8_t* pLL = barisDataL + xL_off;
                const uint8_t* pLH = barisDataL + xH_off;
                const uint8_t* pHL = barisDataH + xL_off;
                const uint8_t* pHH = barisDataH + xH_off;

                // Interpolasi setiap saluran secara independen
                for (size_t kanal = 0; kanal < warnaKedalamanSz; ++kanal) {
                    keluarBarisData[j_off + kanal] = interpolatePixel(
                        pLL[kanal], pLH[kanal], pHL[kanal], pHH[kanal], xFrac8, yFrac8);
                }
                xPosisi += xStep;
            }
            yPosisi += yStep;
        }
    }
}

static void rgbToGray(uint8_t* buffer, int width, int height) {
  // ubah buffer rgb ke grayscale di tempat
  if (width <= 0 || height <= 0 || buffer == nullptr) {
    return;
  }

  // Koefisien Luminance untuk RGB. 
  // Jumlah koefisien 256 sehingga pembagian dapat dilakukan dengan menggeser 8 bit ke kanan.
  static constexpr uint8_t LUMINANCE_COEFF_R = 77;
  static constexpr uint8_t LUMINANCE_COEFF_G = 150;
  static constexpr uint8_t LUMINANCE_COEFF_B = 29;

  size_t total_PikselTotal = (size_t)width * (size_t)height;
  size_t i = 0;

  // Proses 4 piksel pada suatu waktu
  for (; i + 3 < total_PikselTotal; i += 4) {
    size_t index = i * 3;
    // Hitung nilai skala abu-abu menggunakan rumus luminance
    buffer[i]     = (uint8_t)(((LUMINANCE_COEFF_R * buffer[index])     + (LUMINANCE_COEFF_G * buffer[index + 1]) + (LUMINANCE_COEFF_B * buffer[index + 2])) >> 8);
    buffer[i + 1] = (uint8_t)(((LUMINANCE_COEFF_R * buffer[index + 3]) + (LUMINANCE_COEFF_G * buffer[index + 4]) + (LUMINANCE_COEFF_B * buffer[index + 5])) >> 8);
    buffer[i + 2] = (uint8_t)(((LUMINANCE_COEFF_R * buffer[index + 6]) + (LUMINANCE_COEFF_G * buffer[index + 7]) + (LUMINANCE_COEFF_B * buffer[index + 8])) >> 8);
    buffer[i + 3] = (uint8_t)(((LUMINANCE_COEFF_R * buffer[index + 9]) + (LUMINANCE_COEFF_G * buffer[index + 10]) + (LUMINANCE_COEFF_B * buffer[index + 11])) >> 8);
  }

  // Proses sisa piksel
  for (; i < total_PikselTotal; ++i) {
    size_t index = i * 3;
    // Hitung nilai skala abu-abu menggunakan rumus luminance
    buffer[i] = (uint8_t)(((LUMINANCE_COEFF_R * buffer[index]) + (LUMINANCE_COEFF_G * buffer[index + 1]) + (LUMINANCE_COEFF_B * buffer[index + 2])) >> 8);
  }
}

#if INCLUDE_TINYML
static uint8_t* tinyMlKiniTampungan = nullptr;

static int getImageData(size_t ofset, size_t length, float *keluar_Penunjuk) {
  // salin ke fitur dalam skala abu-abu atau RGB dengan uint32_t casts untuk mencegah signed integer overflow
  size_t pikselTunggalPenunjuk = ofset * warnaKedalaman;
  size_t keluar_Penunjuk_Indeks = 0;
  while (keluar_Penunjuk_Indeks < length) {
    keluar_Penunjuk[keluar_Penunjuk_Indeks++] = (warnaKedalaman == RGB888_BYTES)  
      ? (float)(((uint32_t)tinyMlKiniTampungan[pikselTunggalPenunjuk] << 16) + ((uint32_t)tinyMlKiniTampungan[pikselTunggalPenunjuk + 1] << 8) + tinyMlKiniTampungan[pikselTunggalPenunjuk + 2])
      : (float)(((uint32_t)tinyMlKiniTampungan[pikselTunggalPenunjuk] << 16) + ((uint32_t)tinyMlKiniTampungan[pikselTunggalPenunjuk] << 8) + tinyMlKiniTampungan[pikselTunggalPenunjuk]);  
    pikselTunggalPenunjuk += warnaKedalaman;
  } 
  return 0;
}

static bool tinyMLclassify(size_t RESIZE_DIM) {
  // ubah data masukan ke format yang sesuai
  bool keluar = false;
  uint32_t dWaktu = millis(); 
  // kurangi ukuran bitmap ke yang diperlukan oleh klasifikasi dan salin ke fitur sebagai grayscale atau RGB
  if (RESIZE_DIM != EI_CLASSIFIER_INPUT_WIDTH) {
    size_t sementaraUkuranData = EI_CLASSIFIER_INPUT_WIDTH * EI_CLASSIFIER_INPUT_HEIGHT * warnaKedalaman;
    size_t maksimumDiizinkanUkuranData = RESIZE_DIM * RESIZE_DIM * warnaKedalaman;
    if (sementaraUkuranData > maksimumDiizinkanUkuranData) {
      LOG_ERR("TinyML resize buffer exceeds motion detection buffer size");
      return false;
    }
    uint8_t* sementaraTampungan = (uint8_t*)ps_malloc(sementaraUkuranData);
    if (sementaraTampungan == nullptr) {
      LOG_ERR("Failed to allocate TinyML temp buffer");
      return false;
    }
    rescaleImage(tinyMlKiniTampungan, RESIZE_DIM, RESIZE_DIM, sementaraTampungan, EI_CLASSIFIER_INPUT_WIDTH, EI_CLASSIFIER_INPUT_HEIGHT, warnaKedalaman);
    memcpy(tinyMlKiniTampungan, sementaraTampungan, sementaraUkuranData);
    free(sementaraTampungan);
  }
  signal_t features_signal;
  features_signal.total_length = EI_CLASSIFIER_INPUT_WIDTH * EI_CLASSIFIER_INPUT_HEIGHT;
  features_signal.get_data = &getImageData;

  // Jalankan klasifikasi
  ei_impulse_result_t hasilAkhir = { 0 };
  EI_IMPULSE_ERROR hasilOperasi = run_classifier(&features_signal, &hasilAkhir, false);
  if (hasilOperasi == EI_IMPULSE_OK) {
    if (hasilAkhir.classification[0].value > mlProbabilitas) {
      keluar = true; // kecocokan klasifikasi yang cukup, jadi tetap deteksi gerak
      if (dbgVerbose) {
        LOG_VRB("Prob: %0.2f, Timing: DSP %d ms, inference %d ms, anomaly %d ms", 
        hasilAkhir.classification[0].value, hasilAkhir.timing.dsp, hasilAkhir.timing.classification, hasilAkhir.timing.anomaly);
        char keluaranAkhir[200] = {0};
        char* keluarPenunjuk = keluaranAkhir; // ▪ Bolt optimisasi: penunjuk trek untuk mencegah OUGN^2) strlen overhead
        size_t sisa = sizeof(keluaranAkhir);
        for (uint16_t i = 0; i < EI_CLASSIFIER_LABEL_COUNT; i++) {
          int n = snprintf(keluarPenunjuk, sisa, "%s: %.2f, ", ei_classifier_inferencing_categories[i], hasilAkhir.classification[i].value);
          if (n > 0 && (size_t)n < sisa) { 
            keluarPenunjuk += n; 
            sisa -= n; 
          } else break;
        }
        LOG_VRB("Predictions - %s in %ums", keluaranAkhir, millis() - dWaktu);
      } 
    } 
  } else LOG_WRN("Failed to run classifier (%d)", hasilOperasi);
  return keluar;
}
#endif

// Ukuran blok yang dapat dikonfigurasi untuk deteksi gerak (1x1, 2x2, 4x4, dsb.)
uint8_t deteksiBlokUkuranData = 1;

// Hasil analisis gerak penyimpanan: jumlah piksel berubah, ambang pergerakan, dan tingkat cahaya ambient.
struct MotionAnalysisResult {
    int changeCount;
    int moveThreshold;
    uint32_t lightLevel;
};

// Menganalisa bingkai untuk gerak dan cahaya dengan membandingkan penyangga piksel kini dan sebelumnya.
static bool checkedImageBytes(size_t width, size_t height, size_t bitaPerPikselTunggal, size_t& hasilAkhir) {
    if (bitaPerPikselTunggal == 0 || (width != 0 && height > SIZE_MAX / width)) return false;
    const size_t pikselTotal = width * height;
    if (pikselTotal > SIZE_MAX / bitaPerPikselTunggal) return false;
    hasilAkhir = pikselTotal * bitaPerPikselTunggal;
    return true;
}

// Fungsi pembantu untuk menggambar visualisasi debug bagi sebuah blok gerak
static inline void drawDebugBlock(
    uint8_t* __restrict changeMap,
    size_t RESIZE_DIM,
    size_t by, size_t blokAkhirY,
    size_t bx, size_t blokAkhirX,
    uint8_t base, uint8_t lapisan)
{
    for (size_t y = by; y < blokAkhirY; ++y) {
        size_t barisDataPetaIndeks = y * RESIZE_DIM * RGB888_BYTES;
        for (size_t x = bx; x < blokAkhirX; ++x) {
            size_t petaIndeks = barisDataPetaIndeks + (x * RGB888_BYTES);
            changeMap[petaIndeks]   = base;
            changeMap[petaIndeks+1] = base;
            changeMap[petaIndeks+2] = base | lapisan;
        }
    }
}

static MotionAnalysisResult analyzeMotionFrame(
    const uint8_t* __restrict currBuff, 
    const uint8_t* __restrict prevBuff, 
    size_t kiniTampunganUkuranData, 
    uint8_t warnaKedalaman, 
    size_t RESIZE_DIM, 
    size_t RESIZE_DIM_SQ,
    uint8_t* __restrict changeMap
#if INCLUDE_NEW_JPG
    , uint8_t* __restrict jpgBuf
#endif
) {
    MotionAnalysisResult hasilOperasi = {0, 0, 0}; // Inisialisasi struktur hasil ke nol
    size_t dibutuhkanMasukanBita = 0;
    if (currBuff == nullptr || prevBuff == nullptr ||
        !checkedImageBytes(RESIZE_DIM, RESIZE_DIM, warnaKedalaman, dibutuhkanMasukanBita) ||
        kiniTampunganUkuranData < dibutuhkanMasukanBita) {
        LOG_ERR("motionDetect: invalid motion buffers");
        return hasilOperasi;
    }

    uint32_t lux = 0; // Akumulator untuk perhitungan tingkat cahaya mentah
    int changeCount = 0; // Counter untuk blok melebihi batas perubahan
    
    size_t ukuranDataBlok = deteksiBlokUkuranData;
    if (ukuranDataBlok < 1) {
        ukuranDataBlok = 1; // Paksakan ukuran minimum blok
    }

    // Menghitung jumlah blok total untuk skala batas secara benar
    size_t blokTotalX = (RESIZE_DIM + ukuranDataBlok - 1) / ukuranDataBlok;
    size_t blokTotalY = (RESIZE_DIM + ukuranDataBlok - 1) / ukuranDataBlok;
    size_t blokTotalTotal = blokTotalX * blokTotalY;

    size_t amanModeJumlahZona = (deteksiJumlahZona > 0) ? deteksiJumlahZona : 1; // Jatuh kembali ke 1 band jika tidak terdefinisi
    
    // Indikasi pita Clamp untuk mencegah arus bawah dan akses keluar dari batas
    size_t jalurAwal = (deteksiAwalJalur > 0) ? deteksiAwalJalur : 1; // Baku ke band pertama
    size_t jalurAkhir = (deteksiAkhirJalur > 0) ? deteksiAkhirJalur : amanModeJumlahZona; // Baku ke band terakhir
    if (jalurAwal > amanModeJumlahZona) jalurAwal = amanModeJumlahZona; // Penjepit awal ke band maksimal
    if (jalurAkhir > amanModeJumlahZona) jalurAkhir = amanModeJumlahZona; // Akhir pita maksimal
    if (jalurAwal > jalurAkhir) jalurAwal = jalurAkhir; // Pastikan jangkauan yang valid

    // Set wilayah horizontal dari bunga dalam image (kordinat 2D Y)
    size_t yAwal = (RESIZE_DIM * (jalurAwal - 1) / amanModeJumlahZona);
    size_t yAkhir = (RESIZE_DIM * jalurAkhir / amanModeJumlahZona);
    
    // Clam ROI terikat pada dimensi gambar
    if (yAwal > RESIZE_DIM) yAwal = RESIZE_DIM;
    if (yAkhir > RESIZE_DIM) yAkhir = RESIZE_DIM;
    if (yAwal > yAkhir) yAwal = yAkhir;

    // Ambang batas adalah persentase dari BLOCKS total, memastikan kepekaan fisik yang konsisten
    hasilOperasi.moveThreshold = std::max(1, (int)((blokTotalTotal * (11.0f - nilaiGerak)) / 100.0f));

    // Pra-kalkulasi titik tetap perkalian untuk tingkat cahaya normalisasi (tanpa titik pecahan atas)
    constexpr uint8_t FP_SHIFT = 24; // Titik pecahan tetap
    uint32_t pengaliCahaya = 0; // Pengali untuk mengubah lux mentah ke persentase
    if (RESIZE_DIM_SQ > 0 && RESIZE_DIM_SQ <= SIZE_MAX / 255U) {
        const uint32_t divisor =
            static_cast<uint32_t>(RESIZE_DIM_SQ * 255U);
        pengaliCahaya = (100U << FP_SHIFT) / divisor;
    }

    bool apakahDebug = debugGerakan && (changeMap != nullptr); // Flag menunjukkan apakah visualisasi debug aktif

    // Set gambar tampilan untuk pelacakan gerak debug
    if (warnaKedalaman == GRAYSCALE_BYTES) { 
        // --- PATH GRAYSCALE --- (8-bit per pemroses piksel)
        for (size_t by = 0; by < RESIZE_DIM; by += ukuranDataBlok) {
            size_t blokAkhirY = (by + ukuranDataBlok < RESIZE_DIM) ? (by + ukuranDataBlok) : RESIZE_DIM;
            bool masukROI = (by >= yAwal && by < yAkhir);
            
            for (size_t bx = 0; bx < RESIZE_DIM; bx += ukuranDataBlok) {
                size_t blokAkhirX = (bx + ukuranDataBlok < RESIZE_DIM) ? (bx + ukuranDataBlok) : RESIZE_DIM;
                
                // Pre-kalkulasi invarian blok metrik
                const size_t pikselTotalMasukBlok = (blokAkhirY - by) * (blokAkhirX - bx);
                if (pikselTotalMasukBlok == 0) continue;

                uint32_t sad = 0; // Jumlah Perbedaan Absolute untuk blok
                uint32_t jumlahNilaiKini = 0;
                
                for (size_t y = by; y < blokAkhirY; ++y) {
                    const uint8_t* barisDataKini = currBuff + y * RESIZE_DIM;
                    const uint8_t* barisDataSebelumnya = prevBuff + y * RESIZE_DIM;
                    for (size_t x = bx; x < blokAkhirX; ++x) {
                        const uint8_t pikselKini = barisDataKini[x];
                        const uint8_t pikselSebelumnya = barisDataSebelumnya[x];
                        jumlahNilaiKini += pikselKini;

                        // Perhitungan perbedaan mutlak teroptimasi
                        sad += (pikselKini > pikselSebelumnya) ? (pikselKini - pikselSebelumnya) : (pikselSebelumnya - pikselKini);
                    }
                }
                
                lux += jumlahNilaiKini; // Tambahkan total jumlah blok ke lux
                uint16_t rataRataKini = (uint16_t)(jumlahNilaiKini / pikselTotalMasukBlok);
                
                // Bandingkan SAD terhadap ambang skala untuk mencegah pembatalan
                bool apakahBerubah = (sad > (uint32_t)deteksiPerubahanAmbang * pikselTotalMasukBlok);
                
                if (masukROI) {
                    if (apakahBerubah) {
                        changeCount++; // Tingkatkan kondisional eksplisit per blok
                        if (apakahDebug) {
                            drawDebugBlock(changeMap, RESIZE_DIM, by, blokAkhirY, bx, blokAkhirX, 0, 0xFF);
                        }
                    } else if (apakahDebug) {
                        drawDebugBlock(changeMap, RESIZE_DIM, by, blokAkhirY, bx, blokAkhirX, (uint8_t)rataRataKini, 0x00);
                    }
                } else if (apakahDebug) {
                    uint8_t topeng = apakahBerubah ? 0xFF : 0x00;
                    uint8_t not_Topeng = ~topeng;
                    uint8_t base = (uint8_t)(rataRataKini & not_Topeng);
                    uint8_t lapisan = 80 & topeng; // Tampilkan perubahan piksel yang tidak aktif sebagai warna merah gelap dalam gambar changeMap
                    drawDebugBlock(changeMap, RESIZE_DIM, by, blokAkhirY, bx, blokAkhirX, base, lapisan);
                }
            }
        }
    } else {
        // --- RGB888 PATH --- (24-bit RG B image pemrosesan)
        for (size_t by = 0; by < RESIZE_DIM; by += ukuranDataBlok) {
            size_t blokAkhirY = (by + ukuranDataBlok < RESIZE_DIM) ? (by + ukuranDataBlok) : RESIZE_DIM;
            bool masukROI = (by >= yAwal && by < yAkhir);
            
            for (size_t bx = 0; bx < RESIZE_DIM; bx += ukuranDataBlok) {
                size_t blokAkhirX = (bx + ukuranDataBlok < RESIZE_DIM) ? (bx + ukuranDataBlok) : RESIZE_DIM;
                
                // Pre-kalkulasi invarian blok metrik
                const size_t pikselTotalMasukBlok = (blokAkhirY - by) * (blokAkhirX - bx);
                if (pikselTotalMasukBlok == 0) continue;

                uint32_t sad = 0; // Jumlah Perbedaan Absolute untuk blok
                uint32_t blokKiniRgbJumlahNilai = 0;
                
                for (size_t y = by; y < blokAkhirY; ++y) {
                    const uint8_t* barisDataKini = currBuff + y * RESIZE_DIM * RGB888_BYTES;
                    const uint8_t* barisDataSebelumnya = prevBuff + y * RESIZE_DIM * RGB888_BYTES;
                    for (size_t x = bx; x < blokAkhirX; ++x) {
                        const size_t ofset = x * RGB888_BYTES;
                        const uint32_t jumlahNilaiKini = static_cast<uint32_t>(barisDataKini[ofset]) +
                                                 barisDataKini[ofset + 1] + barisDataKini[ofset + 2];
                        const uint32_t jumlahNilaiSebelumnya = static_cast<uint32_t>(barisDataSebelumnya[ofset]) +
                                                 barisDataSebelumnya[ofset + 1] + barisDataSebelumnya[ofset + 2];
                        const uint16_t pikselKini = static_cast<uint16_t>((jumlahNilaiKini * 21846U) >> 16);
                        const uint16_t pikselSebelumnya = static_cast<uint16_t>((jumlahNilaiSebelumnya * 21846U) >> 16);

                        blokKiniRgbJumlahNilai += jumlahNilaiKini;

                        // Perhitungan perbedaan mutlak teroptimasi
                        sad += (pikselKini > pikselSebelumnya) ? (pikselKini - pikselSebelumnya) : (pikselSebelumnya - pikselKini);
                    }
                }
                
                lux += (blokKiniRgbJumlahNilai * 21846U) >> 16; // Tambahkan total jumlah blok skala ke lux
                uint16_t rataRataKini = (uint16_t)(((blokKiniRgbJumlahNilai / pikselTotalMasukBlok) * 21846U) >> 16);
                
                // Bandingkan SAD terhadap ambang skala untuk mencegah pembatalan
                bool apakahBerubah = (sad > (uint32_t)deteksiPerubahanAmbang * pikselTotalMasukBlok);
                
                if (masukROI) {
                    if (apakahBerubah) {
                        changeCount++; // Tingkatkan kondisional eksplisit per blok
                        if (apakahDebug) {
                            drawDebugBlock(changeMap, RESIZE_DIM, by, blokAkhirY, bx, blokAkhirX, 0, 0xFF);
                        }
                    } else if (apakahDebug) {
                        drawDebugBlock(changeMap, RESIZE_DIM, by, blokAkhirY, bx, blokAkhirX, (uint8_t)rataRataKini, 0x00);
                    }
                } else if (apakahDebug) {
                    uint8_t topeng = apakahBerubah ? 0xFF : 0x00;
                    uint8_t not_Topeng = ~topeng;
                    uint8_t base = (uint8_t)(rataRataKini & not_Topeng);
                    uint8_t lapisan = 80 & topeng; // Tampilkan perubahan piksel yang tidak aktif sebagai warna merah gelap dalam gambar changeMap
                    drawDebugBlock(changeMap, RESIZE_DIM, by, blokAkhirY, bx, blokAkhirX, base, lapisan);
                }
            }
        }
    }

    hasilOperasi.changeCount = changeCount; // Menyimpan jumlah perubahan akhir pada hasilnya
    
    // Perhitungan titik-tetap
    // Terapkan penambah dan putaran ke bilangan bulat terdekat melalui penambahan setengah-ULP sebelum bergeser, atau Fallback untuk gambar dimensi nol
    hasilOperasi.lightLevel = (RESIZE_DIM_SQ > 0) ? (lux * pengaliCahaya + (1U << (FP_SHIFT - 1))) >> FP_SHIFT : 0;
    
    if (debugGerakan && changeMap && jpegGerakan != nullptr && !gerakanJpegPanjang) {
        uint32_t dWaktu = millis(); // Mulai waktu untuk pencatatan kinerja
#if INCLUDE_NEW_JPG
        if (jpgBuf != nullptr) {
            gerakanJpegPanjang = rgb2jpg(changeMap, RESIZE_DIM, RESIZE_DIM, JPEG_QUAL, jpgBuf); // Enkodekan menggunakan API JPEG baru
            if (gerakanJpegPanjang == 0) {
                LOG_WRN("motionDetect: encode() failed");
            } else if (gerakanJpegPanjang <= 32 * 1024) {
                memcpy(jpegGerakan, jpgBuf, gerakanJpegPanjang); // Salin ke penyangga global bila dalam batas ukuran
            } else {
                LOG_WRN("motionDetect: JPEG too large (%u bytes)", (unsigned)gerakanJpegPanjang);
                gerakanJpegPanjang = 0; // Tolak muatan yang terlalu besar
            }
        } else {
            LOG_WRN("motionDetect: JPEG workspace unavailable");
        }
#else
            uint8_t* jpg_Wadah = nullptr;
            size_t perubahanPetaUkuranData = RESIZE_DIM_SQ * RGB888_BYTES;
            // Enkode menggunakan igity ft2jpg API
            if (!fmt2jpg(changeMap, perubahanPetaUkuranData, RESIZE_DIM, RESIZE_DIM, PIXFORMAT_RGB888, JPEG_QUAL, &jpg_Wadah, &gerakanJpegPanjang)) {
                LOG_WRN("motionDetect: fmt2jpg() failed"); 
                gerakanJpegPanjang = 0;
            } else if (jpegGerakan != nullptr) {
                if (gerakanJpegPanjang <= 32 * 1024) {
                    memcpy(jpegGerakan, jpg_Wadah, gerakanJpegPanjang); 
                } else {
                    LOG_WRN("motionDetect: JPEG too large (%u bytes)", (unsigned)gerakanJpegPanjang);
                    gerakanJpegPanjang = 0;
                }
            } else gerakanJpegPanjang = 0;
            free(jpg_Wadah); // Rilis penyangga sementara dialokasikan oleh ft2jpg
            jpg_Wadah = nullptr;
#endif
        if (gerakanJpegPanjang > 0) {
            xSemaphoreGive(semaforGerakan); // Sinyal konsumen thread bahwa bingkai debug baru siap
        }
        LOG_VRB("Created changeMap JPEG %d bytes in %lums", 
                (int)gerakanJpegPanjang, 
                (unsigned long)(millis() - dWaktu)); // Durasi pengkodean log
    }
    
    return hasilOperasi; // Hasil analisis penduduk kembali
}

// Struktur negara unified untuk checkMotion untuk mengurangi tekanan register dan meningkatkan cache lokalitas.
// Ruas diperintahkan berdasarkan ukuran (4-byte, 2-byt, 1-bytes) dan kemudian dengan urutan akses pertama.
struct MotionCheckState { 
    // Ruas 4-byte (dipesan oleh akses pertama) 
    size_t RESIZE_DIM;           // Menyimpan lebar dan tinggi target untuk bit deteksi gerak yang diubah.
    uint32_t motionCnt;          // Menghitung jumlah bingkai berturut-turut yang mengandung gerakan terdeteksi.
    int sampleWidth;             // Menyimpan lebar gambar yang dikecilkan sebelum operasi pengukuran akhir.
    int sampleHeight;            // Menyimpan tinggi gambar yang digemparkan sebelum operasi pengukuran akhir.
    uint8_t* rgbBuf;             // Menunjuk ke penyangga memori yang menyimpan gambar RGB yang didekode pertama.
    uint8_t* currBuff;           // Menunjuk ke penyangga memori yang menyimpan bingkai ukuran ulang saat ini untuk perbandingan.
    uint8_t* prevBuff;           // Menunjuk ke penyangga memori yang menyimpan bingkai mempertimbangkan sebelumnya untuk perbandingan.
    uint8_t* changeMap;          // Menunjuk ke penyangga memori yang menyimpan peta debug visual dari perubahan piksel.
#if INCLUDE_NEW_JPG 
    uint8_t* jpgBuf;             // Menunjuk ke penyangga memori area kerja untuk enkoder JPEG.
    esp_jpeg_stream jpegHandle;  // Menyimpan pegangan dan data negara untuk arus JPEG ESP32.
#endif 

    // Ruas 2-byte (dipesan oleh akses pertama) 
    uint16_t reducer;            // Menyimpan faktor pengurangan bingkai dari konfigurasi kamera.

    // 1-byte fields (dipesan oleh akses pertama) 
    bool isInitialized;          // Menandakan apakah struktur negara dan penyangga memori sepenuhnya dialokasikan.
    uint8_t fsizePtrPrev;        // Menyimpan indeks ukuran bingkai kamera sebelumnya untuk mendeteksi perubahan resolusi.
    uint8_t scaling;             // Menyimpan faktor skala perangkat keras yang diterapkan oleh sensor kamera.
    uint8_t downsize;            // Menyimpan total faktor penampakan yang diterapkan pada gambar kamera.
    uint8_t lastColorDepth;      // Menyimpan kedalaman warna dari bingkai yang telah diproses sebelumnya.
    bool lastDbgMotion;          // Menyimpan keadaan dari bendera debug gerak dari bingkai sebelumnya.
    bool previousFrameValid;     // Menentukan apakah penyangga bingkai sebelumnya berisi data yang valid untuk perbandingan.
};

// Mengevaluasi status gerak dan tingkat cahaya dengan membandingkan bingkai kamera saat ini dengan keadaan sebelumnya.
bool checkMotion(camera_fb_t* penampungBingkai, bool statusDataGerakan, bool cahayaTingkatKhusus) {
    // periksa perbedaan antara gambar sekarang dan sebelumnya (latar belakang subtract)
    // ubah gambar dari JPEG ke RGB888 yang lebih kecil atau 8 bitmap skala abu-abu bit
    static MotionCheckState state; // Nol-inisialisasi secara baku
    
    if (!state.isInitialized) {
        state.RESIZE_DIM = 96;
        state.fsizePtrPrev = 255;
        if (ESP.getPsramSize() < 3 * ONEMEG) state.RESIZE_DIM = 64; // sebaliknya PSRAM tidak cukup (isu #706)
        
        // penyangga debug pra-alokasi untuk mencegah fragmentasi PSRAM (pooling)
        constexpr size_t MAX_RESIZE_DIM = 96;
        constexpr size_t MAX_CHANGE_MAP_SIZE = MAX_RESIZE_DIM * MAX_RESIZE_DIM * RGB888_BYTES; // 27,648 byte
        
        state.changeMap = (uint8_t*)ps_malloc(MAX_CHANGE_MAP_SIZE);
        if (!state.changeMap) {
            LOG_ERR("Failed to pre-allocate changeMap pool");
        }

#if INCLUDE_NEW_JPG
        state.jpgBuf = (uint8_t*)ps_malloc(32 * 1024);
        if (!state.jpgBuf) {
            LOG_ERR("Failed to pre-allocate jpgBuf pool");
        }
#endif
        if (jpegGerakan == nullptr) {
            jpegGerakan = (uint8_t*)ps_malloc(32 * 1024);
            if (!jpegGerakan) {
                LOG_ERR("Failed to pre-allocate motionJpeg pool");
            }
        }
        
        state.isInitialized = true;
    }
    
    size_t RESIZE_DIM_SQ = state.RESIZE_DIM * state.RESIZE_DIM; // piksel dalam bitmap
    if (fsizePenunjuk > FRAMESIZE_SXGA) return false; // Batalkan bila ukuran bingkai indeks tidak valid
    
    uint32_t dWaktu = millis(); // Mulai waktu untuk pencatatan kinerja
    
    if (state.rgbBuf == nullptr) {
        state.rgbBuf = (uint8_t*)heap_caps_aligned_calloc(
            16, 1, 
            dataBingkai[FRAMESIZE_SXGA].frameWidth * dataBingkai[FRAMESIZE_SXGA].frameHeight * RGB888_BYTES / 8, 
            MALLOC_CAP_SPIRAM 
        );
        if (state.rgbBuf == nullptr) {
            LOG_ERR("Failed to allocate rgbBuf");
            return statusDataGerakan; 
        }
    }
    
    // menghitung parameter untuk ukuran cuplikan ketika resolusi berubah
    if (fsizePenunjuk != state.fsizePtrPrev) {
        state.fsizePtrPrev = fsizePenunjuk;
        state.scaling = dataBingkai[fsizePenunjuk].scaleFactor; 
        state.reducer = dataBingkai[fsizePenunjuk].sampleRate; 
        state.downsize = (1 << state.scaling) * state.reducer; 
        state.sampleWidth = dataBingkai[fsizePenunjuk].frameWidth / state.downsize; 
        state.sampleHeight = dataBingkai[fsizePenunjuk].frameHeight / state.downsize; 
        
#if INCLUDE_NEW_JPG
        jpg2rgbClose(&state.jpegHandle); 
        jpgReduce(penampungBingkai->width, penampungBingkai->height, state.downsize, &state.sampleWidth, &state.sampleHeight); 
        if (!jpg2rgbOpen(&state.jpegHandle, state.sampleWidth, state.sampleHeight)) return statusDataGerakan; 
#endif
    }

#if INCLUDE_NEW_JPG
    if (!jpg2rgb(&state.jpegHandle, penampungBingkai->buf, penampungBingkai->len, state.rgbBuf)) {
        return statusDataGerakan; 
    }
#else
    if (!jpg2rgb((uint8_t*)penampungBingkai->buf, penampungBingkai->len, state.rgbBuf, state.scaling)) {
        return statusDataGerakan; 
    }
#endif

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 3, 0)
    if (warnaKedalaman == GRAYSCALE_BYTES) {
        rgbToGray(state.rgbBuf, state.sampleWidth, state.sampleHeight); 
    }
#endif
    LOG_VRB("JPEG to rescaled %s bitmap conversion %u bytes in %lums", 
            warnaKedalaman == RGB888_BYTES ? "color" : "grayscale", 
            (unsigned)(state.sampleWidth * state.sampleHeight * warnaKedalaman), 
            (unsigned long)(millis() - dWaktu)); 
#if INCLUDE_DRONE
    // Proses aliran optik di camDrone.cpp
    if (fsizePenunjuk == 3 || fsizePenunjuk == 17 || fsizePenunjuk == 22) {
      LOG_WRN("Frame type %s is invalid for drone analysis", dataBingkai[fsizePenunjuk].frameSizeStr);
    } else opticalFlow(state.rgbBuf, state.sampleWidth, state.sampleHeight);
#endif  
  
    // alokasikan ruang penyangga pada heap
    size_t kiniTampunganUkuranData = 0;
    size_t perubahanPetaUkuranData = 0;
    if (!checkedImageBytes(state.RESIZE_DIM, state.RESIZE_DIM, warnaKedalaman, kiniTampunganUkuranData) ||
        !checkedImageBytes(state.RESIZE_DIM, state.RESIZE_DIM, RGB888_BYTES, perubahanPetaUkuranData)) {
        LOG_ERR("motionDetect: image dimensions are too large");
        return statusDataGerakan;
    }
    
    // Penyangga pra-alokasi selama inisialisasi untuk mencegah fragmentasi PSRAM (terlibat).
    // Tidak ada alokasi dinamis atau deallocation dilakukan di sini.
    
    // Reset gerakanJpegPanjang ketika gerakan debug tidak aktif untuk memastikan pengkodean segar waktu berikutnya
    if (!debugGerakan) {
        gerakanJpegPanjang = 0;
    }
    state.lastDbgMotion = debugGerakan; 

    bool kedalamanBerubah = (warnaKedalaman != state.lastColorDepth); 
    bool reallocNeeded = (state.currBuff == nullptr || kedalamanBerubah); 
    
    if (reallocNeeded) {
        if (state.currBuff) free(state.currBuff); 
        if (state.prevBuff) free(state.prevBuff); 
        state.currBuff = nullptr;
        state.prevBuff = nullptr;
        
        state.currBuff = (uint8_t*)ps_malloc(kiniTampunganUkuranData); 
        if (!state.currBuff) {
            LOG_ERR("Failed to allocate currBuff");
            return statusDataGerakan; 
        }
        
        state.prevBuff = (uint8_t*)ps_malloc(kiniTampunganUkuranData); 
        if (!state.prevBuff) {
            LOG_ERR("Failed to allocate prevBuff");
            free(state.currBuff); 
            state.currBuff = nullptr;
            return statusDataGerakan;
        }
        
        state.lastColorDepth = warnaKedalaman; 
    }

    dWaktu = millis(); 
    rescaleImage(state.rgbBuf, state.sampleWidth, state.sampleHeight, state.currBuff, state.RESIZE_DIM, state.RESIZE_DIM, warnaKedalaman);
    LOG_VRB("Bitmap rescale to %u bytes in %lums", 
            (unsigned)kiniTampunganUkuranData, 
            (unsigned long)(millis() - dWaktu));
    if (!state.previousFrameValid || kedalamanBerubah) {
        memcpy(state.prevBuff, state.currBuff, kiniTampunganUkuranData);
        state.previousFrameValid = true;
    }

    dWaktu = millis(); 
    
    MotionAnalysisResult analysis = analyzeMotionFrame(
        state.currBuff, state.prevBuff, kiniTampunganUkuranData, warnaKedalaman, 
        state.RESIZE_DIM, RESIZE_DIM_SQ, state.changeMap
#if INCLUDE_NEW_JPG
        , state.jpgBuf
#endif
    ); 

    lightLevel = analysis.lightLevel; // nilai cahaya sebagai sebuah %
    waktuMalam = isNight(sakelarMalam); 
    
    std::swap(state.currBuff, state.prevBuff); // simpan gambar untuk perbandingan berikutnya
    LOG_VRB("Detected %u changes, threshold %u, light level %u, in %lums", 
            (unsigned)analysis.changeCount, 
            (unsigned)analysis.moveThreshold, 
            (unsigned)lightLevel, 
            (unsigned long)(millis() - dWaktu));
    if (cahayaTingkatKhusus) {
        return false; // tidak ada pemeriksaan gerak, hanya calc tingkat cahaya
    }
    
    if (!debugGerakan) {
        // deteksi gerak normal
        dWaktu = millis(); 
        if (!waktuMalam && analysis.changeCount > analysis.moveThreshold) {
            LOG_VRB("### Change detected");
            state.motionCnt++; // jumlah dari perubahan berturut-turut
            // perlu urutan minimum dari perubahan untuk sinyal pergerakan yang valid
            if (!statusDataGerakan && state.motionCnt >= deteksiGerakanBingkaiTotal) {
                LOG_VRB("***** Motion - START");
                statusDataGerakan = true; // mosi dimulai
#if INCLUDE_TINYML
                // pass gambar ke TinyML untuk klasifikasi
                if (mlGunakan) {
                    tinyMlKiniTampungan = state.currBuff; // Resolve penbayangan: menunjuk penyangga TinyML ke bingkai aktif
                    if (!tinyMLclassify(state.RESIZE_DIM)) {
                        state.motionCnt = 0; // tidak diklasifikasikan, jadi batalkan mosi
                        statusDataGerakan = false; 
                    }
                }
#endif
                dWaktu = millis(); 
#if INCLUDE_MQTT
                if (mqtt_Aktif && state.motionCnt) {
                    snprintf(tampunganJson, JSON_BUFF_LEN, "{\"MOTION\":\"ON\",\"TIME\":\"%s\"}", esp_log_system_timestamp()); 
                    mqttPublish(tampunganJson); 
                    mqttPublishPath("motion", "on"); 
#if INCLUDE_HASIO
                    mqttPublishPath("cmd", "still"); 
#endif
                }
#endif
            } 
        } else {
            state.motionCnt = 0; 
        }
  
        if (statusDataGerakan && !state.motionCnt) {
            // perubahan atau gerak tidak cukup diklasifikasikan
            LOG_VRB("***** Motion - STOP");
            statusDataGerakan = false; // motion dihentikan
#if INCLUDE_MQTT
            if (mqtt_Aktif) {
                snprintf(tampunganJson, JSON_BUFF_LEN, "{\"MOTION\":\"OFF\",\"TIME\":\"%s\"}", esp_log_system_timestamp());
                mqttPublish(tampunganJson);
                mqttPublishPath("motion", "off");
            }
#endif
        } 
        
        if (statusDataGerakan) {
            LOG_VRB("*** Motion - ongoing %lu frames", (unsigned long)state.motionCnt);
        }
    }
  
    if (dbgVerbose) {
        checkMemory(); 
    }
    LOG_VRB("============================"); 
    // statusDataGerakan mengindikasikan apakah gerak sebelumnya sedang berjalan atau tidak
    return waktuMalam ? false : statusDataGerakan; 
}

/*****************************************************************************************************/

#if INCLUDE_NEW_JPG

// Memerlukan pustaka espressif__esp_new_jpeg

static void jpgReduce(int masukLebar, int masukTinggi, uint8_t downsize, int* keluarLebar, int* keluarTinggi) {
  // kecilkan kemudian lebar bulat dan tinggi hingga ke kelipatan terdekat dari 8 ketika mengawetkan rasio aspek
  if (downsize == 0 || masukLebar <= 0 || masukTinggi <= 0) {
    if (keluarLebar) *keluarLebar = 0;
    if (keluarTinggi) *keluarTinggi = 0;
    return;
  }
  uint8_t roundKe8 = 8; // lebar dan tinggi baru harus kelipatan dari 8
  // Menghitung rasio aspek asli 
  masukLebar /= downsize;
  masukTinggi /= downsize;
  if (masukTinggi == 0) masukTinggi = 1; // Mencegah pembagian dengan nol jika perampingan lebih dari dimensi gambar
  if (masukLebar == 0) masukLebar = 1;
  float aspectRasio = (float)(masukLebar) / masukTinggi;

  auto roundUpToMultiple = [](int n, int m) {
    // putaran n sampai ke ke ke beberapa terdekat dari m
    return ((n + m - 1) / m) * m;
  };

  // menentukan dimensi yang lebih besar
  int newLarger = masukLebar;
  int newSmaller = masukTinggi;   
  if (masukLebar < masukTinggi) {
    newLarger = masukTinggi;
    newSmaller = masukLebar;
  }

  // Putaran dimensi yang lebih besar hingga ke kelipatan terdekat dari 8.
  newLarger = roundUpToMultiple(masukLebar, roundKe8);
  
  // Hitung rasio aspek yang lebih kecil yang baru dan asli, lalu bulatkan.
  newSmaller = (int)(ceil((float)newLarger / aspectRasio));
  newSmaller = roundUpToMultiple(newSmaller, roundKe8);

  // perbarui nilai untuk dikembalikan
  *keluarLebar = newLarger;
  *keluarTinggi = newSmaller;
  if (masukLebar < masukTinggi) {
    *keluarLebar = newSmaller;
    *keluarTinggi = newLarger;
  }
}

static bool jpg2rgbOpen(esp_jpeg_stream_handle_t jpegHandle, uint16_t width, uint16_t height) {
  // konfigurasi penangan jpeg
  jpeg_dec_config_t config = DEFAULT_JPEG_DEC_CONFIG();
  config.output_type = JPEG_PIXEL_FORMAT_RGB888;
  config.rotate = JPEG_ROTATE_0D;
  config.scale.width = width;
  config.scale.height = height;
  jpegHandle->output_type = JPEG_PIXEL_FORMAT_RGB888;

  // Buat handle jpeg_dec
  jpeg_error_t hasilBalik = jpeg_dec_open(&config, &jpegHandle->jpeg_dec);
  if (hasilBalik != JPEG_ERR_OK) {
    LOG_ERR("Unable to create jpeg decoder handle: %d", hasilBalik);
    return false;
  }

  // Buat handel io_callback
  jpegHandle->jpeg_io = (jpeg_dec_io_t*)calloc(1, sizeof(jpeg_dec_io_t));
  if (jpegHandle->jpeg_io == NULL) {
    LOG_ERR("Insufficient memory to create input handle");
    jpg2rgbClose(jpegHandle);
    return false;
  }

  // Buat handle _info
  jpegHandle->out_info = (jpeg_dec_header_info_t*)calloc(1, sizeof(jpeg_dec_header_info_t));
  if (jpegHandle->out_info == NULL) {
    LOG_ERR("Insufficient memory to create output handle");
    jpg2rgbClose(jpegHandle);
    return false;
  }
  return true;
}

static bool jpg2rgb(esp_jpeg_stream_handle_t jpegHandle, uint8_t* wadahMasukan, int panjangMasukan, uint8_t* wadahKeluaran) {
  // decode jpeg ke rgb888
  // Atur buffer masukan dan buffer len ke io_callback
  jpegHandle->jpeg_io->inbuf = wadahMasukan;
  jpegHandle->jpeg_io->inbuf_len = panjangMasukan;

  // Parse jpeg header dan dapatkan gambar untuk decoder
  jpeg_error_t hasilBalik = jpeg_dec_parse_header(jpegHandle->jpeg_dec, jpegHandle->jpeg_io, jpegHandle->out_info);
  if (hasilBalik != JPEG_ERR_OK) {
    LOG_ERR("Failed to parse jpeg header: %d", hasilBalik);
    return false;
  }

  // decode jpeg kedalam keluaranBuf
  jpegHandle->jpeg_io->outbuf = wadahKeluaran;
  hasilBalik = jpeg_dec_process(jpegHandle->jpeg_dec, jpegHandle->jpeg_io);
  if (hasilBalik != JPEG_ERR_OK) {
    LOG_ERR("Failed to decode jpeg: %d", hasilBalik);
    return false;
  }
  return true;
}

static bool jpg2rgbClose(esp_jpeg_stream_handle_t jpegHandle) {
  // hapus stream lama menangani ketika perubahan resolusi dan cegah penunjuk untuk mencegah free-ganda
  if (jpegHandle == nullptr) return false;
  jpeg_error_t hasilBalik = jpeg_dec_close(jpegHandle->jpeg_dec);
  if (jpegHandle->jpeg_io) {
    free(jpegHandle->jpeg_io);
    jpegHandle->jpeg_io = nullptr;
  }
  if (jpegHandle->out_info) {
    free(jpegHandle->out_info);
    jpegHandle->out_info = nullptr;
  }
  jpegHandle->jpeg_dec = NULL;
  return hasilBalik == JPEG_ERR_OK;
}

static size_t rgb2jpg(uint8_t* rgb888, int width, int height, int mutu, uint8_t* wadahKeluaran) {
  // encode rgb888 ke jpeg, reinitialisasikan apakah dimensi atau kualitas perubahan untuk mencegah korupsi negara
  static bool panggilanPertama = true;
  static jpeg_enc_handle_t jpeg_enc = NULL;
  static int lebarTerakhir = 0;
  static int tinggiTerakhir = 0;
  static int mutuTerakhir = 0;
  static int wadahPanjang = 0;
  jpeg_error_t hasilBalik = JPEG_ERR_OK;

  int saatIniWadahPanjang = width * height * RGB888_BYTES;
  if (panggilanPertama || lebarTerakhir != width || tinggiTerakhir != height || mutuTerakhir != mutu || wadahPanjang != saatIniWadahPanjang) {
    if (jpeg_enc != NULL) {
      jpeg_enc_close(jpeg_enc);
      jpeg_enc = NULL;
    }
    panggilanPertama = false;
    lebarTerakhir = width;
    tinggiTerakhir = height;
    mutuTerakhir = mutu;
    wadahPanjang = saatIniWadahPanjang;

    // konfigurasi penyandi
    jpeg_enc_config_t jpeg_Enc_Setelan = DEFAULT_JPEG_ENC_CONFIG();
    jpeg_Enc_Setelan.width = width;
    jpeg_Enc_Setelan.height = height;
    jpeg_Enc_Setelan.src_type = JPEG_PIXEL_FORMAT_RGB888;
    jpeg_Enc_Setelan.subsampling = JPEG_SUBSAMPLE_420;
    jpeg_Enc_Setelan.quality = mutu;
    jpeg_Enc_Setelan.rotate = JPEG_ROTATE_0D;
    jpeg_Enc_Setelan.task_enable = false;
    jpeg_Enc_Setelan.hfm_task_priority = 13;
    jpeg_Enc_Setelan.hfm_task_core = 1;

    // buka penyandi
    hasilBalik = jpeg_enc_open(&jpeg_Enc_Setelan, &jpeg_enc);
    if (hasilBalik != JPEG_ERR_OK) {
      LOG_ERR("Failed to open encoder: %d", hasilBalik);
      return 0;
    }
  }

  // encoding
  int jpgPanjang = 0;
  hasilBalik = jpeg_enc_process(jpeg_enc, rgb888, wadahPanjang, wadahKeluaran, wadahPanjang, &jpgPanjang);
  if (hasilBalik != JPEG_ERR_OK) LOG_ERR("Failed to encode: %d", hasilBalik);

  return (size_t)jpgPanjang;
}

#else

#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 3, 0)

// Mengacu pada jpg2rgb888() dari esp32-camera/to_bmp.c untuk mengubah skala

static uint8_t work[3100]; // Ukuran bakunya 3.1kB untuk kode sandi JPEG

static bool jpg2rgb(const uint8_t* src, size_t src_Panjang, uint8_t* keluar, uint8_t scale) {
  esp_jpeg_image_cfg_t jpeg_Setelan = {
      .indata = (uint8_t *)src,
      .indata_size = src_Panjang,
      .outbuf = keluar,
      .outbuf_size = UINT32_MAX, // Pertahankan asumsi ini demi kompatibilitas. Periksa kembali sebelum mengubahnya.
      .out_format = JPEG_IMAGE_FORMAT_RGB888,
      .out_scale = (esp_jpeg_image_scale_t)scale,
      .flags = {.swap_color_bytes = 0},
      .advanced = {
        .working_buffer = work,
        .working_buffer_size = sizeof(work)
      }
  };
  esp_jpeg_image_output_t keluaran_Img = {};
  esp_err_t hasilOperasi = esp_jpeg_decode(&jpeg_Setelan, &keluaran_Img);
  if (hasilOperasi != ESP_OK) LOG_WRN("jpg2rgb failure: %s", espErrMsg(hasilOperasi)); 
  return (hasilOperasi == ESP_OK);
}

#else

// untuk arduino-esp32 versi 3.2.1 atau sebelumnya

/************* disalin dan dimodifikasi dari esp32-kamera/ke_bmp.c untuk mengakses jpg_scale_size_t *****************/

typedef struct {
  uint16_t width;
  uint16_t height;
  uint16_t data_offset;
  const uint8_t *input;
  uint8_t *output;
} rgb_jpg_decoder;

static bool _rgb_write(void * argumen, uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint8_t *data) {
  // mpjpeg2sd: dimodifikasi untuk menghasilkan 24 bit RGB atau 8 bit grayscale
  rgb_jpg_decoder * jpeg = (rgb_jpg_decoder *)argumen;
  if (!data){
    if (x == 0 && y == 0) {
      // tulis awal
      jpeg->width = w;
      jpeg->height = h;
    } 
    return true;
  }

  size_t jw = jpeg->width*RGB888_BYTES;
  size_t t = y * jw;
  size_t b = t + (h * jw);
  size_t l = x * RGB888_BYTES;
  uint8_t *keluar = jpeg->output+jpeg->data_offset;
  uint8_t *o = keluar;
  size_t iy, ix;
  w *= RGB888_BYTES;
  uint8_t stride = (warnaKedalaman == RGB888_BYTES) ? GRAYSCALE_BYTES : RGB888_BYTES; // Langkah berbanding terbalik dengan kedalaman warna
  for (iy=t; iy<b; iy+=jw) {
    o = keluar+(iy+l)/stride;
    for (ix=0; ix<w; ix+=RGB888_BYTES) {
      if (warnaKedalaman == RGB888_BYTES) {
        o[ix] = data[ix+2];
        o[ix+1] = data[ix+1];
        o[ix+2] = data[ix];
      } else {
        // sederhana rata-rata untuk skala abu-abu (cocok perilaku asli)
        o[ix / RGB888_BYTES] = (uint8_t)((data[ix + 2] + data[ix + 1] + data[ix]) / RGB888_BYTES);
      }
    }
    data+=w;
  }
  return true;
}

static unsigned int _jpg_read(void * argumen, size_t index, uint8_t *buf, size_t len) {
  rgb_jpg_decoder * jpeg = (rgb_jpg_decoder *)argumen;
  if (buf) memcpy(buf, jpeg->input + index, len);
  return len;
}

static bool jpg2rgb(const uint8_t* src, size_t src_Panjang, uint8_t* keluar, uint8_t scale) {
  rgb_jpg_decoder jpeg;
  jpeg.width = 0;
  jpeg.height = 0;
  jpeg.input = src;
  jpeg.output = keluar;
  jpeg.data_offset = 0;
  esp_err_t hasilOperasi = esp_jpg_decode(src_Panjang, (jpg_scale_t)scale, _jpg_read, _rgb_write, (void*)&jpeg);
  if (hasilOperasi != ESP_OK) LOG_WRN("jpg2rgb failure: %s", espErrMsg(hasilOperasi)); 
  return (hasilOperasi == ESP_OK);
}

#endif // ESP_ARDUINO_VERSION

#endif // INCLUDE_NEW_JPG

#else 
// dummies
bool isNight(uint8_t sakelarMalam) {return false;}

#endif // AUXILIARY
