"""Bandingkan kontrak penyimpanan dan kendali dengan impor asli di Git."""

import re
import subprocess
from collections import Counter
from html.parser import HTMLParser
from pathlib import Path

IMPOR = "37c54a475676a582e425fce1d4871b7f56de3f5c"


def asli(nama):
    data = subprocess.check_output(["git", "show", f"{IMPOR}:{nama}"])
    return data.decode("utf-8").replace("\r\n", "\n")


def kini(nama):
    return Path(nama).read_text(encoding="utf-8")


class Kendali(HTMLParser):
    def __init__(self):
        super().__init__()
        self.pengenal = Counter()
        self.masukan = Counter()

    def handle_starttag(self, tag, atribut):
        nilai = dict(atribut)
        if "id" in nilai:
            self.pengenal[nilai["id"]] += 1
        if tag in ("input", "select", "option", "button", "textarea"):
            self.masukan[(tag, nilai.get("id"), nilai.get("name"),
                          nilai.get("type"), nilai.get("value"))] += 1


def periksa_halaman(nama):
    lama, baru = Kendali(), Kendali()
    lama.feed(asli(nama))
    baru.feed(kini(nama))
    hilang = lama.pengenal - baru.pengenal
    assert not hilang, (nama, hilang)
    berubah = lama.masukan - baru.masukan
    assert not berubah, (nama, berubah)
    print(f"{nama} mempertahankan {len(lama.pengenal)} ID unik dan {lama.masukan.total()} kontrol.")


def konfigurasi(teks):
    # Nama, nilai awal, nomor kelompok dan tipe beserta urutan opsi.
    return re.findall(r"^(\w+~[^~\n]*~\d+~[^~\n]*)~[^\n]*$", teks, re.M)


def makro(teks):
    return [baris.split("//", 1)[0].rstrip() for baris in teks.splitlines()
            if baris.lstrip().startswith(("#define ", "#if", "#el", "#endif"))]


for nama in ["data/MJPEG2SD.htm", "data/Auxil.htm"]:
    periksa_halaman(nama)
berkas = "src/appSpecific.cpp"
lama = konfigurasi(asli(berkas))
assert len(lama) == 221 and konfigurasi(kini(berkas)) == lama
print(f"{len(lama)} entri konfigurasi cocok.")
assert makro(asli("ESP32-CAM_MJPEG2SD.h")) == makro(kini("AI-CCTV-IoT.h"))
assert makro(asli("src/camera_pins.h")) == makro(kini("src/camera_pins.h"))
assert asli("LICENSE") == kini("LICENSE")
for berkas in ["src/appSpecific.cpp", "src/prefs.cpp"]:
    pola = r'case\s+murmur3_32\("([^"]+)"\)'
    kunci = re.findall(pola, asli(berkas))
    assert kunci and kunci == re.findall(pola, kini(berkas))
    print(f"{berkas} mempertahankan {len(kunci)} kunci perintah.")
print("Pilihan papan, pin, fitur dan lisensi cocok.")
