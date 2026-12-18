
        // s60sc 2023 - 2026
        // Berdasarkan gagasan @rjsachse

        /*********** inisialisasi  ***********/

        'use strict'

        const koneksiAman = window.location.protocol == 'https:' ? true : false;
        const portBawaan = window.location.protocol == 'https:' ? 443 : 80;
        const portWeb = !window.location.port ? portBawaan : window.location.port;
        const hostDasar = document.location.hostname;
        const hostWeb = window.location.protocol + "//" + hostDasar;
        const peladenWeb = hostWeb + ":" + portWeb;
        const peladenSoket = (koneksiAman ? "wss" : "ws") + "://" + hostDasar + ":" + portWeb + "/ws";

        const soketWeb = [null, null];
        const daftarPeladenSoket = [peladenSoket, null];
        let pewaktuSinyal = null;
        let pewaktuPembaruan = null;
        let dataPembaruan = {}; // menerima json untuk data status sebagai pasangan val kunci
        let dataStatus = {}; // menyimpan semua data status sebagai pasangan val kunci
        let kelompokPengaturanAktif = -1;
        const KELAS = 0;
        const ID = 1;
        const $ = document.querySelector.bind(document);
        const $$ = document.querySelectorAll.bind(document);
        const ukuranHurufDasar = parseInt(getComputedStyle(document.documentElement).fontSize);
        const akarDokumen = getComputedStyle($(':root'));
        const ukuranPeganganBesar = parseFloat(akarDokumen.getPropertyValue('--bigThumbSize')) * ukuranHurufDasar;
        const ukuranPeganganKecil = parseFloat(akarDokumen.getPropertyValue('--smallThumbSize')) * ukuranHurufDasar;
        let segera = false;
        let halamanTerlihat = true;
        let jenisLog = 0;
        let tabelSiap = false; // untuk satu off build of Main tab

        async function initialise() {
          try {
            await sleep(500);
            addButtons();
            addRangeData();
            if (inisialisasiKhusus) customInit();
            setListeners();
            muatStatusAwal ? loadStatus("") : configStatus(false); 
            startEventSource();
            initWebSocket(0);
            if (aktifkanPembaruan && pewaktuPembaruan == null) refreshStatus();
          } catch (kesalahan) {
            showLog("Inisialisasi -  " + kesalahan.message);
            alert("Inisialisasi - " + kesalahan.message);
          } 
        }

        /*********** fungsi websocket dan SSE ***********/
        
        function applyMessageData(msgData) {
          if (msgData instanceof ArrayBuffer) processBuffer(msgData); // app spesifik
          else if (typeof msgData === 'string') {
            let data = msgData.trim();
            if (data.startsWith("{")) {
              // data json
              try {
                const { type, payload } = JSON.parse(data);
                daftarPenangan[type] ? daftarPenangan[type](payload) : console.warn("No WS handler for", type);
              } catch (galat) {
                console.error("JSON WebSocket tidak valid:", data, galat);
              }
            } else if (data.startsWith("#")) customSvrMsg(data);
            else {
              if (data.endsWith("\n")) data = data.slice(0, -1); // hapus baris baru
              if (data.endsWith("~")) {
                data = data.slice(0, -1); // hapus indikator msg peringatan
                showAlert(data);
              }
              showLog(data, false);
            }
          }
        }
        
        function applyMessageCmd(msgData) {
          customSvrMsg(msgData);
        }

        // Penangan JSON
        const daftarPenangan = {
          update: (payload) => {
              dataPembaruan = payload;
              let penyaring = dataPembaruan.cfgGroup;
              delete dataPembaruan.cfgGroup;
              if (penyaring == "-1") updateStatus(); // status update
              else buildTable(dataPembaruan, penyaring); // format diterima konfigurasi json kedalam tabel html
          },
          ustatus: (payload) => {
            dataPembaruan = payload;
            updateStatus();
          }
        };


        // Kelola koneksi WebSocket
        function initWebSocket(indeks) {
          if (aktifkanWebSocket) {
            if (soketWeb[indeks] == null && daftarPeladenSoket[indeks] != null) {
              soketWeb[indeks] = new WebSocket(daftarPeladenSoket[indeks]);
              soketWeb[indeks].binaryType = "arraybuffer";
              soketWeb[indeks].onopen = function(event) {
                // hubungkan ke server websocket
                showLog("Terhubung ke " + daftarPeladenSoket[indeks] + " melalui kanal " + indeks);
                if (indeks == 0 && sinkronisasiKhusus) customSync();
                if (aktifkanSinyalBerkala && !pewaktuSinyal) heartbeat();
              }
              soketWeb[indeks].onmessage = onMessage;
              soketWeb[indeks].onerror = function(kesalahan) {
                showLog("Kesalahan WebSocket. " + kesalahan.reason);
              }
              soketWeb[indeks].onclose = async function(peristiwa) {
                await sleep(200);
                showLog("Terputus dari " + daftarPeladenSoket[indeks] + " melalui kanal " + indeks + " : " + peristiwa.code + ' - ' + peristiwa.reason);
                soketWeb[indeks] = null;
                // event.codes:
                //   1006 jika server tidak tersedia, atau halaman web lain telah terbuka
                //   1005 jika ditutup dari aplikasi
                if (halamanTerlihat) setTimeout(() => initWebSocket(indeks), 100); 
              }
            }
            return soketWeb[indeks] ? true : false;
          }
        }

        // Proses pesan WebSocket yang diterima
        function onMessage(messageEvent) {
          applyMessageData(messageEvent.data);
        }

        function sendWsMsg(pesan, indeks = 0) {
          if (!aktifkanWebSocket) return false;
          if (!soketWeb[indeks]) initWebSocket(indeks);
          const kanal = soketWeb[indeks];
          // Perintah kendali harus segera dikirim atau dinyatakan gagal.
          // Jangan antrekan perintah motor lama untuk sambungan berikutnya.
          if (!kanal || kanal.readyState !== WebSocket.OPEN) return false;
          try {
            kanal.send(pesan);
            return true;
          } catch (galat) {
            showLog("WebSocket " + indeks + " - " + galat.message);
            return false;
          }
        }

        // secara berkala periksa apakah koneksi ws masih aktif
        function heartbeat() {
          pewaktuSinyal = setInterval(function() {
            soketWeb.forEach((element, indeks) => {
              if (soketWeb[indeks] && soketWeb[indeks].readyState === WebSocket.OPEN) sendWsMsg('H', indeks);
            });
          }, jedaSinyal);
        }
        
        let sumberPeristiwa = null;

        // handle Server Dikirimkan Events
        function startEventSource() {
          if (aktifkanSSE) {
            if (sumberPeristiwa) {
              sumberPeristiwa.close();
              sumberPeristiwa = null;
            }
            // Buat event baru, menunjuk ke titik akhir server
            console.log("sse " + peladenWeb + '/sse');
            sumberPeristiwa = new EventSource(peladenWeb + '/sse');

            // Dengarkan acara 'terbuka' ketika sambungan telah didirikan
            sumberPeristiwa.addEventListener('open', function(event) {
              console.log('Koneksi SSE terbuka.');
            });

            // Dengarkan untuk kejadian yang tidak disebutkan dari server (tidak ada 'acara' string)
            sumberPeristiwa.addEventListener('message', (peristiwa) => {
              console.log("Peristiwa tidak ditentukan: " + peristiwa.data);
            });

            sumberPeristiwa.addEventListener('log', (peristiwa) => {
              // log update
              applyMessageData(peristiwa.data);
            });
            
            sumberPeristiwa.addEventListener('cmd', (peristiwa) => {
              // perintah server
              applyMessageCmd(peristiwa.data);
            });
            
            // kejadian yang tak ditangani
            sumberPeristiwa.onerror = (err) => {
              // 0 = CONNECTING (browser is auto-retrying), 1 = OPEN, 2 = CLOSED (fatal, won't retry)
              if (sumberPeristiwa && sumberPeristiwa.readyState === EventSource.CLOSED) {
                console.warn("Koneksi SSE terputus. Menyambungkan ulang…");
                setTimeout(() => { if (!document.hidden) startEventSource(); }, 5000); // dibuka kembali pada terlihat
              }
            }
          }
        }

        window.addEventListener('beforeunload', () => {
          if (sumberPeristiwa) {
            sumberPeristiwa.close();
            sumberPeristiwa = null;
          }
        });

        /*********** fungsi tata letak halaman ***********/

        function openTab(e) {
          // tampilan tab kontrol
          if (!e.name) return;
          $$('.tabcontent').forEach(elemen => { elemen.style.display = "none"; });
          $('#' + e.name).style.display = "inherit";  
          $$('.tablinks').forEach(elemen => {elemen.classList.remove("active");});
          e.classList.add("active");
          try {
            if (e.name == 'mainPage') show($('#main'));
            else hide($('#main'));
          } catch {}
        }

        function accordian(accId) {
          // Tampilkan atau sembunyikan elemen sesuai status tombol.
          const panel = $('#' + accId);
          if (panel.style.display === "inherit") panel.style.display = "none";
          else panel.style.display = "inherit";
        }

        function rangeSlider(elemen, isPos = true, statusVal = null) {
          // update jangkauan posisi penanda slider dan nilai 
          const rentangNilaiSingkat = elemen.parentElement.children.rangeVal;
          if (statusVal != null) rentangNilaiSingkat.textContent = statusVal;
          const nilaiSingkatKini = isPos ? parseFloat(elemen.value) : parseFloat(rentangNilaiSingkat.innerHTML);
          const minval = parseFloat(elemen.min);
          const maxval = parseFloat(elemen.max);
          const decPlaces = (elemen.step > 0 && elemen.step < 1) || elemen.step == 'any' ? 1 : 0;
          if (elemen.classList.contains('logslider')) {
            // nilai jangkauan adalah logaritma
            const minlog = Math.log(minval);
            const maxlog = Math.log(maxval) ;
            const skala = (maxlog - minlog) / (maxval - minval);
            // jika Pos kemudian memperoleh nilai dari perubahan posisi slider oleh pengguna, maka set posisi sliders dari nilai awal.
            if (isPos) rentangNilaiSingkat.innerHTML = Math.exp((nilaiSingkatKini - minval) * skala + minlog).toFixed(decPlaces);
            else elemen.value = minval + ((nilaiSingkatKini == 0 ? 0 : Math.log(nilaiSingkatKini)) - minlog) / skala; 
          } else {
            elemen.value = parseFloat(nilaiSingkatKini).toFixed(decPlaces);
            rentangNilaiSingkat.innerHTML = elemen.value;
          }
          elemen.setAttribute('value', rentangNilaiSingkat.innerHTML);

          // Posisi penanda jangkauan relatif terhadap ibu jari penggeser
          const rentangThumbUkuranData = elemen.classList.contains('bigThumb') ? ukuranPeganganBesar : ukuranPeganganKecil;
          let markerRentang = elemen.offsetWidth - rentangThumbUkuranData;
          let position = markerRentang * (elemen.value - minval) / (maxval - minval); 

          // menghitung posisi penanda absolut untuk orientasi slider
          if (elemen.classList.contains('vertical')) {
            rentangNilaiSingkat.style.top = elemen.offsetTop + markerRentang/2 - position + 'px';
            rentangNilaiSingkat.style.left = elemen.offsetLeft + markerRentang/2 - (rentangNilaiSingkat.offsetWidth - rentangThumbUkuranData)/2 + 'px'; // 
          } else if (elemen.classList.contains('vertInv')) {
            rentangNilaiSingkat.style.top = elemen.offsetTop + position - markerRentang/2 + 'px';
            rentangNilaiSingkat.style.left = elemen.offsetLeft + markerRentang/2 - (rentangNilaiSingkat.offsetWidth - rentangThumbUkuranData)/2 + 'px';
          } else rentangNilaiSingkat.style.left = elemen.offsetLeft + position - (rentangNilaiSingkat.offsetWidth - rentangThumbUkuranData)/2 + 'px'; // horisontal baku
        }

        const pengamatPenggeser = new IntersectionObserver ( function(entries) {
          // rekalc setiap slider jangkauan yang akan terlihat
            entries.forEach(elemen => { if (elemen.isIntersecting === true) rangeSlider(elemen['target']); });
          }, { threshold: [0] }
        );


        const pengamatLog = new IntersectionObserver (entries => {
          // segarkan log ketika menjadi terlihat
          entries.forEach(entry => { if (entry.isIntersecting === true) getLog(); });
        }); 
        pengamatLog.observe($('#appLog'));

        function addButtons() {
          // tambahkan tombol commmon ke daerah yang relevan
          $$('.addButtons').forEach(elemen => {
            elemen.innerHTML = '<section id="buttons">'
              +'<button id="save" style="float:right;" value="1">Simpan</button>'
              +'<button id="reset" style="float:right;" value="1">Mulai ulang ESP</button>'
            +'</section><br>'
          });
        }

        function addRangeData() {
          // tambahkan labelling untuk rackle sliders
          $$('input[type="range"]').forEach(elemen => {
            if (elemen.classList.contains('vertical')) elemen.style.transform = 'rotate(270deg)'; 
            else if (elemen.classList.contains('vertInv')) elemen.style.transform = 'rotate(90deg)';
            if (!elemen.classList.contains('ignore')) {
              if (!isDefined(elemen.parentElement.children.rangeMin)) elemen.insertAdjacentHTML("beforebegin", '<div name="rangeMin"/>'+elemen.min+'</div>'); 
              elemen.insertAdjacentHTML("afterend", '<div name="rangeVal">'+elemen.value+'</div>');
              if (!isDefined(elemen.parentElement.children.rangeMax)) elemen.insertAdjacentHTML("afterend", '<div name="rangeMax"/>'+elemen.max+'</div>');
            }
            rangeSlider(elemen, false);
            pengamatPenggeser.observe(elemen);
          });
        } 

        /*********** fungsi pemrosesan data ***********/

        async function loadStatus(specifier) {
          // permintaan dan muat status saat ini dari aplikasi
          const respons = await fetch(peladenWeb+'/status'+specifier);
          if (respons.ok) {
            dataPembaruan = await respons.json();
            updateStatus();
            await sleep(1000);
          } else alert("Gagal memuat status - " + respons.status + ": " + respons.statusText);  
        }

        function refreshStatus() {
          // segarkan status pada jeda yang diperlukan
          pewaktuPembaruan = setInterval(function() {
            if (document.hidden) return; // perubahan lokal: tidak ada polling ketika halaman tidak terlihat
            muatStatusAwal ? loadStatus("?q") : configStatus(true);
          }, jedaPembaruan);
        }

        function updateStatus() {
          // ganti setiap nilai yang ada dengan nilai yang baru diterima, menggunakan nama kunci untuk mencocokkan id tag html
          Object.entries(dataPembaruan).forEach(([key, value]) => {
            const elemen = document.getElementById(key);
            if (elemen) {
              const nodeNama = elemen.nodeName;
              if (nodeNama === 'text') elemen.textContent = value; // tombol svg
              else if (nodeNama === 'DIV' && elemen.classList.contains('displayonly')) {
                // Nilai protokol tetap dipakai untuk sinkronisasi status.
                elemen.textContent = key === 'night' && value === 'Yes' ? 'Ya'
                  : key === 'night' && value === 'No' ? 'Tidak' : value;
              }
              else if (nodeNama === 'INPUT' && !elemen.classList.contains('nochange')) {
                // ruas masukan
                if (elemen.type === 'checkbox') elemen.checked = !!Number(value);
                else if (elemen.type === 'range') elemen.setAttribute('value', value);
                else if (elemen.type === 'option') elemen.selected = true;
                else elemen.value = value;
              }
              else if (nodeNama === 'TD') elemen.textContent = value; // data tabel
              else if (nodeNama === 'SELECT' && !elemen.classList.contains('nochange')) elemen.value = value;
            } else {
               // Fallback untuk tombol radio yang menggunakan nama bukan id
               const radios = document.getElementsByName(key);
               if (radios.length > 0) {
                 radios.forEach(r => { if (r.value == value) r.checked = true; }); // grup tombol radio
               }
            }
            dataStatus[key] = value;
            processStatus(ID, key, value, false);
          });
          $$('input[type=range]').forEach(elemen => {rangeSlider(elemen, false, elemen.getAttribute('value'));});  // inisialisasi penggeser jangkauan
        }

        async function sendUpdates(doAction) {
          // Periksa AP_Pass sebelum mengirim
          const apSandiMasukan = $('#AP_Pass');
          if (apSandiMasukan) {
            const kesalahanIsiPesan = validateApPassword(apSandiMasukan.value.trim());
            if (kesalahanIsiPesan) {
              showInputError(apSandiMasukan, kesalahanIsiPesan);
              showAlert('Sandi AP tidak valid - ' + kesalahanIsiPesan);
              return;
            }
          } 
          // kirim update ke aplikasi sebagai json 
          dataStatus['action'] = doAction;
          const respons = await fetch(peladenWeb + '/update', {
            method: 'POST', 
            headers: {'Content-Type': 'application/json'},
            body: JSON.stringify(dataStatus),
          });
          if (!respons.ok) alert("Gagal memperbarui pengaturan - " + respons.status + ": " + respons.statusText); 
        } 

        /*********** fungsi utilitas ***********/

        // Fungsi untuk memvalidasi sandi AP
        function validateApPassword(password) {
          password = password.trim();
          if (/^\*+$/.test(password)) return ''; // abaikan bila tanda bintang
          const ukuranMinimum = 8;
          const ukuranMaksimum = 63;
          const validAscii = /^[\x20-\x7E]*$/; // Hanya karakter ASCII yang dapat dicetak
          const strongPassword = /^(?=.*[A-Za-z])(?=.*\d)[\x20-\x7E]+$/; // Setidaknya satu huruf dan satu nomor

          if (password.length == 0) return ''; // bersihkan sandi
          if (password.length < ukuranMinimum) {
            return 'Sandi minimal 8 karakter.';
          }
          if (password.length > ukuranMaksimum) {
            return 'Sandi maksimal 63 karakter.';
          }
          if (!validAscii.test(password)) {
            return 'Gunakan karakter ASCII yang dapat dicetak.';
          }
          if (!strongPassword.test(password)) {
            return 'Sandi harus memuat setidaknya satu huruf dan satu angka.';
          }
          return ''; // Sandi yang valid
        }

        // Tampilkan pesan galat di bawah ruas masukan
        function showInputError(inputEl, kesalahanIsiPesan) {
          let errorEl = inputEl.nextElementSibling;
          if (!errorEl || !errorEl.classList.contains('error-message')) {
            errorEl = document.createElement('div');
            errorEl.classList.add('error-message');
            errorEl.style.color = 'red';
            errorEl.style.fontSize = '0.8em';
            inputEl.parentElement.appendChild(errorEl);
          }
          errorEl.textContent = kesalahanIsiPesan;
        }

        function debounce(func, timeout = 500){
          // debounce klik cepat untuk mencegah fetches tidak perlu
          let timer;
          return (...args) => {
            clearTimeout(timer);
            timer = setTimeout(() => { func.apply(this, args); }, timeout);
          };
        }

        const kirimKendaliTertunda = debounce((kunci, isiNilai) => sendControl(kunci, isiNilai));

        function sleep(ms) {
          return new Promise(resolve => setTimeout(resolve, ms));
        }

        async function fetchRetry(alamat, pilihan, jeda, timeout) {
          let response;
          let retries = Math.ceil(timeout / jeda);
          while (retries--) {
            try {
              response = await fetch(alamat, pilihan);
              if (response.ok) {
                sleep(jeda);
                return response;
              }
            } catch {}
            await new Promise((resolve) => setTimeout(resolve, jeda));
          }
          return response;
        }

        function hide(elemen) {
          elemen.classList.add('hidden')
          elemen.style.display = "none";
        }

        function show(elemen) {
          elemen.classList.remove('hidden')
          elemen.style.display = "";
        }

        function disable(elemen) {
          elemen.classList.add('disabled');
          elemen.disabled = true;
        }

        function enable(elemen) {
          elemen.classList.remove('disabled');
          elemen.disabled = false;
        }

        function disableRangeSlider(elemen) {;
          const rentangNilaiSingkat = elemen.parentElement.children.rangeVal;
          const butirNonaktifWarna =  getComputedStyle(rentangNilaiSingkat).getPropertyValue('--itemInactive');
          rentangNilaiSingkat.style.background = butirNonaktifWarna;
          elemen.classList.add('disabled');
        }

        function enableRangeSlider(elemen) {;
          const rentangNilaiSingkat = elemen.parentElement.children.rangeVal;
          const butirNonaktifWarna =  getComputedStyle(rentangNilaiSingkat).getPropertyValue('--buttonActive');
          rentangNilaiSingkat.style.background = butirNonaktifWarna;
          elemen.classList.remove('disabled');
        }

        function isActive(elemen) {
          return elemen.classList.contains('active') ? true : false;
        }

        function isHidden(elemen) {
           return elemen.classList.contains("hidden") ? true : false;
        }

        function isDefined(variable) {
          return (typeof variable === 'undefined' || variable === null ) ? false : true;
        }

        function escapeHtml(teks) {
          // perubahan lokal: data perangkat (log baris, nilai konfigurasi) mungkin berisi penyerang yang diberikan teks
          return String(teks).replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')
            .replace(/"/g, '&quot;').replace(/'/g, '&#39;');
        }

        let pewaktuPeringatan = null;
        function showAlert(isiNilai) {
          // Buang awalan "[timestamp ALERT @ file:line] " dari log SSE bila ada
          const cleanPesan = String(isiNilai).replace(/^\[[^\]]*\]\s*/, '').trim();
          $('#alertText').textContent = cleanPesan;
          if (typeof onAlertMessage === 'function') onAlertMessage(cleanPesan);
          if (pewaktuPeringatan) clearTimeout(pewaktuPeringatan);
          pewaktuPeringatan = setTimeout(() => { $('#alertText').textContent = ""; }, 6000);
        }

        async function saveChanges(resetMsg = "User requested restart") {
          // Periksa AP_Pass sebelum menyimpan
          const apSandiMasukan = $('#AP_Pass');
          if (apSandiMasukan) {
            const kesalahanIsiPesan = validateApPassword(apSandiMasukan.value.trim());
            if (kesalahanIsiPesan) {
              showInputError(apSandiMasukan, kesalahanIsiPesan);
              showAlert('Gagal menyimpan. Sandi AP tidak valid.');
              return;
            }
          }
          // simpan perubahan dan reboot
          await sleep(100);
          sendControl('save', 1);
          await sleep(1000);
          sendControl('reset', resetMsg);
        }

        function dbg(msg) {
          console.log('***** '+msg);
        }

        function dbgTrail(msg) {
          // mendapatkan jejak panggilan fungsi
          dbg(msg);
          const tumpukanTrace = new Error().stack;
          console.log("Function call trail: " + tumpukanTrace);
        }

        function clearLog() {
          if (window.confirm('Hapus semua entri log?')) { 
            $('#appLog').innerHTML = "";
            sendControl("resetLog", "1");
          }
        }

        const BATAS_BARIS_LOG = 500; // perubahan lokal: batas penampil log
        let generasiLog = 0;

        async function getLog() {
          // permintaan tampilan dari berkas log yang tersimpan, dirender dalam satu pergi
          // perubahan lokal: permintaan yang lebih baru (Refresh, System, tab switch) menggantikan yang lebih tua
          const gen = ++generasiLog;
          const log = $('#appLog');
          const requestURL = jenisLog == 0 ? '/control?displayLog=1' : '/web?log.txt';
          try {
            const respons = await fetch(encodeURI(requestURL));
            if (gen !== generasiLog) return;
            if (respons.ok) {
              const logData = await respons.text();
              if (gen !== generasiLog) return;
              const lines = logData.split("\n").filter(baris => baris.length);
              log.innerHTML = "";
              lines.slice(-BATAS_BARIS_LOG).forEach(baris => appendLogLine(log, baris));
              log.scrollTop = log.scrollHeight;
            } else showAlert("Gagal membaca log - " + respons.status + ": " + respons.statusText);
          } catch (galat) {
            if (gen === generasiLog) showAlert("Gagal membaca log - " + galat.message);
          }
        }

        function checkTime(isiNilai) {
          // waktu peramban sinkronisasi dengan aplikasi
          const sekarang = new Date();
          let sekarangUTC = Math.floor(sekarang.getTime() / 1000);
          let waktuBeda = Math.abs(sekarangUTC - isiNilai);  
          if (waktuBeda > 5) sendControl("clockUTC", sekarangUTC); // 5 detik 
        }

        function setTz(isiNilai) {
          $('#timezone').value = isiNilai;
          sendControl('timezone', isiNilai);
          return false;
        }

        /*********** pemrosesan perintah ***********/

        function setListeners() {
          document.addEventListener("keydown", peristiwa => {
            if (peristiwa.target.matches("nav.quick-nav") && ["Enter", " "].includes(peristiwa.key)) {
              peristiwa.preventDefault();
              peristiwa.target.click();
            }
          });
          // kejadian klik
          document.addEventListener("click", function (peristiwa) {
            const e = peristiwa.target;
            // elemen svg rect, gunakan id dari titik teks berikut
            if (e.nodeName == 'rect') processStatus(ID, e.nextElementSibling.id, 1);
            // tombol tab, gunakan nama sebagai target id 
            else if (e.classList.contains('tablinks')) openTab(e);
            // tombol lain
            else if (e.tagName == 'BUTTON') processStatus(ID, e.id, e.value);
            // navigasi dan ikon presentasi
            else if (e.tagName == 'NAV' || e.tagName == 'DIV') processStatus(KELAS, e.classList.value, e.id);
            else if (e.nodeName == 'INPUT') {
              if (e.type === 'button') processStatus(ID, e.id, e.value);
              else {/*abaikan*/}
            }
            else if (e.nodeName == 'SELECT') {/*abaikan*/}
          });

          // ubah kejadian
          document.addEventListener("change", function (peristiwa) {
            const e = peristiwa.target;
            const isiNilai = e.value.trim();
            const et = peristiwa.target.type;
            // ruas masukan dari kelas yang diberikan 
            if (e.nodeName == 'INPUT') {
              if (e.id === 'AP_Pass') {
                // Periksa kata sandi AP
                const kesalahanIsiPesan = validateApPassword(isiNilai);
                showInputError(e, kesalahanIsiPesan);
                // Hanya kirim sandi yang valid
                if (!kesalahanIsiPesan) {
                  processStatus(ID, e.id, isiNilai);
                }
              }
              else if (e.type === 'checkbox') processStatus(ID, e.id, e.checked ? 1 : 0);
              else if (et === 'button' || et === 'file') processStatus(ID, e.id, 1);
              else if (et === 'radio') { if (e.checked) processStatus(ID, e.name, isiNilai); } 
              else if (et === 'range') processStatus(ID, e.id, e.parentElement.children.rangeVal.innerHTML); 
              else if (e.hasAttribute('id')) processStatus(ID, e.id, isiNilai);
            }
            else if (e.tagName == 'SELECT') processStatus(ID, e.id, isiNilai);
          });

          // kejadian masukan
          document.addEventListener("input", function (peristiwa) {
            const e = peristiwa.target;
            if (e.type === 'range') {
              rangeSlider(e);
              // untuk elemen dengan kelas='immed' kirim data untuk diproses segera
              if (e.classList.contains('immed')) {
                segera = true;
                processStatus(ID, e.id, e.parentElement.children.rangeVal.innerHTML);
              }
            }
          });

          // perintah pengguna memasuki pada tab Log
          document.addEventListener("keydown", function (peristiwa) {
            if (peristiwa.target.id == 'txtCmd') {
              let pressKunci = peristiwa.keyCode || peristiwa.which;
              if (pressKunci == 13) sendWsCmd();
            }
          });

          // menjauh dari tab peramban
          document.addEventListener('visibilitychange', () => {
            if (document.hidden) closedTab(false); // app spesifik
          });
          
          // posisi penanda jangkauan rekalc 
          window.addEventListener('resize', function (event) {
            $$('input[type=range]').forEach(elemen => { rangeSlider(elemen); });
          });

          // Tutup koneksi pada perubahan visibility halaman
          document.addEventListener('visibilitychange', function () {
            if (document.visibilityState === 'hidden') {
              // Pengguna telah beralih tab atau meminimalkan jendela
              halamanTerlihat = false;
              daftarPeladenSoket.forEach((element, indeks) => {
                if (daftarPeladenSoket[indeks] != null && soketWeb[indeks]) {
                  sendWsMsg('K', indeks);
                  soketWeb[indeks].close();
                }
              });
              // bebaskan soket SSE perangkat tunggal sementara tidak ada yang mencari
              if (sumberPeristiwa) {
                sumberPeristiwa.close();
                sumberPeristiwa = null;
              }
              closedTab(true); // app spesifik
            } else {
              // Buka kembali WebSocket ketika halaman terlihat.
              halamanTerlihat = true;
              daftarPeladenSoket.forEach((element, indeks) => {
                if (daftarPeladenSoket[indeks] && !soketWeb[indeks]) initWebSocket(indeks);
              });
              // Buka log hidup dan segarkan sekali
              if (aktifkanSSE && !sumberPeristiwa) startEventSource();
              if (!muatStatusAwal) configStatus(true);
            }
          });

        }

        function sendWsCmd() {
          // kirim perintah teks masukan pengguna ke server websocket
          const txt = $('#txtCmd');
          let baris = txt.value;
          if (baris != "" && ws !== undefined) {
            sendCmd(baris);
            txt.value = "";
            txt.focus();
          } else showLog("Tidak ada perintah atau sambungan");
        }

        function sendCmd(reqStr) {
          sendWsMsg(reqStr);
          showLog("Perintah: " + reqStr);
        }

        function showLog(reqStr, fromUser = true) {
          const date = new Date();
          // tambahkan timestamp ke teks yang diterima jika dihasilkan oleh peramban
          let logText = fromUser ? "[" + date.toLocaleTimeString() + " Web] " : "";
          logText += reqStr;
          // tambahkan ke tampilan log sebagai elemen sendiri, simpan baris MAX_LOG_LINES terakhir
          const log = $('#appLog');
          if (!log) return;
          // otomatis gulung entri baru kecuali batang penggulung tidak berada di bawah
          const bottom = 2 * ukuranHurufDasar;// 2 baris
          const padaBottom = Math.abs(log.scrollHeight - log.clientHeight - log.scrollTop) < bottom;
          appendLogLine(log, logText);
          while (log.childElementCount > BATAS_BARIS_LOG) log.removeChild(log.firstElementChild);
          if (padaBottom) log.scrollTop = log.scrollHeight;
          console.log(logText);
        }

        function isAlignedLine(baris) {
          // tabel dan daftar dari info Sistem (tidak ada " fungsi waktu]" prefiks)
          // selaras dengan spasi: tabel tugas " °" ..., tabel partisi, daftar pin, "------" aturan
          if (!baris.trim() || /^\[\d/.test(baris)) return false;
          return /^\s|^\||^-{5,}/.test(baris) || / {2,}\S/.test(baris);
        }

        function appendLogLine(log, baris) {
          // Bungkus baris biasa. Pertahankan perataan kolom pada blok berurutan.
          // dan gulungan menyamping pada sendiri, bukannya membungkus ke dalam tabel tidak terbaca
          const barisEl = document.createElement('div');
          barisEl.innerHTML = colorise(baris);
          if (!isAlignedLine(baris)) {
            log.appendChild(barisEl);
            return;
          }
          let block = log.lastElementChild;
          if (!block || !block.classList.contains('log-pre')) {
            block = document.createElement('div');
            block.className = 'log-pre';
            log.appendChild(block);
          }
          block.appendChild(barisEl);
        }

        function colorise(baris) {
          // pesan warna menurut tipenya
          // escape pertama, log baris dapat berisi nama host atau URL yang dipilih oleh yang lain
          const teks = escapeHtml(baris);
          let colorVar = "";
          if (baris.substring(0, 25).includes("WARN")) colorVar = "warnColor";
          else if (baris.substring(0, 25).includes("ERROR")) colorVar = "errColor";
          else if (baris.substring(0, 25).includes("DEBUG")) colorVar = "dbgColor";
          //else if (line.substring(0, 25).includes("CHECK")) colorVar = "chkColor";
          if (colorVar.length > 0) {
            const warna = akarDokumen.getPropertyValue('--' + colorVar).trim();
            return '<b style="color:' + warna + '">' + teks + '</b>';
          } else return teks;
        }

        function sendWsUpdates(doAction) {    
          // mendapatkan setiap elemen update yang diperlukan dan memperoleh id/name dan nilai ke array untuk mengirim sebagai json 
          let jarray = {};
          jarray["action"] = doAction;
          $$('.update-action').forEach(elemen => {
            if (elemen.nodeName == "INPUT") jarray[elemen.getAttribute('id')] = elemen.value.trim();
          });
          sendCmd('U' + JSON.stringify(jarray));
        }

        async function sendControl(kunci, isiNilai) {
          // hanya kirim  
          if (isiNilai != null) {
            const tersandiNilai = encodeURIComponent(isiNilai).replace(/#/g, '%23');
            try {
              const respons = await fetch(encodeURI("/control?" + kunci + "=") + tersandiNilai);
              if (!respons.ok) showAlert("Pengaturan " + kunci + " belum diterapkan - " + respons.status + ": " + respons.statusText);
            } catch (err) {
              if (kunci != 'reset') showAlert("Pengaturan " + kunci + " gagal dikirim. Perangkat tidak terjangkau");
            }
          }
        }
        
        async function sendControlSave(kunci, isiNilai, resetMsg) {
          // kirim dan simpan 
          sendControl(kunci, isiNilai);
          saveChanges(resetMsg);
        }

        async function sendControlResp(kunci, isiNilai) {
          // kirim dan terapkan respon
          const tersandiNilai = encodeURIComponent(isiNilai).replace(/#/g, '%23');
          const respons = await fetch(encodeURI("/control?" + kunci + "=") + tersandiNilai);
          if (respons.ok) {
            dataPembaruan = await respons.json();
            updateStatus();
          } else alert("Gagal mengirim perintah - " + respons.status + ": " + respons.statusText);  
        }

        /*********** fungsi konfigurasi ***********/

        async function getConfig(cfgGroup) {
          // meminta konfigurasi json untuk grup yang dipilih
          // Pemeriksaan tiap 5 detik mencoba kembali tanpa membuka dialog saat koneksi gagal.
          let configData;
          try {
            const respons = await fetch('/status?123456789' + cfgGroup);
            if (!respons.ok) {
              showAlert("Gagal memuat konfigurasi - " + respons.status + ": " + respons.statusText);
              return;
            }
            configData = await respons.json();
          } catch (err) {
            return;
          }
          if (isDefined($('.config-group#Main'+cfgGroup)) && tabelSiap) {
            // aplikasi ke tabel tab utama yang ada
            dataPembaruan = configData;
            updateStatus();
          }
          else buildTable(configData, cfgGroup); // format diterima json kedalam tabel html dengan data
        }

        // Perangkat lama menyimpan label bersama nilai dalam configs.txt.
        // Pertahankan nilai dan tipe masukan, lalu tampilkan label lokal.
        const namaPengaturan = new Map(Object.entries({
          "AP_SSID": "Nama jaringan AP",
          "hostName": "Nama host perangkat",
          "netMode": "Antarmuka jaringan",
          "ST_ip": "Alamat IP statis",
          "ST_gw": "Alamat IP perute",
          "ST_sn": "Subnet perute",
          "ST_ns1": "Server DNS",
          "ST_ns2": "Server DNS alternatif",
          "AP_Pass": "Kata sandi AP",
          "AP_ip": "IP AP jika bukan 192.168.4.1",
          "AP_sn": "Subnet AP",
          "AP_gw": "Gerbang AP",
          "allowAP": "Izinkan AP bersamaan",
          "doGetExtIP": "Ambil IP eksternal",
          "wifiTimeoutSecs": "Batas waktu koneksi Wi-Fi (detik)",
          "wifiPower": "Daya Wi-Fi 15–19,5 dBm",
          "logType": "Tujuan log",
          "ntpServer": "Alamat server NTP",
          "alarmHour": "Jam tindakan harian",
          "refreshVal": "Interval penyegaran web (detik)",
          "responseTimeoutSecs": "Batas waktu respons server (detik)",
          "useUart": "Gunakan UART untuk papan pendamping",
          "uartTxdPin": "Pin TX UART",
          "uartRxdPin": "Pin RX UART",
          "tlSecsBetweenFrames": "Jeda selang waktu (detik)",
          "tlDurationMins": "Durasi selang waktu (menit)",
          "tlPlaybackFPS": "FPS pemutaran selang waktu",
          "maxFrames": "Batas bingkai per rekaman",
          "moveStartChecks": "Pemeriksaan awal gerak per detik",
          "moveStopSecs": "Jeda tanpa gerak sebelum berhenti (detik)",
          "detectMotionFrames": "Bingkai berubah untuk memicu rekaman",
          "detectNightFrames": "Bingkai gelap minimum untuk malam",
          "detectNumBands": "Jumlah zona deteksi",
          "detectStartBand": "Zona teratas yang diperiksa",
          "detectEndBand": "Zona terbawah yang diperiksa",
          "detectChangeThreshold": "Ambang perubahan piksel",
          "mlUse": "Gunakan pembelajaran mesin",
          "mlProbability": "Probabilitas positif minimum (0,0–1,0)",
          "depthColor": "Warna deteksi gerak (abu-abu atau RGB)",
          "streamVid": "Video NVR /sustain?video=1",
          "streamAud": "Audio NVR /sustain?audio=1",
          "streamSrt": "Takarir NVR /sustain?srt=1",
          "smtpUse": "Kirim surel",
          "smtpMaxEmails": "Batas peringatan harian",
          "sdMinCardFreeSpace": "Ambang ruang kosong SD (MB)",
          "sdFreeSpaceMode": "Tindakan saat SD hampir penuh",
          "formatIfMountFailed": "Format sistem berkas jika gagal",
          "pirUse": "Deteksi dengan PIR",
          "accelUse": "Deteksi dengan akselerometer I2C",
          "accelDeg": "Sudut gerak minimum (derajat)",
          "lampMode": "Cara menyalakan lampu",
          "SVactive": "Gunakan servo",
          "pirPin": "Pin PIR",
          "lampPin": "Pin lampu",
          "lampType": "Jenis LED",
          "lampActiveHi": "Logika aktif LED (rendah atau tinggi)",
          "servoPanPin": "Pin servo horizontal",
          "servoTiltPin": "Pin servo vertikal",
          "ds18b20Pin": "Pin sensor suhu DS18B20",
          "AudActive": "Tampilkan pengaturan audio",
          "micSckPin": "Pin SCK I2S mikrofon",
          "micSWsPin": "Pin WS I2S atau CLK PDM mikrofon",
          "micSdPin": "Pin SD I2S atau DAT PDM mikrofon",
          "mampBckIo": "Pin BCLK (SCK) I2S penguat",
          "mampSwsIo": "Pin LRCLK (WS) I2S penguat",
          "mampSdIo": "Pin DIN I2S penguat",
          "servoDelay": "Jeda per derajat (ms)",
          "servoMinAngle": "Sudut minimum servo",
          "servoMaxAngle": "Sudut maksimum servo",
          "servoMinPulseWidth": "Lebar pulsa minimum servo (µs)",
          "servoMaxPulseWidth": "Lebar pulsa maksimum servo (µs)",
          "servoCenter": "Sudut tengah servo",
          "voltDivider": "Rasio resistor pembagi tegangan",
          "voltLow": "Ambang peringatan tegangan rendah",
          "voltInterval": "Interval cek tegangan (menit)",
          "voltPin": "Pin ADC tegangan baterai",
          "voltUse": "Periksa tegangan",
          "wakePin": "Pin untuk membangunkan perangkat",
          "wakeLevel": "Logika pin untuk bangun (0 atau 1)",
          "wakeUse": "Tidur lelap pada malam hari",
          "mqtt_active": "Aktifkan MQTT",
          "mqtt_broker": "IP server MQTT",
          "mqtt_port": "Port server MQTT",
          "mqtt_user": "Nama pengguna MQTT",
          "mqtt_user_Pass": "Kata sandi MQTT",
          "mqtt_topic_prefix": "Awalan topik MQTT",
          "external_heartbeat_active": "Aktifkan sinyal berkala eksternal",
          "external_heartbeat_domain": "Domain atau IP penerima (mis. www.espsee.com)",
          "external_heartbeat_uri": "URI penerima (mis. /heartbeat/)",
          "external_heartbeat_port": "Port penerima",
          "external_heartbeat_token": "Token autentikasi penerima",
          "usePing": "Gunakan ping",
          "teleUse": "Rekam telemetri",
          "teleInterval": "Interval telemetri (detik)",
          "RCactive": "Aktifkan kendali jarak jauh",
          "servoSteerPin": "Pin servo kemudi",
          "motorRevPin": "Pin mundur motor kiri",
          "motorFwdPin": "Pin maju motor kiri",
          "motorRevPinR": "Pin mundur motor kanan",
          "motorFwdPinR": "Pin maju motor kanan",
          "lightsRCpin": "Pin keluaran lampu RC",
          "heartbeatRC": "Interval sinyal koneksi RC (detik)",
          "AuxIP": "Kirim perintah RC, servo dan PG ke IP pendamping",
          "stickXpin": "Pin kemudi tuas kendali",
          "stickYpin": "Pin motor tuas kendali",
          "stickzPushPin": "Pin lampu tuas kendali",
          "stickUse": "Gunakan tuas kendali",
          "pwmFreq": "Frekuensi PWM motor RC",
          "maxSteerAngle": "Sudut kemudi maksimum dari posisi lurus",
          "maxTurnSpeed": "Selisih kecepatan maksimum saat belok",
          "maxDutyCycle": "Siklus kerja maksimum motor % (laju)",
          "minDutyCycle": "Siklus kerja minimum motor % (berhenti)",
          "allowReverse": "Izinkan gerak mundur",
          "autoControl": "Hentikan motor atau luruskan kemudi saat kendali mati",
          "waitTime": "Jeda minimum pembaruan RC (ms)",
          "tgramUse": "Gunakan bot Telegram",
          "tgramToken": "Token bot Telegram",
          "tgramChatId": "ID obrolan Telegram",
          "devHub": "Tampilkan tab pusat kamera",
          "buzzerUse": "Gunakan buzzer aktif",
          "buzzerPin": "Pin buzzer aktif",
          "buzzerDuration": "Durasi bunyi (detik)",
          "stepIN1pin": "Pin IN1 motor langkah",
          "stepIN2pin": "Pin IN2 motor langkah",
          "stepIN3pin": "Pin IN3 motor langkah",
          "stepIN4pin": "Pin IN4 motor langkah",
          "PGactive": "Aktifkan fotogrametri",
          "numberOfPhotos": "Jumlah foto",
          "RPM": "Kecepatan meja putar (RPM)",
          "gearing": "Rasio roda gigi meja dan motor",
          "clockwise": "Putar meja searah jarum jam",
          "timeForFocus": "Durasi fokus otomatis (detik)",
          "timeForPhoto": "Durasi pengambilan foto (detik)",
          "pinShutter": "Pin rana kamera",
          "pinFocus": "Pin fokus kamera",
          "extCam": "Gunakan kamera eksternal",
          "AtakePhotos": "Mulai fotogrametri",
          "BabortPhotos": "Batalkan fotogrametri",
          "relayPin": "Pin sakelar relai",
          "relayMode": "Cara mengaktifkan relai",
          "relaySwitch": "Matikan atau nyalakan relai",
          "I2C0sda": "Pin SDA I2C0 jika terpisah",
          "I2C0scl": "Pin SCL I2C0 jika terpisah",
          "I2C1sda": "Pin SDA I2C1",
          "I2C1scl": "Pin SCL I2C1",
          "RTSP_Name": "Nama pengguna RTSP",
          "RTSP_Pass": "Kata sandi RTSP",
          "rtsp00Video": "Aktifkan video RTSP",
          "rtsp01Audio": "Aktifkan audio RTSP",
          "rtsp02Subtitles": "Aktifkan takarir RTSP",
          "rtsp03Port": "Port server RTSP",
          "rtsp04VideoPort": "Port video RTSP",
          "rtsp05AudioPort": "Port audio RTSP",
          "rtsp06SubtitlesPort": "Port takarir RTSP",
          "rtsp07Ip": "IP multicast RTSP",
          "rtsp08MaxC": "Batas koneksi multicast RTSP",
          "rtsp09TTL": "TTL multicast RTSP",
          "ethCS": "Pin CS Ethernet",
          "ethInt": "Pin interupsi Ethernet",
          "ethRst": "Pin reset Ethernet",
          "ethSclk": "Pin pewaktu SPI Ethernet",
          "ethMiso": "Pin MISO SPI Ethernet",
          "ethMosi": "Pin MOSI SPI Ethernet",
          "gnssRxdPin": "RX UART GNSS",
          "gnssTxdPin": "TX UART GNSS"
        }));

        function buildTable(dataKonfigurasi, cfgGroup) {
          // Susun pengaturan berdasarkan urutan dan judul bagian dari aplikasi.
          // Masukkan label sebagai teks karena nilainya dapat berasal dari pengguna.
          tabelSiap = true; // Tab utama hanya dibangun sekali sebagai isi disegarkan
          const divTampilkanData = isDefined($('.config-group#Main'+cfgGroup)) ? $('.config-group#Main'+cfgGroup) : $('.config-group#Cfg');
          divTampilkanData.innerHTML = "";
          if (kelompokPengaturanAktif == cfgGroup) {
            kelompokPengaturanAktif = -1; // toggle dari tabel konfigurasi yang ada
            return;
          }
          // konfigurasi tabel konfigurasi berbeda
          kelompokPengaturanAktif = cfgGroup;
          // json memegang kunci: nilai, labkey:label, tipkey:type triple per setting
          const entries = Object.entries(dataKonfigurasi).filter(([key]) => key != "cfgGroup");
          const daftar = [];
          for (let i = 0; i + 2 < entries.length; i += 3) {
            daftar.push({key: entries[i][0], val: String(entries[i][1]), label: namaPengaturan.get(entries[i][0]) ?? String(entries[i + 1][1]),
              type: String(entries[i + 2][1]), pos: i});
          }
          const order = (typeof tableOrder !== 'undefined' && tableOrder[dataKonfigurasi.cfgGroup]) ? tableOrder[dataKonfigurasi.cfgGroup] : [];
          const rank = item => { const r = order.indexOf(item.key); return r < 0 ? order.length + item.pos : r; };
          daftar.sort((a, b) => rank(a) - rank(b));
          const sections = (typeof tableSections !== 'undefined') ? tableSections : {};
          const tabel = document.createElement("table");
          // Buat baris tajuk tabel dari nama heading
          const colHeaders = ['Nama pengaturan', 'Nilai'];
          const hr = tabel.insertRow(-1);
          colHeaders.forEach(h => {
            const th = document.createElement("th");
            th.textContent = h;
            hr.appendChild(th);
          });
          daftar.forEach(item => {
            // masukkan pilihan daerah baris header sebelum kunci ini
            if (sections[item.key]) {
              const barisBagian = tabel.insertRow(-1);
              barisBagian.className = 'section-header';
              const selBagian = barisBagian.insertCell(-1);
              selBagian.colSpan = 2;
              selBagian.textContent = sections[item.key];
            }
            if (typeof stackedKeys !== 'undefined' && stackedKeys.includes(item.key)) {
              // app spesifik: label baris + lebar penuh baris ruas (nilai panjang seperti URL)
              const lr = tabel.insertRow(-1);
              lr.className = 'stack-label';
              const lc = lr.insertCell(-1);
              lc.colSpan = 2;
              lc.textContent = item.label;
              const ir = tabel.insertRow(-1);
              ir.className = 'stack-input';
              const ic = ir.insertCell(-1);
              ic.colSpan = 2;
              ic.innerHTML = configInputHtml(item.key, item.val, item.type);
              return;
            }
            const tr = tabel.insertRow(-1);
            tr.insertCell(-1).textContent = item.label; // label untuk pengaturan
            tr.insertCell(-1).innerHTML = configInputHtml(item.key, item.val, item.type);
          });
          // tambahkan tabel baru dibuat pada pemegang tempat
          divTampilkanData.appendChild(tabel);
        }

        function configInputHtml(kunci, nilai, jenis) {
          // Lindungi nilai sebelum menyisipkannya ke dalam HTML.
          const k = escapeHtml(kunci);
          const v = escapeHtml(nilai);
          let html = '';
          let valCntr = 0;
          switch (jenis.charAt(0)) {
            case 'A': // tombol aksi
              return '<svg class="svgCols nochange"><rect class="buttonRect" tabindex="0"/><text id="' + k + '" class="btnText" text-anchor="start" dominant-baseline="middle">' + (k === 'AtakePhotos' ? 'Mulai' : k === 'BabortPhotos' ? 'Batalkan' : v) + '</text></svg>';
            case 'B': // B:lab1:lab2:etc
              // grup tombol radio
              jenis.substring(2).split(":").forEach(opt => {
                html += escapeHtml(opt) + '<input type="radio" class="configItem" name="' + k + '" value="' + valCntr +
                  (nilai == valCntr ? '" checked>' : '">');
                valCntr++;
              });
              return html;
            case 'C':
              // format checkbox sebagai slider
              return '<div class="switch"><input type="checkbox" class="configItem" id="' + k + '" value="' + v + '"' + (nilai == 1 ? ' checked' : '') + '>'
                + '<label class="slider" for="' + k + '"></label></div>';
            case 'D': // hanya tampilan
              return '<input type="text" class="configItem readonly-field" id="' + k + '" value="' + v + '" readonly>';
            case 'L': // masukan binari string
              return `<input type="text" oninput="this.value = this.value.replace(/[^01]/g, '')" placeholder="0101..." class="configItem" id="` + k + `" value="` + v + `" >`;
            case 'N': // masukan angka
              return '<input type="number" class="configItem" id="' + k + '" value="' + v + '" >';
            case 'R': { // R:min:max:step
              // nomor format sebagai jangkauan slider 
              const rentang = jenis.substring(2).split(":").map(escapeHtml);
              return '<div class="input-group"><input type="range" class="configItem" id="' + k + '" min="' + rentang[0] + '" max="' + rentang[1]
                + '" step="' + rentang[2] + '" value="' + v + '"><div name="rangeVal">' + v + '</div></div>';
            }
            case 'S':
              // Terjemahkan tampilan saja. Nilai pilihan tetap berupa nomor urut.
              const istilah = new Map([['No Check','Tanpa pemeriksaan'], ['Delete oldest','Hapus yang terlama'],
                ['Ftp then delete','Unggah ke FTP lalu hapus'], ['Night','Malam'], ['Auto','Otomatis'], ['Signal','Sinyal']]);
              html = '<select id="' + k + '" class="selectField">';
              jenis.substring(2).split(":").forEach(opt => {
                html += '<option value="' + valCntr + '" ' + (nilai == valCntr ? 'selected="selected"' : '') + '>' + escapeHtml(istilah.get(opt) ?? opt) + '</option>';
                valCntr++;
              });
              return html + '</select>';
            case 'T': // masukan teks
              return '<input type="text" class="configItem" id="' + k + '" value="' + v + '" autocomplete="off" autocapitalize="off" spellcheck="false">';
            case 'X': // daerah masukan teks tidak diperbarui oleh aplikasi
              return '<input type="text" class="configItem nochange" id="' + k + '" value="' + v + '" >';
            default:
              showAlert("Jenis masukan tidak dikenal " + jenis);
              return '';
          }
        }


       /************** Hub ****************/

      // membuat elemen gambar dengan IP yang disimpan pada load halaman
      async function createImageElements(ipAlamat) {
        const container = document.getElementById('imageContainer');
        container.innerHTML = ''; // Bersihkan isi yang ada

        // Ubah array alamat IP ke IP individual
        for (const ip of ipAlamat) {
          // Buat div kontainer untuk setiap gambar
          const ipContainer = document.createElement('div');
          ipContainer.classList.add('ipContainer');
          // Buat elemen gambar
          const hubImg = document.createElement('img');
          hubImg.classList.add('hubImg');
          // Tata atribut sumber untuk meminta gambar
          hubImg.src = `http://${ip}`;
          // Atur atribut alt untuk aksesibilitas
          hubImg.alt = 'Gambar tidak tersedia';

          // Buat tombol hapus untuk setiap kontainer
          const removeTombol = document.createElement('span');
          removeTombol.classList.add('removeButton');
          removeTombol.classList.add('iconSize');
          removeTombol.innerHTML = '×';
          removeTombol.onclick = function (peristiwa) {
            peristiwa.stopPropagation(); // Mencegah klik kontainer dari pemicu pada saat yang sama
            // Hapus IP dari penyimpanan lokal, hapus kontainer IP, dan update gambar
            const diperbaruiIPs = removeFromLocalStorage(ip);
            container.removeChild(ipContainer);
            createImageElements(diperbaruiIPs);
          };

          // Buat elemen teks untuk menampilkan alamat IP lapisan
          const ipUrl = document.createElement('span');
          ipUrl.classList.add('ipUrl');
          ipUrl.textContent = ip;
          ipUrl.style.display = 'none';
          const ipTeksTampilan = document.createElement('span');
          ipTeksTampilan.classList.add('ipText');
          let ipStr = ip;
          const indeks = ip.indexOf('/');
          if (indeks !== -1) ipStr = ip.substring(0, indeks);
          ipTeksTampilan.textContent = ipStr;

          // Tambahkan gambar, teks IP, dan hapus tombol ke kontainer
          ipContainer.appendChild(ipUrl);
          ipContainer.appendChild(ipTeksTampilan);
          ipContainer.appendChild(removeTombol);
          ipContainer.appendChild(hubImg);
          removeTombol.style.position = 'absolute';
          removeTombol.style.top = '0';
          removeTombol.style.right = '0';

          // Tambahkan pendengar acara klik ke setiap kontainer untuk mengambil halaman web untuk alamat IP
          ipContainer.onclick = function () {
            window.open(`http://${ipStr}`, '_blank');
          };

          // Tambahkan kontainer ke wadah gambar utama
          container.appendChild(ipContainer);
        }
      }

      function refreshAllContainers(uniq = false) {
        const containers = document.querySelectorAll('.ipContainer');
        containers.forEach((container) => {
          const ip = container.querySelector('.ipUrl').textContent;
          const hubImg = container.querySelector('img');
          const alamat = new URL('http://' + ip);
          if (uniq) alamat.searchParams.set(alamat.searchParams.has('hub') ? 'hub' : 't', Date.now());
          hubImg.src = alamat.href;
        });
      }

      // Fungsi untuk membuat link gambar perangkat jarak jauh ketika tombol "Tambah IP" diklik
      function addIP() {
        const ipMasukan = document.getElementById('ipInput');
        const ipAlamat = localStorage.getItem('enteredIPs') ? JSON.parse(localStorage.getItem('enteredIPs')) : [];

        // Tambahkan IP yang dimasukkan ke array bila belum ada
        let newIP = ipMasukan.value.trim();
        if (newIP !== '' && !ipAlamat.some(item => item === newIP || item.split('/')[0] === newIP)) {
          // jika hanya alamat IP yang diberikan maka tambahkan URI default, jika tidak gunakan URL yang diberikan
          if (!newIP.includes('/')) newIP += '/control?hub=' + Date.now();
          ipAlamat.push(newIP);
          localStorage.setItem('enteredIPs', JSON.stringify(ipAlamat));
          // Panggil fungsi untuk membuat elemen gambar dengan alamat IP yang diperbarui
          createImageElements(ipAlamat);
          // Bersihkan area masukan
          ipMasukan.value = '';
        }
      }

      // Fungsi untuk menghapus IP dari penyimpanan lokal
      function removeFromLocalStorage(ip) {
        const ipAlamat = localStorage.getItem('enteredIPs') ? JSON.parse(localStorage.getItem('enteredIPs')) : [];
        const diperbaruiIPs = ipAlamat.filter(existingIP => existingIP !== ip);
        // Mutakhirkan penyimpanan lokal dengan array yang dimodifikasi
        localStorage.setItem('enteredIPs', JSON.stringify(diperbaruiIPs));
        return diperbaruiIPs;
      }

      // Fungsi untuk membersihkan penyimpanan lokal
      function clearLocalStorage() {
        localStorage.removeItem('enteredIPs');
        createImageElements([]);
      }

      // Muat kembali daftar ketika tab pusat kamera dibuka.
      const pengamatPusat = new IntersectionObserver (entries => {
        // Segarkan hub ketika menjadi terlihat
        entries.forEach(entry => { if (entry.isIntersecting) {
          const savedIPs = localStorage.getItem('enteredIPs');
          const ipAlamat = savedIPs ? JSON.parse(savedIPs) : [];
          createImageElements(ipAlamat);
        }});
      }); 
      const elemenPusatKamera = document.getElementById('DeviceHub');
      if (elemenPusatKamera) pengamatPusat.observe(elemenPusatKamera);


      /*********************** Peramban Mic & Speaker *********************/

      // Windows perlu mengijinkan penggunaan mikrofon di Pengaturan Privasi Mikrofon:
      //
      // Dalam Properti Mikrofon / Lanjutan, periksa kedalaman bit dan tingkat sampel:
      // - biasanya 16 bit 48kHz, jika tidak mengubah SampleRate di bawah
      //
      // krom perlu untuk memungkinkan akses ke mic dari situs tidak aman (http):
      // Buka chrome://flags/#unsafely-treat-insecure-origin-as-secure
      // Masukkan http://<app_ip_address> ke kotak isian
      //
      // Penggunaan pembicara tidak perlu pengaturan tambahan

      let konteksMikrofon;
      let konteksPengerasSuara;
      let aliranMikrofon;
      let lajuSampelMasuk = 48000; // lihat catatan di atas
      let lajuSampelKeluar = 16000; // Keluaran PCM ke speaker
      let pengubahLajuSampel;
      let simpulPcm;
      let batasWaktuAudio;
      let penyanggaAudio = [];
      const ukuranKirim = 320; // Ukuran penyangga int16 untuk dikirim (20ms)
      const BATAS_WAKTU = 1000; // 1 detik, sesuaikan sesuai kebutuhan.

      function createMicAudioWorkletScript(sampelLajuRasio) {
        return `
          class Resample extends AudioWorkletProcessor {
            constructor() {
              super();
              this.sampleRateRatio = ${sampelLajuRasio};
              this.port.onmessage = this.handleMessage.bind(this);
            }
            
            handleMessage(event) {
              if (event.data.type === 'stop') {
                this.port.close(); // Tutup port pemroses audio agar tidak menerima pesan baru
                return;
              }
            }

            resampleAudio(inputChannel) {
              // Sesuaikan laju sampel 16 bit dengan frekuensi keluaran (kHz)
              const outputLength = Math.round(inputChannel.length / this.sampleRateRatio);
              const resampledData = new Int16Array(outputLength);
              let outputIndex = 0;
              let clampedIndex;
              for (let i = 0; i < outputLength; i++) {
                if (this.sampleRateRatio != 1) {
                  const inputIndex = Math.round(i * this.sampleRateRatio);
                  // Batasi indeks agar tidak mengakses data di luar larik
                  clampedIndex = Math.min(inputIndex, inputChannel.length - 1);
                } else clampedIndex = i;
                // Ubah bilangan pecahan antara -1 dan 1 menjadi bilangan bulat 16 bit
                resampledData[outputIndex++] = inputChannel[clampedIndex] * 0x8000;
              }
              return resampledData;
            }

            process(inputs, outputs, parameters) {
              const inputChannel = inputs[0][0];
              if (!inputChannel || !inputChannel.length) return true; // empty data
              
              const resampledData = this.resampleAudio(inputChannel);
              this.port.postMessage(resampledData);
              return true;
            }
          }
          registerProcessor("resample", Resample);
        `;
      }

      async function runMic(indeks) {
        // mulai mic peramban
        const sampelLajuRasio = lajuSampelMasuk / lajuSampelKeluar;
        const audioPemrosesSkrip = createMicAudioWorkletScript(sampelLajuRasio);
        try {
          if (!konteksMikrofon || konteksMikrofon.state === 'closed') konteksMikrofon = new AudioContext({ sampleRate: lajuSampelMasuk });
          if (!konteksMikrofon.audioWorklet) alert('Mikrofon tidak tersedia karena peramban tidak mendukung AudioWorklet');
          else {
            aliranMikrofon = await navigator.mediaDevices.getUserMedia({ audio: { noiseSuppression: true, echoCancellation: true, autoGainControl: true } });
            const sumber = konteksMikrofon.createMediaStreamSource(aliranMikrofon);
            const tundaNode = konteksMikrofon.createDelay();
            tundaNode.delayTime.value = 1; // 100m penundaan
            await konteksMikrofon.audioWorklet.addModule('data:text/javascript;base64,' + btoa(audioPemrosesSkrip));
            pengubahLajuSampel = new AudioWorkletNode(konteksMikrofon, "resample");
            sumber.connect(pengubahLajuSampel).connect(tundaNode).connect(konteksMikrofon.destination);
            // kirim data mic ke aplikasi
            if (pengubahLajuSampel) pengubahLajuSampel.port.onmessage = function(peristiwa) {
              // buffer data ke 20ms chucks
              const masukanDataLarik = new Int16Array(peristiwa.data);
              penyanggaAudio.push(...masukanDataLarik);
              if (penyanggaAudio.length >= ukuranKirim) {
                const penyanggaKeSend = new Int16Array(penyanggaAudio.splice(0, ukuranKirim));
                // kirim audio, tapi jatuhkan jika tidak dapat mengirim lag lain akan terjadi
                if (soketWeb[indeks] && soketWeb[indeks].readyState === WebSocket.OPEN) {
                  soketWeb[indeks].send(penyanggaKeSend);
                  // tampilkan tingkat sinyal mikrofon rata-rata
                  const jumlahNilai = penyanggaKeSend.reduce((accumulator, currentValue) => accumulator + Math.abs(currentValue), 0);
                  showMicLevel(jumlahNilai / penyanggaKeSend.length / 0x1000);
                }
              }
            }
          }
        } catch (kesalahan) {
          alert("Peramban memerlukan izin mikrofon untuk " + hostDasar + ", " + kesalahan.message);
        }
      }

      function showMicLevel(fraction) {
        const kanvas = $('#micLevel');
        const konteks = kanvas.getContext('2d');
        konteks.fillStyle = getComputedStyle(document.documentElement).getPropertyValue('--chkColor').trim();
        function draw() {
          const fillLebar = fraction * kanvas.width;
          konteks.clearRect(0, 0, kanvas.width, kanvas.height);  // Clear
          konteks.fillRect(0, 0, fillLebar, kanvas.height); 
          requestAnimationFrame(draw);
        }
        draw();
      }

      async function closeMic(indeks) {
        // matikan mic peramban
        if (soketWeb[indeks] != null) sendWsMsg('X', indeks);
        if (aliranMikrofon) {
          aliranMikrofon.getTracks().forEach(track => track.stop()); // Tutup stream mikrofon
          aliranMikrofon = null;
        }
        if (pengubahLajuSampel && pengubahLajuSampel.port) pengubahLajuSampel.port.postMessage({ type: 'stop' }); // Kirim pesan berhenti
        if (pengubahLajuSampel) pengubahLajuSampel.disconnect();
        pengubahLajuSampel = null;
        if (konteksMikrofon && konteksMikrofon.state !== 'closed') {
          konteksMikrofon.close().then(() => {});
        }
        await sleep(500);
        showMicLevel(0);
      }
      
      function createSpkrAudioWorkletScript() {
        return `
          class PCMProcessor extends AudioWorkletProcessor {
            constructor() {
              super();
              this.buffer = new Float32Array(0);
              this.endPending = false;
              this.port.onmessage = this.handleMessage.bind(this);
            }

            handleMessage(event) {
              const d = event.data;

              // control messages
              if (!(d instanceof ArrayBuffer)) {
                if (d && d.type === 'end') this.endPending = true;
                else if (d && d.type === 'clear') {
                  this.buffer = new Float32Array(0);
                  this.endPending = false;
                }
                return;
              }

              // audio data
              const int16Array = new Int16Array(d);
              const float32Array = new Float32Array(int16Array.length);
              for (let i = 0; i < int16Array.length; i++) float32Array[i] = int16Array[i] / 0x8000;
              const newBuffer = new Float32Array(this.buffer.length + float32Array.length);
              newBuffer.set(this.buffer);
              newBuffer.set(float32Array, this.buffer.length);
              this.buffer = newBuffer;
            }

            process(inputs, outputs) {
              const channel = outputs[0][0];
              const requiredSize = channel.length;

              if (this.buffer.length >= requiredSize) {
                channel.set(this.buffer.subarray(0, requiredSize));
                this.buffer = this.buffer.subarray(requiredSize);
              } else if (this.endPending && this.buffer.length > 0) {
                // Putar juga bagian yang tersisa pada blok terakhir
                channel.fill(0);
                channel.set(this.buffer);
                this.buffer = new Float32Array(0);
              } else {
                channel.fill(0);
              }

              // Server selesai mengirim dan semua data sudah diputar
              if (this.endPending && this.buffer.length === 0) {
                this.endPending = false;
                this.port.postMessage({ type: 'drained' });
              }

              return true;
            }
          }

          registerProcessor('pcmProcessor', PCMProcessor);
        `;
      }
      
      async function runSpkr(indeks) {
        // mulai keluaran speaker peramban
        if (!konteksPengerasSuara || konteksPengerasSuara.state === 'closed') konteksPengerasSuara = new AudioContext({ sampleRate: lajuSampelKeluar });
        const audioPemrosesSkrip = createSpkrAudioWorkletScript();
        if (!konteksPengerasSuara.audioWorklet) alert('Pengeras suara tidak tersedia karena peramban tidak mendukung AudioWorklet');
        else {
          await konteksPengerasSuara.audioWorklet.addModule('data:text/javascript;base64,' + btoa(audioPemrosesSkrip));
          simpulPcm = new AudioWorkletNode(konteksPengerasSuara, 'pcmProcessor');
          simpulPcm.connect(konteksPengerasSuara.destination);

          simpulPcm.port.onmessage = (e) => {
            if (e.data.type === 'drained') {
              // Sampel terakhir sudah dikirim ke pengolah audio. Perhitungkan latensi perangkat.
              const latencyMs = (konteksPengerasSuara.outputLatency || konteksPengerasSuara.baseLatency || 0) * 1000;
              setTimeout(() => customSvrMsg("#P2"), latencyMs);
            }
          };

          initWebSocket(indeks);
        }
      }
      
      function spkrClosed() {
        // jika speaker masih aktif, tutup ketika keluaran audio selesai
        if (simpulPcm) simpulPcm.port.postMessage({ type: 'end' });
        return !simpulPcm;
      }

      async function outputSpkr(audioData) {
        // Keluarkan data PCM yang masuk dari websocket ke keluaran audio peramban
        if (simpulPcm) simpulPcm.port.postMessage(audioData);
      }

      function closeSpkr(index) {
        // tutup speaker peramban
        if (simpulPcm) {
          simpulPcm.disconnect();
          simpulPcm = null;
        }
        if (konteksPengerasSuara && konteksPengerasSuara.state !== 'closed') {
          konteksPengerasSuara.close().then(() => {});
        }
      }
