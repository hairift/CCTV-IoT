"""Uji navigasi di Chrome dengan respons tiruan. Jalankan dari akar proyek."""

import json
import re
from pathlib import Path
from urllib.parse import urlsplit

from playwright.sync_api import sync_playwright

tujuan = Path("docs/pratinjau")
tujuan.mkdir(parents=True, exist_ok=True)
halaman = re.findall(r'R"~\((.*?)\)~"', Path("src/setupAssist.cpp").read_text(encoding="utf8"), re.S)
konfigurasi = Path("src/appSpecific.cpp").read_text(encoding="utf8")
status = dict(camModel="OV2640", framesize="10", fps="10", quality="12", fw_version="10.10.5",
              llevel="68%", night="No", atemp="39 °C", battv="—", clock="14:32:06",
              up_time="01:24:08", wifi_rssi="-54 dBm", free_heap="92 KB", free_psram="2.1 MB",
              free_bytes="12.4 GB", total_bytes="16 GB", devHub="1", useMotion="1",
              hostName="Kamera-Lab", ST_SSID="Lab-IoT")
galat = []


def layani(rute):
    alamat = urlsplit(rute.request.url)
    jalur = alamat.path
    if alamat.hostname not in ("localhost", "192.0.2.15", "192.0.2.18"):
        return rute.abort()
    if jalur in ("/MJPEG2SD.htm", "/Auxil.htm"):
        return rute.fulfill(path="data" + jalur, content_type="text/html")
    if alamat.query == "common.js" or jalur == "/common.js":
        return rute.fulfill(path="data/common.js", content_type="text/javascript")
    if jalur == "/sustain" or alamat.query.startswith(("still=", "hub=")):
        # Pola pengujian lokal agar tangkapan layar tidak menyerupai bukti kamera fisik.
        warna = ["#f3f4f6", "#edd74d", "#3cc9cc", "#37c36b", "#b55fbb", "#d45354", "#475ba7"]
        pita = "".join(f'<rect x="{i*100}" width="100" height="395" fill="{w}"/>' for i, w in enumerate(warna))
        pola = f'''<svg xmlns="http://www.w3.org/2000/svg" width="700" height="525">
        <rect width="700" height="525" fill="#151c24"/>{pita}
        <text x="350" y="468" text-anchor="middle" font-family="monospace" font-size="24" fill="white">SIMULASI · POLA UJI CCTV</text></svg>'''
        return rute.fulfill(body=pola, content_type="image/svg+xml")
    if alamat.query == "sfile=/~current":
        return rute.fulfill(json={"/20261218/20261218_142800_VGA_10_30.avi": "14.28.00 · VGA · 30 detik"})
    if jalur == "/status":
        if len(alamat.query) < 10:
            return rute.fulfill(json=status)
        grup = len(alamat.query) - 10
        hasil = {"cfgGroup": grup}
        for baris in konfigurasi.splitlines():
            ruas = baris.split("~")
            if len(ruas) == 5 and ruas[2] == str(grup):
                kunci, nilai, _, jenis, label = ruas
                hasil[kunci] = nilai
                hasil["lab" + kunci] = label
                hasil["typ" + kunci] = jenis
        return rute.fulfill(json=hasil)
    if jalur in ("/wifi", "/ota", "/gagal"):
        isi = {"/wifi": halaman[0], "/ota": halaman[1],
               "/gagal": halaman[2] + "Kartu SD tidak terdeteksi" + halaman[3]}[jalur]
        if "?" not in rute.request.url and rute.request.is_navigation_request():
            return rute.fulfill(body=isi, content_type="text/html")
        return rute.fulfill(json=[])
    if alamat.query == "displayLog=1":
        return rute.fulfill(body="[14:31:58 INFO] Simulasi antarmuka\n[14:32:02 INFO] OV2640 · VGA 640 × 480\n[14:32:06 INFO] Jaringan Lab-IoT", content_type="text/plain")
    if jalur == "/sse":
        return rute.fulfill(body="", content_type="text/event-stream")
    return rute.fulfill(json={})


def ambil(nama):
    tab.mouse.move(2, 2)
    tab.wait_for_timeout(330)
    lebar = tab.evaluate("document.documentElement.scrollWidth - innerWidth")
    print(nama, lebar, flush=True)
    if lebar > 1:
        galat.append(f"{nama} melebihi layar {lebar} piksel")
    tab.screenshot(path=tujuan / (nama + ".png"), full_page=True, animations="disabled")


with sync_playwright() as alat:
    peramban = alat.chromium.launch(channel="chrome")
    tab = peramban.new_page()
    tab.set_default_timeout(20000)
    tab.on("pageerror", lambda e: galat.append(str(e)))
    tab.on("dialog", lambda d: d.dismiss())
    tab.route("**/*", layani)
    perintah = []
    tab.route_web_socket("**/ws", lambda kanal: kanal.on_message(perintah.append))
    for lebar in [1360, 390]:
        tab.set_viewport_size({"width": lebar, "height": 860})
        for berkas in ("MJPEG2SD", "Auxil"):
            tab.goto("http://localhost/" + berkas + ".htm")
            tab.wait_for_timeout(1200)
            nama = "kamera" if berkas == "MJPEG2SD" else "pendamping"
            ambil(nama + ("-ponsel" if lebar == 390 else ""))
            if nama == "kamera":
                tab.locator("#forceStream").click()
                tab.wait_for_function("document.querySelector('#stream').naturalWidth > 0")
                tab.locator("#forceRecord").click()
                assert tab.locator("#forceRecord").inner_text().strip() == "Akhiri rekaman"
                ambil("siaran" + ("-ponsel" if lebar == 390 else ""))
                tab.locator("#forceRecord").click()
                tab.locator("#forceStream").click()
                tab.locator("#get-still").click()
                tab.wait_for_function("document.querySelector('#stream').src.includes('still=')")
                tab.goto("http://localhost/MJPEG2SD.htm")
                tab.wait_for_timeout(1200)
            tombol = {"log": "[name=ShowLog]", "pengaturan": "[name=EditConfig]"}
            if nama == "kamera":
                tombol = {"gerakan": "#motionRec", "rekaman": "#fileControl",
                          "gambar": "#picSettings", "akses": "#accSettings", **tombol,
                          "pusat": "[name=DeviceHub]"}
            for bagian, pemilih in tombol.items():
                tab.locator(pemilih).click()
                if bagian == "pusat":
                    for alamat in ("192.0.2.15", "192.0.2.18"):
                        tab.fill("#ipInput", alamat)
                        tab.click("#addIpButton")
                    tab.click("#refreshAllButton")
                    tab.wait_for_function("document.querySelectorAll('.hubImg').length === 2 && Array.from(document.querySelectorAll('.hubImg')).every(x => x.naturalWidth > 0)")
                ambil(nama + "-" + bagian + ("-ponsel" if lebar == 390 else ""))
                if bagian == "pusat":
                    tab.locator(".removeButton").first.click()
                    assert tab.locator(".hubImg").count() == 1
                    tab.click("#clearStorageButton")
                    assert tab.locator(".hubImg").count() == 0
                if bagian == "rekaman":
                    tab.select_option("#sfile", "/~current")
                    tab.select_option("#sfile", label="14.28.00 · VGA · 30 detik")
                    tab.locator("#forcePlayback").click()
                    tab.wait_for_function("document.querySelector('#stream').src.includes('playback=0')")
                    ambil("pemutaran" + ("-ponsel" if lebar == 390 else ""))
                    tab.locator("#forcePlayback").click()
                    tab.wait_for_timeout(2100)
                    assert not tab.locator("#stream-container").is_visible()
                if bagian == "pengaturan":
                    tab.locator("svg:has(#wifi) rect").click()
                    ambil(nama + "-jaringan" + ("-ponsel" if lebar == 390 else ""))
                    assert "Alamat IP statis" in tab.locator(".config-group#Cfg").inner_text()
                    if nama == "kamera" and lebar == 1360:
                        for kunci, bagian_lain in [("motion", "gerakan"), ("streaming", "siaran"),
                                                   ("other", "lainnya"), ("peripherals", "periferal")]:
                            tab.locator("svg:has(#" + kunci + ") rect").click()
                            ambil("pengaturan-" + bagian_lain)
    tab.set_viewport_size({"width": 1024, "height": 720})
    for bagian in ("wifi", "ota", "gagal"):
        tab.goto("http://localhost/" + bagian)
        ambil(bagian)
    assert "CstopStream=0" in perintah and "CstopPlaying=1" in perintah, perintah
    peramban.close()
if galat:
    raise AssertionError(json.dumps(galat, ensure_ascii=False))

