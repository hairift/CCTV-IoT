/*
Penggunaan: 
  char value[FILE_NAME_LEN]; // Pemanggil harus menyediakan penyangga minimal FILE_NAME_LEN bita.
  String json = http.getString();
  getJsonValue(json.c_str(), "find", value, nullptr, 1); // Nilai kembalian berupa teks di dalam value.

  s60sc 2026
*/

#include "appGlobals.h"

struct Slice {
  const char* ptr;
  size_t len;
};

struct SearchContext {
  const char* key;
  size_t keyLen;
  int targetOccurrence;
  bool extractNested;
  const char* nestedKey;
  size_t nestedKeyLen;
};

static inline __attribute__((always_inline)) bool isJsonWhitespace(char c) noexcept {
  const auto uc = static_cast<unsigned char>(c);
  if (uc > 0x20) return false;
  return uc == ' ' || uc == '\t' || uc == '\n' || uc == '\r';
}

static inline __attribute__((always_inline)) bool isDelimiterOrWhitespace(char c) noexcept {
  const auto uc = static_cast<unsigned char>(c);
  if (uc <= 0x20) return true;  // whitespace dan kontrol karakter
  return uc == ',' || uc == '}' || uc == ']';
}

static inline void skipWhitespace(const char*& p, const char* end) {
  while (p < end && isJsonWhitespace(*p)) p++;
}

static Slice parseString(const char*& p, const char* end) {
  if (p >= end || *p != '"') return { nullptr, 0 };
  p++;  // lewati tanda kutip pembukaan
  const char* start = p;
  while (p < end) {
    char c = *p;
    if (c == '\\' && (p + 1) < end) {
      p += 2;  // lewati karakter yang lolos dengan aman
    } else if (c == '"') {
      size_t len = p - start;
      p++;  // lewati tanda kutip penutup
      return { start, len };
    } else {
      p++;
    }
  }
  return { nullptr, 0 };
}

static void skipValue(const char*& p, const char* end) {
  if (p >= end) return;
  char c = *p;
  if (c == '"') {
    (void)parseString(p, end);
    return;
  }

  if (c == '{') {
    int kedalaman = 1;
    p++;
    while (p < end) {
      char kanal = *p;
      if (kanal == '"') {
        (void)parseString(p, end);
      } else if (kanal == '{') {
        kedalaman++;
        p++;
      } else if (kanal == '}') {
        kedalaman--;
        p++;
      } else {
        p++;
      }
    }
    return;
  }

  if (c == '[') {
    int kedalaman = 1;
    p++;
    while (p < end) {
      char kanal = *p;
      if (kanal == '"') {
        (void)parseString(p, end);
      } else if (kanal == '[') {
        kedalaman++;
        p++;
      } else if (kanal == ']') {
        kedalaman--;
        p++;
      } else {
        p++;
      }
    }
    return;
  }
  // Lewati nomor, boolean, atau null
  while (p < end && !isDelimiterOrWhitespace(*p)) p++;
}

static Slice parseValue(const char*& p, const char* end) {
  if (p >= end) return { nullptr, 0 };
  const char* start = p;
  char c = *p;
  if (c == '"') return parseString(p, end);

  if (c == '{' || c == '[') {
    skipValue(p, end);
    return { start, size_t(p - start) };
  }
  // Lewati nomor, boolean, atau null
  while (p < end && !isDelimiterOrWhitespace(*p)) p++;

  // Trim tertinggal whitespace
  const char* finish = p;
  while (finish > start && isJsonWhitespace(*(finish - 1))) finish--;

  return { start, size_t(finish - start) };
}

static Slice findNthOccurrence(const char*& p, const char* end, const SearchContext& konteks, int& occurrence, int kedalaman);

static Slice extractNestedValue(const char* obj, size_t len, const char* nestedKey, size_t nestedKeyLen) {
  const char* p = obj;
  const char* end = obj + len;
  int count = 0;
  SearchContext konteks = { nestedKey, nestedKeyLen, 1, false, nullptr, 0 };
  return findNthOccurrence(p, end, konteks, count, 0);
}

static Slice findNthOccurrence(const char*& p, const char* end, const SearchContext& konteks, int& occurrence, int kedalaman) {
  // Mencegah stack overflow pada JSON yang dalam atau salah bentuk (maksimal 16 tingkat)
  if (kedalaman > 16) return { nullptr, 0 };

  skipWhitespace(p, end);
  if (p >= end) return { nullptr, 0 };

  char c = *p;
  if (c == '{') {
    p++;
    while (p < end) {
      skipWhitespace(p, end);
      if (p >= end) break;
      char kanal = *p;
      if (kanal == '}') {
        p++;
        break;
      }

      Slice k = parseString(p, end);
      skipWhitespace(p, end);
      if (p >= end || *p != ':') return { nullptr, 0 };
      p++;
      skipWhitespace(p, end);

      bool match = (k.len == konteks.keyLen && memcmp(k.ptr, konteks.key, konteks.keyLen) == 0);
      if (match) {
        occurrence++;
        if (occurrence == konteks.targetOccurrence) {
          Slice v = parseValue(p, end);
          if (konteks.extractNested && v.ptr && v.len && *v.ptr == '{') {
            return extractNestedValue(v.ptr, v.len, konteks.nestedKey, konteks.nestedKeyLen);
          }
          return v;
        } else {
          skipValue(p, end);
        }
      } else {
        char berikutC = *p;
        if (berikutC == '{' || berikutC == '[') {
          Slice r = findNthOccurrence(p, end, konteks, occurrence, kedalaman + 1);
          if (r.ptr) return r;
        } else {
          skipValue(p, end);
        }
      }

      skipWhitespace(p, end);
      if (p < end && *p == ',') p++;
    }
  } else if (c == '[') {
    p++;
    while (p < end) {
      skipWhitespace(p, end);
      if (p >= end) break;
      char kanal = *p;
      if (kanal == ']') {
        p++;
        break;
      }
      if (kanal == '{' || kanal == '[') {
        Slice r = findNthOccurrence(p, end, konteks, occurrence, kedalaman + 1);
        if (r.ptr) return r;
      } else {
        skipValue(p, end);
      }
      skipWhitespace(p, end);
      if (p < end && *p == ',') p++;
    }
  }

  return { nullptr, 0 };
}

bool getJsonValue(const char* json, const char* key, char* value, const char* nestedKey, int occurrence) {
  // Mengembalikan kemunculan nth (1-indexed, baku adalah 1).
  // Jika nestedKey disediakan, ekstrak bidang itu dari nilai objek.
  if (!json || !key || !value) return false;

  size_t keyLen = strlen(key);
  if (keyLen == 0) return false;  // Mencegah pencocokan kunci kosong

  const char* p = json;
  const char* end = json + strlen(json);
  size_t nestedKeyLen = nestedKey ? strlen(nestedKey) : 0;
  if (occurrence < 1) occurrence = 1;

  int count = 0;
  SearchContext konteks = { key, keyLen, occurrence, nestedKey && nestedKey[0], nestedKey, nestedKeyLen };
  Slice hasilAkhir = findNthOccurrence(p, end, konteks, count, 0);

  if (!hasilAkhir.ptr) {
    value[0] = '\0';
    return false;
  }

  // Penggalan aman untuk mencegah buffer overflow
  size_t len = (hasilAkhir.len < (FILE_NAME_LEN - 1)) ? hasilAkhir.len : (FILE_NAME_LEN - 1);
  memcpy(value, hasilAkhir.ptr, len);
  value[len] = '\0';
  return true;
}
