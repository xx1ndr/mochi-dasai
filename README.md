# mochi dasai

Gadget meja kecil: **mochi dasai interaktif** di ESP32-C3 Super Mini dengan OLED
0.96" (SSD1306 128x64, I2C). Bisa elus, marah, sedih, ngantuk, lapar, kasih
makan, plus jam, cuaca, navigasi/lokasi, dan notifikasi WhatsApp & Telegram.

```
+----------------------------+
| Min 15 Nov          MSG 2  |
|                            |
| 14:05        27 C          |
|              Cerah berawan |
|                            |
| wifi j:hp mq       MSG2    |
+----------------------------+
```

Sensor sentuh **TTP223** dipasang di GPIO3:
- **Sentuh pendek** di wajah = elus. Mocha senang memberi hati; kalau marah,
  elus 3 kali membuatnya sedih; sedih/ngantuk langsung senang; kalau lapar,
  sekali sentuh langsung diberi makan.
- **Tahan ±0,7 detik** (dari layar mana pun) = menu: Jam, Cuaca, **Navigasi**,
  Notif, **Spotify**, **Lirik**, Ubah mood, Kasih makan, Tutup. Menu ditata dua
  kolom (5 baris) karena itemnya sudah 9. Di menu, sentuh = pindah item,
  tahan = pilih. Di pemilih mood ada pilihan **Batal (ke menu)** supaya selalu
  bisa kembali.
- Mood dan waktu terakhir makan **tersimpan di NVS**, tetap ingat setelah reboot.
  Setelah 1 jam tidak diberi makan, mochi jadi lapar (diatur `HUNGER_SEC`).

Semua kontrol juga bisa dari HP lewat halaman web — lihat bagian 4. Untuk tes
tanpa sensor, buka Serial Monitor dan ketik `s` (= sentuh pendek) atau `l`
(= tahan); reaksi mood/menu sama persis seperti sensor sentuh.

Layar utama: Wajah mochi -> Jam+cuaca -> Navigasi/Lokasi -> Cuaca -> Pesan (WA/TG) -> Sistem.
Layar tambahan: Menu, Ubah mood, Makan (muncul lewat sentuhan), **Spotify**
(judul/artis + progress) dan **Lirik** (lirik tersinkron dari lrclib.net).

---

## 1. Yang perlu disiapkan

| Bagian | Keterangan |
|---|---|
| ESP32-C3 Super Mini | 4 MB flash, tanpa PSRAM. Cukup. |
| OLED 0.96" SSD1306 | 128x64, I2C, alamat 0x3C |
| Sensor sentuh | TTP223 (OUT aktif HIGH) ke GPIO3 — layar tetap bisa dikontrol dari web |
| Baterai + modul cas | Li-ion 1 sel + TP4056 (wiring di bagian 2) |
| Kabel | jumper female-female secukupnya, sambung langsung (tanpa breadboard) |

Catatan:
- Kode ini untuk OLED **128x64**. Kalau kamu punya yang 0.42" (72x40), bilang saja,
  layout-nya harus diubah.
- Tidak ada modul GPS fisik. Lokasi berasal dari HP/browser lewat
  `/location?src=hp`, lalu geolokasi IP, lalu `HOME_LAT`/`HOME_LON` di `config.h`.

---

## 2. Wiring

| Modul | Pin modul | ESP32-C3 Super Mini |
|---|---|---|
| OLED | VDD / VCC | 3V3 |
| OLED | GND | GND |
| OLED | SDA | GPIO20 |
| OLED | SCK / SCL | GPIO21 |
| TTP223 | OUT | GPIO3 |
| TTP223 | VCC | 3V3 |
| TTP223 | GND | GND |
| TP4056 | OUT+ | lewat sakelar ON/OFF → 5V (VIN) ESP32 |
| TP4056 | OUT- | GND |

Kalau pin bentrok dengan kebutuhanmu, ubah di `include/config.h`.
Di ESP32-C3 pin I2C bebas dipilih, jadi susunan ini cuma kesepakatan:
OLED di GPIO20/21, TTP223 OUT di GPIO3, ADC baterai di GPIO1, CHRG di GPIO2.

> Tidak ada modul GPS dan tidak ada boost 5V. Baterai Li-ion 3,7–4,2 V masuk
> langsung ke pin 5V ESP32 lewat sakelar. Saat tegangan turun di bawah ~3,3 V,
> ESP32 bisa reset — itu wajar untuk Li-ion tanpa boost. **Matikan sakelar
> baterai saat upload via USB-C ke ESP32**, dan jangan menyalakan sakelar
> baterai bersamaan dengan USB-C yang dipakai upload: pakai salah satu sumber
> daya untuk ESP32.

### OLED 1.3 inch + baterai + modul cas + sakelar ON/OFF

Diagram kabel **paling mudah — cukup sambung yang warnanya sama** (1 halaman,
disarankan) ada di [`docs/wiring_mochi.pdf`](docs/wiring_mochi.pdf) dan
[`docs/wiring_mochi.png`](docs/wiring_mochi.png). Kabel dirutekan lurus/90°,
jalur tiap warna terpisah, tidak saling bersilang — tidak perlu paham GPIO dulu.

Arsip:

- Versi 8 langkah bernomor (1 halaman):
  [`docs/wiring_mochi_ringkas.pdf`](docs/wiring_mochi_ringkas.pdf) dan
  [`docs/wiring_mochi_ringkas.html`](docs/wiring_mochi_ringkas.html).
- Versi detail (2 halaman, pinout + tabel lengkap):
  [`docs/wiring_mochi_detail.pdf`](docs/wiring_mochi_detail.pdf) dan
  [`docs/wiring_mochi_detail.html`](docs/wiring_mochi_detail.html).

Ringkasan singkat ada di bawah ini.

Ringkasan:

| Bagian | Koneksi |
|---|---|
| OLED 1.3" SH1106 | VCC→3V3, GND→GND, SDA→GPIO20, SCL→GPIO21. `OLED_SH1106 1` di `config.h`. |
| TP4056 | USB 5V→IN+/-, baterai→B+/B-, OUT+→sakelar→ESP32 5V, OUT-→GND. |
| Baterai Li-ion 1 sel | B+ / B- TP4056. **Tanpa boost 5V**, langsung ke ESP32 lewat sakelar. |
| Sakelar ON/OFF | SPST seri di jalur OUT+ TP4056 → ESP32 5V/VIN. |
| ADC baterai | B+ → 100k → GPIO1 → 100k → GND (rasio 2:1, aman untuk ADC 3.3V). |
| CHRG TP4056 | CHRG → GPIO2 (aktif LOW saat mengisi; tambah pull-up 10k ke 3V3 bila perlu). |

Baterai hardware ditampilkan di layar **BATERAI** dan `/api/status` (prioritas
di atas baterai iPhone). ADC baterai di GPIO1 (pembagi 100k/100k dari B+),
status pengisian CHRG di GPIO2.

Catatan baterai:
- Baterai 3,7–4,2 V masuk langsung ke pin 5V ESP32. Saat tegangan turun, ESP32
  bisa reset — normal untuk Li-ion tanpa boost.
- **Matikan sakelar baterai saat upload via USB-C ke ESP32.** Jangan nyalakan
  sakelar baterai bersamaan dengan USB-C yang dipakai upload; pakai salah satu
  sumber daya untuk ESP32.

---

## 3. Build & upload

Pilih salah satu: **Arduino IDE 2** (paling gampang kalau belum pernah pakai PlatformIO)
atau **PlatformIO**. Kode dan config-nya sama, cuma beda cara buka.

### A. Arduino IDE 2

**Sekali saja (setup):**

1. Install **Arduino IDE 2**.
2. `File > Preferences` -> **Additional boards manager URLs**, tempel:
   ```
   https://espressif.github.io/arduino-esp32/package_esp32_index.json
   ```
3. Buka **Boards Manager** (ikon board di sidebar kiri), cari `esp32`,
   install **esp32 by Espressif Systems** (versi 3.x). Tunggu selesai.
4. Buka **Library Manager** (ikon buku), install satu per satu:
   - `U8g2` (olikraus)
   - `ArduinoJson` (Benoit Blanchon) — **harus v7**, kalau dapatnya v6 kode error
   - `PubSubClient` (Nick O'Leary)
5. Set di menu **Tools**:
   - Board: **ESP32C3 Dev Module**
   - Port: COMx yang muncul setelah board dicolok
   - **USB CDC On Boot: Enabled** (wajib, kalau tidak Serial kosong)
   - Flash Mode: **DIO**
   - Flash Size: **4 MB**
   - Partition Scheme: **Huge APP (3MB No OTA/1MB SPIFFS)**
   - Upload Speed: **921600** (kalau gagal, turunkan ke 115200)

**Tiap kali mau upload:**

1. Buka sketch: `File > Open` -> `C:\mochi-dasai\arduino\mochi_dasai\mochi_dasai.ino`
2. Edit `C:\mochi-dasai\include\config.h` (buka pakai Notepad / VS Code):
   - `AP_SSID`, `AP_PASS` (hotspot dari ESP32), `TZ_STRING`, `TELEGRAM_TOKEN`
   - **WiFi router:** jangan ditaruh di `config.h` (repo ini public). Buat file
     `C:\mochi-dasai\include\config_local.h` (sudah diabaikan git) berisi:
     ```c
     #pragma once
     #define WIFI_SSID "nama_wifi_kamu"
     #define WIFI_PASS "password_wifi_kamu"
     ```
3. Klik **Upload** (ikon →).
4. Kalau muncul `Failed to connect` / port hilang: tahan **BOOT**, tekan **RST**,
   lepas BOOT, lalu Upload lagi.

> File `.ino` itu cuma pintu masuk; isi aslinya di `src/main.cpp`.
> Jangan pindahkan `config.h` — path-nya sudah diatur.

### B. PlatformIO (VS Code)

1. Install VS Code + extension **PlatformIO IDE**.
2. `File > Open Folder` -> `C:\mochi-dasai`.
3. Edit `include/config.h`.
4. Klik **Upload** di status bar bawah.
5. Buka Serial Monitor 115200. IP akan muncul di situ dan di layar **SISTEM**.

---

## 4. Cara pakai

- Layar pertama = **animasi idle `happy.gif`** (75 frame 128x64 1-bit,
  60–70 ms per frame, ≈15 fps). Saat mood dipilih, animasi berganti sesuai mood
  (Ngantuk = `embarrassed.gif`). Mood tetap tersimpan dan tampil sebagai label
  kecil di sudut kiri-bawah. GIF idle bisa dilihat di
  `http://192.168.1.8/mochi.gif`.
- **ESP32 membuat hotspot sendiri** — tidak perlu router:

  | | |
  |---|---|
  | Nama WiFi | `mochi-dasai` |
  | Password | `mochi1234` |
  | Alamat web | `http://192.168.4.1` |

  Di HP: **Setelan → WiFi → mochi-dasai** → buka browser → `192.168.4.1`.
  (iPhone akan bilang "Tidak ada internet" — pilih **Tetap Sambung**, itu normal.)
- **Cuaca & navigasi mengikuti lokasi.** Urutan prioritas: lokasi HP/browser lewat
  `/location?src=hp` → geolokasi IP → `HOME_LAT`/`HOME_LON` di `config.h`. Bisa
  juga isi koordinat manual di halaman web (**lokasi HP** → *Simpan lokasi*).
  Lokasi ini tersimpan di NVS dan dipakai juga oleh **peta lokasi HP** di `/maps`.
  Cek lewat `/location?reset=1` kalau mau kembali ke koordinat default.

  > **Lokasi HP butuh HTTPS.** Browser hanya mengizinkan `navigator.geolocation`
  > di origin aman (`https://` atau `localhost`). Kalau halaman dibuka lewat
  > `http://192.168.x.x`, tombol *Mulai lokasi HP* otomatis jatuh ke lokasi IP.
  > Jalankan `bridge\lokasi_hp.bat` (cloudflared sudah terpasang), lalu buka URL
  > `https://...` yang muncul di HP dan izinkan akses lokasi. Setelah itu
  > `watchPosition()` mengirim koordinat ke `/location?src=hp` setiap kali
  > bergeser ≥5 m (maksimal 1 kali per 5 detik). Pengiriman ini tidak memicu
  > fetch cuaca: cuaca hanya diambil ulang kalau posisi berubah jauh, paling
  > cepat tiap 5 menit — jadi web, OLED, dan navigasi tetap responsif.
- `http://192.168.4.1/api/status` -> JSON status (layar aktif, `time`, `tz`,
  `clock_src` (`ntp|hp|pc|-`), `wx_lat`/`wx_lon`, `gps`, cuaca, heap, dll) —
  cocok untuk cek jam & lokasi. Field `gps` tetap ada untuk kompatibilitas,
  tapi isinya lokasi HP/web/IP (`src`, `lat`, `lon`, `fix`), bukan satelit.
- Bisa juga `http://mochi-01.local/` kalau mDNS jalan di jaringanmu.

### Jam tanpa WiFi rumah

ESP32 **selalu** menyalakan hotspot `mochi-dasai` (`192.168.4.1`), jadi HP bisa
terhubung tanpa WiFi rumah/internet. Begitu halaman web dibuka di HP, browser
otomatis mengirim jam lokalnya lewat `/time?epoch=...`. Jam dikirim ulang **tiap
1 menit**, **saat halaman dibuka lagi**, dan **saat browser kembali online**.
Jadi tidak perlu internet maupun kabel. Tombol **Set jam dari HP sekarang** di
halaman web bisa dipakai kalau ingin menyetel langsung.

Sumber jam ditampilkan di status OLED sebagai `j:hp` (dari HP), `j:ntp` (NTP),
atau `j:pc` (kabel serial), dan di `/api/status` lewat `clock_src`. Setelah mati
lampu / RTC reset, jam harus diset ulang dari HP, kabel, atau NTP. Zona waktu
memakai `configTzTime(TZ_STRING, ...)`, bukan `configTime(0,0,...)` — yang
terakhir diam-diam mengubah TZ jadi UTC sehingga jam tampil 7 jam lebih awal
(dulu terjadi setelah tombol **Refresh** / sinkron ulang tiap jam).

### Mode offline penuh (tanpa internet / tanpa kuota)

Mochi tetap bisa dibuka dan dikontrol tanpa router dan tanpa kuota:

- ESP32 selalu memancarkan hotspot **`mochi-dasai`** (`192.168.4.1`).
- Firmware menjalankan **DNS captive portal**: semua nama domain dijawab
  `192.168.4.1`. HP biasanya langsung menampilkan notifikasi **Masuk ke
  jaringan / Sign in**; tap untuk membuka halaman kontrol. Kalau tidak muncul,
  buka browser ke `http://192.168.4.1/`.
- Saat HP bilang "WiFi ini tidak punya internet", pilih **Tetap sambung /
  Stay connected**. Data seluler (kalau ada) tetap dipakai untuk internet;
  aplikasi mochi memaksa request lokal lewat WiFi.
- Yang jalan **100% lokal**: halaman web, OLED, jam dari HP, menu/mood/makan,
  notifikasi dari APK, monitor baterai, dan navigasi **panah kompas** ke tujuan.
- Yang butuh internet: Spotify, Telegram, cuaca, pencarian nama tempat, dan
  rute OSRM. Tanpa internet bagian itu dilewati dan tidak mengganggu web/OLED.
- APK otomatis mencoba alamat terakhir, lalu hotspot `192.168.4.1`, lalu
  `mochi-01.local`; alamat yang berhasil disimpan untuk lain kali.
- Navigasi Google Maps turn-by-turn tetap butuh **peta offline** yang sudah
  diunduh di aplikasi Google Maps. Tanpa peta offline, pakai panah kompas.

### Kenapa cuaca butuh WiFi/internet

Cuaca diambil dari API **Open-Meteo**, jadi ESP32 butuh koneksi internet.

**Penting soal daya pancar (`AP_TX_POWER`)** — di board Super Mini ini catu
dayanya lemah. Pada 8,5 dBm ke atas, lonjakan arus WiFi saat handshake membuat
tegangan drop: ping jadi 33-70% loss, auth STA gagal (`reason=2` AUTH_EXPIRE /
`reason=4` ASSOC_EXPIRE), dan web `192.168.1.50` tidak bisa dibuka. Nilai
**4 dBm** (`AP_TX_POWER 16`, satuan 0,25 dBm) terbukti stabil: ping 0% loss,
web < 1 detik. Ini penyebab utama "WiFi kadang nyambung, kadang tidak".
Kalau jangkauan kurang, naikkan bertahap (mis. `20` = 5 dBm) sambil cek
`ping` dan `/api/status`. Kalau tetap loss, turunkan lagi.

**Channel hotspot** — ESP32-C3 hanya punya satu radio untuk AP + STA. Setelah
STA tersambung, hotspot otomatis ikut channel router. `AP_CHANNEL` di
`include/config.h` hanya dipakai sebagai channel cadangan saat STA belum
tersambung. Kalau router pindah channel, tidak perlu upload ulang; cukup
pastikan STA bisa connect (lihat TX power di atas).

WiFi rumah (`INDRA`) dicoba dengan retry terbatas: 6x tiap 10 detik, lalu tiap
60 detik. Auto-reconnect driver dimatikan supaya STA tidak terus-menerus
`connecting` dan mengganggu beacon. Kalau router tetap menolak, cuaca tidak
diperbarui — kirim dari PC lewat serial `W<temp>|<rh>|...` (lihat **Kontrol
lewat kabel USB**). Jam tetap jalan dari HP lewat hotspot; WA juga jalan karena
bridge memakai COM8, bukan WiFi.

**Akses web lewat WiFi rumah (`INDRA`)** — ESP32 memakai IP statis
`192.168.1.50`, jadi halaman web selalu di `http://192.168.1.50/`.
Alternatif: `http://mochi-01.local/` (mDNS, dari HP/PC yang tersambung
`INDRA`). Alamat aktif ditampilkan di bagian **akses web** pada halaman dan di
layar **SISTEM** OLED. Pastikan `192.168.1.50` tidak masuk rentang DHCP router
atau dipakai perangkat lain; kalau bentrok, ubah `WIFI_IP_OCT4` di
`include/config.h` lalu upload ulang.

**Ganti WiFi rumah tanpa kabel USB** — buka `http://192.168.1.50/wifi`
(dari hotspot: `http://192.168.4.1/wifi`). Isi nama WiFi + password, tekan
**Simpan & sambung**. Kredensial disimpan di NVS dan dipakai saat boot
berikutnya, jadi tidak perlu upload ulang walau pindah router. Tombol **Cari
WiFi di sekitar** menampilkan daftar SSID beserta kekuatan sinyal.

Catatan:

- IP statis `192.168.1.50` hanya dipakai kalau SSID-nya sama dengan `WIFI_SSID`
  di `include/config.h`; SSID lain otomatis memakai DHCP.
- Kalau salah password, board tetap menyalakan hotspot `mochi-dasai` — sambung
  HP ke hotspot itu lalu perbaiki di `192.168.4.1/wifi`.
- **Kembali ke setelan config.h** menghapus kredensial NVS.
- Web lewat WiFi **tidak butuh kabel USB**, tetapi board tetap butuh daya.
  Setelah upload selesai, cabut USB lalu nyalakan **sakelar baterai**; beri
  waktu ~10–20 detik sampai WiFi tersambung lagi. Kalau OLED mati setelah USB
  dicabut, berarti board belum mendapat daya dari baterai (bukan masalah web).
- Halaman utama sekarang tetap responsif karena ambil cuaca/geolokasi dipindah
  ke task jaringan, tidak lagi memblokir server web.

### Kontrol sensor sentuh & konfigurasi

Sensor TTP223 sudah diaktifkan di `include/config.h`:

| Define | Nilai | Arti |
|---|---|---|
| `HAS_BUTTON` | `1` | sensor/button aktif di GPIO3 |
| `BTN_ACTIVE` | `HIGH` | TTP223 aktif HIGH (tombol ke GND → ubah ke `LOW`) |
| `AUTO_ROTATE_MS` | `0` | `0` = mati (disarankan supaya tidak bertabrakan dengan menu) |
| `HUNGER_SEC` | `3600` | detik sampai mochi lapar setelah terakhir makan |
| `AP_ONLY` | `0` | hotspot + STA; 6 percobaan pertama tiap 10 detik, lalu tiap 60 detik |
| `AP_CHANNEL` | `6` | channel hotspot; samakan dengan channel router supaya hotspot tidak hilang |
| `WIFI_STATIC_IP` | `1` | STA pakai IP tetap `192.168.1.50` agar web selalu di alamat yang sama |

Kalau sensor belum terpasang, layar tetap bisa dikontrol dari HP:

**Menu OLED lewat HP** — buka `http://192.168.4.1`, lalu bagian
**menu OLED dari HP**. Tombol **Buka menu di OLED** sama seperti menahan
sensor ±0,7 detik; **▲/▼** memindah sorotan dan **Pilih yang tersorot**
menjalankannya. Bisa juga langsung menekan salah satu item (Jam, Cuaca,
Navigasi, Notif, Spotify, Lirik, Ubah mood, Kasih makan, Tutup) tanpa perlu
menyorot dulu.
Menu tutup otomatis setelah 12 detik tanpa input, sama seperti lewat tombol.

| Endpoint | Fungsi |
|---|---|
| `/menu?open=1` | buka menu OLED di item pertama |
| `/menu?next=1` / `/menu?prev=1` | sorot item berikutnya / sebelumnya |
| `/menu?select=1` | jalankan item yang sedang tersorot |
| `/menu?pick=4` atau `/menu?pick=spotify` | langsung buka + jalankan item (index 0–8 atau nama: `jam`, `cuaca`, `navigasi`, `notif`, `spotify`, `lirik`, `ubah mood`, `kasih makan`, `tutup`) |
| `/menu?close=1` | tutup menu, kembali ke wajah |
| `/next` | pindah ke layar berikutnya |
| `/refresh` | ambil ulang cuaca + sinkron jam (NTP, zona waktu tetap WIB) |
| `/time?epoch=...` | set jam dari HP (epoch detik); dikirim otomatis oleh browser, juga dipakai tombol **Set jam dari HP sekarang** |
| `/location?lat=-6.2&lon=106.8` | set lokasi manual (tersimpan di NVS) |
| `/location?lat=-6.2&lon=106.8&src=hp` | set lokasi dari HP/browser (dilaporkan `wx_src: hp`) |
| `/location?reset=1` | kembali ke `HOME_LAT`/`HOME_LON` |
| `/clear` | hapus semua notifikasi di inbox |
| `/notify?from=..&text=..` | kirim notifikasi |
| `/goto?lat=&lon=` | mulai navigasi otomatis (turn-by-turn, OSRM) |
| `/find?q=Monas Jakarta` | cari nama tempat jadi koordinat (Nominatim, cadangan Open-Meteo tanpa TLS) |
| `/goto?stop=1` | hentikan navigasi otomatis |
| `/api/status` | JSON status: `clock_src` (`ntp|hp|pc|-`), `menu`/`menu_index` (item yang tersorot, kosong jika menu tutup), `gps` = lokasi HP/web/IP (`src`, `lat`, `lon`, `fix`), cuaca, rute, Spotify (`spotify_lyrics`, `spotify_lyrics_sync`, `spotify_lyrics_msg`, `spotify_lyric_now`), diagnosa daya/WiFi (`boot_count`, `reset`, `reset_prev`, `wifi_status`, `wifi_reason`, `wifi_ch`, `wifi_scan_ch`, `sta_paused`), dll |
| `/nav?kind=left&dist=200&road=..` | kirim perintah belokan manual ke layar **Navigasi** |
| `/face?frame=45` | diagnosa: diamkan animasi DASAI di satu frame |
| `/face?auto=1` | lanjutkan animasi wajah normal |
| `/maps` (atau `/map`) | peta lokasi + cari tujuan: OpenStreetMap (selalu tampil, tanpa API key) + tombol **Navigasi di Google Maps** yang membuka aplikasi Google Maps di HP, auto-refresh 3 detik |
| `/mochi.gif` | animasi idle `happy.gif` (versi kecil 128x81) |
| `/mood?set=marah` | ubah mood (`senang`, `sedih`, `marah`, `ngantuk`, `lapar`); `idle` kembali ke animasi `happy.gif` tanpa badge |
| `/feed` | kasih makan (langsung tampil animasi "Nyam") |
| `/battery?level=85&charging=1` | set baterai HP (0–100, `charging` 0/1) |
| `/telegram?token=...` | simpan token bot Telegram di NVS (`?clear=1` = hapus) |

Cukup buka `http://192.168.4.1/` di Safari/Chrome HP, tombolnya sudah ada di sana
(termasuk tombol mood dan Kasih makan). Notifikasi baru tetap langsung muncul di
layar Pesan + badge `MSG n`, dan halaman web menampilkan notifikasi terakhir
(`[WA] Budi: ...`) beserta jumlah yang belum dibaca. Selama masih ada pesan
belum dibaca, layar **PESAN** tidak ikut berganti otomatis; tap sebentar untuk
menandai sudah dibaca (auto-rotate lanjut lagi), tahan untuk menghapus semua.

Tes cepat dari terminal:

```bash
curl "http://192.168.1.8/notify?from=Budi&text=Halo%20dari%20curl"
curl -X POST -H "Content-Type: application/json" ^
     -d "{\"from\":\"Budi\",\"text\":\"tes json\"}" http://192.168.1.8/notify
```

(`^` itu line continuation di Windows CMD; di PowerShell pakai backtick.)

### Baterai / monitoring HP

Layar **MONITOR HP** (dan persentase kecil di status bar) menampilkan daya HP,
status cas, dan jaringan terakhir.

- **Android** — APK Mochi Dasai mengirim otomatis (bagian 4), termasuk
  `net=wifi|data|off` dan notifikasi.
- **iPhone** — lewat Shortcuts, cara pasang di
  [`docs/IPHONE_BATTERY.md`](docs/IPHONE_BATTERY.md).

Tes cepat:

```
http://192.168.4.1/battery?level=85&charging=1&net=wifi
```

Data terakhir disimpan di NVS, jadi tetap tampil setelah reboot (ditandai
**tersimpan** sampai ada kiriman baru). Bisa juga dikirim lewat kabel:
`B85|1\n`.

### Aplikasi Android (APK)

APK **Mochi Dasai** adalah aplikasi **native** (bukan WebView/browser) yang
mengontrol dan memantau mochi lewat API ESP32. UI-nya dibuat dari widget
Android asli dengan gaya **Pixel OS / Material You**.

| | |
|---|---|
| File | `android-app/MochiDasai.apk` |
| Package | `com.xx1ndr.mochi` |
| Ukuran | ± 85 KB |
| Android | 6.0+ (minSdk 23), target 34 |
| Tampilan | gelap ala **Pixel OS / Material You** (hero bergradasi, kartu membulat, chip pil, **navbar melayang**, ikon adaptif + monochrome) |
| Arsitektur | native, tanpa WebView; bicara langsung ke `/api/status` + endpoint aksi |

Tab:

- **Beranda** — jam, tanggal, suasana & layar aktif, cuaca, kartu baterai HP,
  jaringan HP, jumlah notif, Spotify. Aksi cepat: **Layar berikut**, **Beri
  makan**, **Segarkan**, **Suasana** (5 mood), **Tampilan** (pilih layar OLED).
- **Notif** — notifikasi terakhir dari mochi + 40 notifikasi terakhir yang
  diteruskan HP ini. Tombol **Hapus di mochi** memanggil `/clear`.
- **Navigasi** — cari tempat (`/find`) lalu **Kirim ke mochi** (`/goto`, rute
  OSRM + panah kompas). Tombol **Navigasi GPS · Google Maps** membuka navigasi
  turn-by-turn Google Maps di HP. Bisa juga **tempel link Google Maps**
  (mis. `.../@-7.65,111.33,...`) — koordinat diambil otomatis.
  **Share langsung dari Google Maps** (pilih tempat → Share → **Mochi Dasai**)
  juga bisa: koordinat/link dibaca lalu rute otomatis dikirim ke mochi.
- **Monitor** — baterai, jaringan, status izin notifikasi, sakelar penerusan
  notif, **Akses notifikasi**, **Alamat mochi** (ganti IP/hotspot), **Kirim
  lokasi** (GPS HP ke `/location?src=hp`).

Fitur otomatis:

- **Baterai + jaringan** — dikirim ke `/battery?level=...&charging=...&net=wifi|data|off`
  saat app dibuka dan tiap 10 menit bila berubah. Layar OLED jadi **MONITOR HP**.
- **Notifikasi Android** — setelah izin **Akses notifikasi**, notifikasi
  WhatsApp/Telegram/Instagram/dll diteruskan ke `/notify` (label `WA`, `TG`,
  `IG`, `HP`). Hanya notifikasi baru, ringkasan grup dilewati.
- **Lokasi** — GPS HP dikirim ke `/location?src=hp`, jadi cuaca & navigasi
  ikut posisi HP tanpa perlu HTTPS tunnel.

Memberi izin notifikasi: tab **Monitor** → **Akses notifikasi** → aktifkan
**Mochi Dasai** → kembali. Kalau tidak muncul, buka **Setelan → Notifikasi →
Akses notifikasi** (di sebagian HP: **Setelan → Aplikasi → Akses khusus →
Akses notifikasi**).

Cara pasang:

- **Lewat kabel (paling cepat)** — colok HP dengan USB debugging aktif, lalu:

  ```powershell
  & "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe" install -r android-app\MochiDasai.apk
  ```

- **Tanpa kabel** — kirim `MochiDasai.apk` ke HP (WhatsApp/Drive/kabel data),
  buka file, izinkan **Instal dari sumber tidak dikenal** untuk aplikasi
  pengirim, lalu **Install**.

Build ulang APK (tanpa Android Studio/Gradle):

```powershell
powershell -ExecutionPolicy Bypass -File android-app\build_apk.ps1
```

Script memakai `aapt2`, `javac`, `d8`, `zipalign`, dan `apksigner` dari Android
SDK, serta otomatis membuat `%USERPROFILE%\.android\debug.keystore` bila belum
ada. Detail ada di [`docs/ANDROID_APP.md`](docs/ANDROID_APP.md).

**Mode offline APK:** saat HP tersambung ke hotspot `mochi-dasai` (tanpa
internet), APK mendeteksi SSID lalu langsung memakai `192.168.4.1`. Semua
request ke alamat lokal dipaksa lewat jaringan WiFi, jadi tidak salah diarahkan
ke data seluler. Tab **Monitor** punya tombol **Setelan WiFi / hotspot mochi**
dan menampilkan SSID + status internet. Navigasi tanpa internet otomatis
memakai panah kompas (`/goto?...&nogeo=1`).

Catatan:

- HP dan mochi harus di jaringan yang sama. Kalau baru menyalakan mochi,
  tunggu 15–20 detik sampai WiFi-nya siap.
- Ganti alamat lewat tab **Monitor → Alamat mochi** saat pindah antara WiFi
  rumah (`192.168.1.50`) dan hotspot (`192.168.4.1`).
- Semua fitur berat (notif, Spotify, lirik, jadwal, rute OSRM) tetap diproses
  di ESP32; APK hanya menampilkan dan mengirim perintah.

---

## 5. Notifikasi WhatsApp

ESP32 **tidak bisa** membaca WhatsApp sendiri. Harus ada yang meneruskan.
Pilih satu sesuai perangkatmu.

> **Android:** APK **Mochi Dasai** (bagian 4) sudah meneruskan notifikasi
> semua aplikasi otomatis setelah izin **Akses notifikasi** diberikan
> (chip **Monitor**). Opsi MacroDroid di bawah tinggal cadangan.

### Opsi A — iPhone: Shortcut "Kirim ke Mochi" (manual, aman)

iOS tidak mengizinkan aplikasi lain membaca notifikasi WhatsApp, jadi ini
berbasis **share sheet**: kamu teruskan pesan yang mau ditampilkan.

1. Buka app **Shortcuts** -> tab **Shortcuts** -> **+**.
2. Tambah action **Get Contents of URL**:
   - URL: `http://192.168.1.8/notify`
   - Tap **Show More** -> Method: **POST**
   - Request Body: **JSON**, tambah dua field:
     - `text` (Text) = **Shortcut Input**
     - `from` (Text) = `WhatsApp`
3. Tap ikon **ⓘ** di shortcut -> nyalakan **Show in Share Sheet**,
   Share Sheet Types: **Text**. (Tanpa ini shortcut tidak muncul di menu Share.)
4. Beri nama shortcut: **Kirim ke Mochi**.
5. Di WhatsApp, tekan lama pesan -> **Share** -> pilih **Kirim ke Mochi**.

Catatan:
- iPhone dan ESP32 harus di WiFi yang sama.
- Kalau IP ESP32 berubah-ubah, pakai `http://mochi-01.local/notify` atau
  pasang IP statis di router.
- Untuk notifikasi Telegram tidak perlu ini — bot langsung masuk otomatis
  (bagian 6).

### Opsi B — MacroDroid di Android (otomatis, tanpa risiko ban)

1. Install **MacroDroid**, buat macro baru.
2. Trigger: **Notification Received** -> app **WhatsApp**.
3. Action: **HTTP Request**
   - Method: `GET`
   - URL: `http://192.168.1.8/notify?from=[notification_title]&text=[notification_text]`
4. Simpan. Setiap notifikasi WhatsApp masuk -> muncul di mochi.

Tidak butuh PC menyala, tidak melanggar ToS.

### Opsi C — Bridge Node.js (`bridge/`)

Pakai **Baileys** (protobuf langsung, tidak butuh Chrome / Puppeteer). Tetap client
tidak resmi, **nomor bisa kena ban** — sebaiknya pakai nomor cadangan.

```bash
cd bridge
npm install
npm start
```

Cara paling gampang di Windows: **klik 2× `bridge\start_bridge.bat`** (jendela
terminal tetap terbuka, jangan ditutup). Status bridge bisa dicek kapan saja di
`bridge\bridge_status.txt`: `SIAP`, `PERLU QR`, atau `TERPUTUS`.

> Kalau status `PERLU QR`, sesi WhatsApp-nya kedaluwarsa (wajar untuk client
> tidak resmi). Scan `bridge\qr.txt` di WhatsApp → **Perangkat tertaut**.
> Selama QR belum di-scan, pesan WA tidak akan diteruskan ke ESP32.

`npm start` menjalankan `bridge_baileys.js`. Bridge lama berbasis Chrome
(`bridge.js`, `whatsapp-web.js`) ditinggalkan karena WhatsApp Web sekarang
mengubah struktur internal sampai library itu gagal membaca QR-nya.

**Notifikasi, jam, dan cuaca dikirim lewat KABEL USB (serial), bukan WiFi.**
Bridge membuka port `COM8` (115200 baud) dan menulis:

- `N<pengirim>|<pesan>\n` untuk tiap pesan WhatsApp masuk,
- `T<epoch>\n` jam dari PC (firmware yang konversi ke WIB),
- `G<lat>|<lon>\n` lokasi cuaca,
- `W<temp>|<rh>|<feels>|<wind>|<code>\n` cuaca dari Open-Meteo,
- `M<0..4>\n` ganti mood lewat kabel (0 Senang, 1 Sedih, 2 Marah, 3 Ngantuk,
  4 Lapar) — berguna untuk uji animasi tanpa WiFi/HP,
- `B<level>|<0/1>\n` baterai iPhone (%) + status mengisi (juga bisa dari web).
- `X<dbm>\n` ubah daya pancar radio (2–20 dBm) untuk uji jangkauan hotspot;
  balasan `[rf] tx=...`. Contoh `X19.5`.
- `Q\n` jeda/aktifkan percobaan WiFi rumah. Saat dijeda radio hanya untuk
  hotspot — berguna memastikan hotspot terlihat tanpa gangguan STA.
- `Y\n` coba sambung dengan MAC alternatif, `Y0\n` kembali ke MAC pabrik
  (untuk menguji router yang memblokir MAC perangkat).
- `Z<client_id>|<refresh_token>[|<secret>]\n` isi kredensial Spotify lewat
  kabel; nilainya tidak pernah dicetak balik.
- `P{"p":1,"t":"judul","a":"artis","pr":1234,"du":234000}\n`
  lagu Spotify dari bridge PC (jalan tanpa WiFi; lihat bagian Spotify lewat
  kabel USB).
- `V\n` layar berikutnya; `V<0..8>\n` langsung pilih layar (0 wajah, 1 jam,
  2 navigasi, 3 cuaca, 4 notif, 5 spotify, 6 lirik, 7 sistem, 8 baterai).
- `F\n` kasih makan (sama dengan tombol `/feed` di web).
- `C\n` hapus semua notifikasi.
- `R\n` restart ESP32 dari serial.

Notifikasi WA/Telegram/MQTT langsung membuka layar **NOTIF** di OLED (kecuali
sedang makan atau memilih mood), jadi pesan tidak perlu dicari dengan tombol.

Pesan ke nomor sendiri ikut diteruskan secara default, supaya mudah diuji. Set
`IGNORE_SELF=1` kalau memang ingin diabaikan.

Jam & cuaca dikirim begitu kabel tersambung lalu diulang tiap 10 menit. Jadi jam
(`j:pc`) dan notif WA jalan lewat kabel tanpa WiFi rumah. Cuaca tetap butuh
internet untuk diambil dari Open-Meteo (lihat bagian 4), dan navigasi memakai
lokasi HP/web/IP — tidak ada modul GPS fisik. Kalau port bedanya:

```bash
set ESP_PORT=COM3 && npm start   # Windows CMD
$env:ESP_PORT="COM3"; npm start  # PowerShell
```

> Port COM8 harus bebas saat bridge jalan. Kalau mau upload firmware, matikan
> bridge dulu (`Ctrl+C`), karena Arduino CLI butuh port yang sama.

Scan QR yang muncul di terminal (WhatsApp > Perangkat tertaut). Alternatifnya,
buka `bridge/qr.txt` atau `bridge/qr.png` dengan aplikasi QR scanner. Sesi login
disimpan di folder `bridge/baileys_session`, jadi tidak perlu scan QR tiap kali.

> **QR tidak muncul / status `PERLU QR` terus?**
> Hapus folder `bridge/baileys_session`, lalu jalankan ulang `npm start`. Ini aman
> kalau belum pernah berhasil login. Jangan jalankan dua bridge bersamaan karena
> sama-sama memakai COM8.

### Opsi D — MQTT (kalau sudah punya broker)

Set `MQTT_HOST` di `config.h`. ESP32 subscribe ke:

```
mochi/<DEVICE_ID>/notify
```

Payload boleh JSON `{"from":"Budi","text":"halo"}` atau teks biasa.
Cocok kalau nanti mau disambung ke WhatsApp Cloud API (resmi) lewat webhook.

---

## 6. Telegram (paling gampang, resmi)

Tidak butuh PC menyala dan tidak butuh bridge — ESP32 langsung tanya
Telegram Bot API.

1. Chat **@BotFather** di Telegram -> `/newbot` -> ikuti langkahnya.
2. Masukkan token lewat halaman web ESP32 `http://192.168.4.1/`, bagian
   **bot Telegram** → kolom token → **Simpan token**. Tersimpan di NVS, jadi
   tidak perlu edit `config.h` atau upload ulang. Bisa juga lewat kabel:
   `K<token>\n`. Token tidak pernah dikirim balik ke browser/log.
3. Buka Telegram, cari bot kamu, tekan **Start**, lalu kirim pesan. Pesan akan
   muncul di layar **PESAN** dengan tag `[TG]`.

> ESP32 harus tersambung WiFi yang bisa internet (`WiFi rumah`) agar `getUpdates`
> jalan. Tanpa itu bot tetap tersimpan tapi tidak menerima pesan.

Catatan:
- Bot hanya menerima chat pribadi yang mengirim pesan ke dia. Untuk grup,
  tambahkan bot ke grup (matikan privacy mode lewat `/setprivacy` di BotFather
  kalau ingin bot membaca semua pesan grup).
- Saat boot, tumpukan update lama (maksimal 24 jam dari Telegram) dibuang,
  jadi inbox mulai bersih. Pesan yang datang setelah itu yang ditampilkan.
- ESP32 tanya server tiap 15 detik (`getUpdates`, timeout=0) dari task terpisah
  supaya handshake TLS tidak memblokir webserver/OLED. TLS memakai IPv4 dengan
  SNI/Host `api.telegram.org` (IPv6 sering ditolak di jaringan ini). Tidak ada
  port forwarding/webhook yang perlu disetel.
- Pesan lebih dari ~70 karakter dipotong di layar.
- Kirim `#batt 85 1` ke bot untuk mengisi baterai iPhone di OLED
  (`1` = sedang mengisi). Ini jalur paling enak untuk sync otomatis dari
  Shortcuts tanpa hotspot — lihat `docs/IPHONE_BATTERY.md`. Pesan lain tetap
  jadi notifikasi `[TG]` biasa.

---

## 7. Spotify — monitor lagu yang sedang diputar

ESP32 menanyakan lagu langsung ke **Spotify Web API** (tanpa PC/bridge), jadi
jalan juga kalau lagu diputar dari HP. Syaratnya ESP32 tersambung WiFi rumah
yang bisa internet. Hasilnya tampil di layar **SPOTIFY** OLED:

- header `SPOTIFY` + ikon play/pause + sumber data (`wifi` atau `USB`),
- judul memakai **lebar penuh**, sampai **2 baris** (dipotong rapi, bukan
  marquee), lalu nama artis,
- progress bar tipis, waktu berjalan / total durasi,
- ekualiser beranimasi saat diputar, tulisan `dijeda` saat pause.
- tanpa cover album — teks jadi lebih besar dan layar lebih bersih.

Data di-update tiap ~10 detik; access token di-refresh otomatis. Kalau belum ada
kredensial, layar menampilkan alamat web yang sedang aktif; kalau tidak ada lagu,
muncul petunjuk `Buka Spotify lalu play`.

### Cara menghubungkan (satu perintah)

1. Buka `https://developer.spotify.com/dashboard` → **Create app** → salin
   **Client ID**.
2. Di app itu → **Edit settings** → **Redirect URIs**, tambahkan persis
   `http://127.0.0.1:8888/callback` → **Save**.
3. Di PC, jalankan (ganti `<client_id>` dengan punya kamu):

   ```powershell
   & 'D:\nodejs\node.exe' 'C:\mochi-dasai\bridge\spotify_auth.js' <client_id>
   ```

4. Browser terbuka → login Spotify → **Agree**. Selesai.

Script otomatis menukar izin jadi refresh token, lalu **mengisi sendiri**
Client ID + refresh token ke mochi (`http://192.168.1.50/spotify`). Tidak ada
yang perlu di-copy/paste, dan client secret tidak wajib (memakai PKCE).

Setelah itu putar lagu dan tekan **Tampilkan lagu di OLED** (atau
`/menu?pick=spotify`). Kalau perlu mengulang, jalankan perintah yang sama lagi.

Kredensial tersimpan di NVS dan tidak pernah dikirim balik ke browser maupun
dicatat di Serial. File bantu `bridge/spotify_token.txt` dan
`bridge/spotify_client_id.txt` sudah gitignored. Refresh token yang diganti
Spotify juga disimpan ulang otomatis. Scope: `user-read-currently-playing` dan
`user-read-playback-state`.

| Endpoint | Fungsi |
|---|---|
| `/spotify` | status koneksi + lagu saat ini (tanpa kredensial) |
| `/spotify?cid=...&refresh=...` | simpan kredensial (secret opsional) |
| `/spotify?clear=1` | hapus kredensial |

Kalau `spotify_error` berisi `refresh ditolak`, berarti refresh token dicabut —
jalankan ulang `spotify_auth.js`. Tanpa WiFi rumah, data terakhir tetap tampil
tetapi tidak diperbarui.

### Lirik tersinkron (lrclib.net)

Menu **Lirik** (atau `/menu?pick=5`) membuka layar lirik lagu yang sedang
diputar. ESP32 mengambil sendiri dari **lrclib.net** (`/api/get`) memakai judul,
artis, dan durasi lagu — tidak perlu API key dan tidak lewat PC.

- Kalau tersedia `syncedLyrics` (format LRC `[mm:ss.xx]`), baris aktif
  mengikuti posisi lagu; OLED menampilkan baris sebelumnya, baris aktif
  (huruf lebih besar, boleh 2 baris), lalu 1–2 baris berikutnya.
- Kalau hanya ada `plainLyrics`, teks dibagi rata sepanjang durasi lagu.
- Lirik disimpan per lagu; kalau tidak ketemu dicoba lagi tiap ~5 menit.
  Pengambilan dibatasi 20 detik, plus watchdog 45 detik supaya task polling
  tidak macet kalau jaringan putus di tengah jalan.
- Fetch pertama butuh beberapa detik (handshake TLS); selama itu muncul
  `mencari lirik...`. Baris yang sedang aktif juga tampil di kartu Spotify
  pada web ESP (`spotify_lyric_now`).

> Lirik butuh internet. Kalau board hanya tersambung USB tanpa WiFi, lagu tetap
> tampil lewat bridge tetapi lirik tidak bisa diambil.

### Spotify lewat kabel USB (kalau WiFi board bermasalah)

Kalau ESP32 tidak bisa memancar/menyambung WiFi, lagu tetap bisa tampil di OLED:
bridge PC mengambil lagu dari Spotify lalu mengirimnya lewat COM8. Fitur ini
menyatu di `bridge_baileys.js` (satu proses, satu port COM8, tidak berebut).

1. Pastikan `bridge/spotify_token.txt` sudah ada (hasil langkah di atas).
2. Jalankan bridge seperti biasa: `npm start` di folder `bridge`.
3. Layar **SPOTIFY** (`/menu?pick=spotify`) otomatis menampilkan judul, artis,
   status play/pause, dan progress bar. Update tiap 10 detik.

Bridge mengirim baris serial
`P{"p":1,"t":"judul","a":"artis","pr":...,"du":...}`
(format JSON supaya judul boleh mengandung karakter apa pun). Kalau PC
berhenti mengirim >30 detik, status play otomatis berubah jadi `pause`. Data
WiFi (kalau suatu saat board bisa internet) tetap dipakai sebagai cadangan:
bridge yang aktif menang, dan polling WiFi berhenti selama data kabel masih
segar.

> PC harus menyala dan bridge harus jalan. Token tidak pernah dicetak ke log;
> file `bridge/spotify_token.txt` tetap gitignored.

### Web lewat kabel USB (cadangan kalau WiFi bermasalah)

Firmware punya web sendiri di `http://192.168.1.50/` dan hotspot
`http://192.168.4.1/`, tetapi keduanya butuh radio WiFi board. Kalau board
sedang tidak mau menyambung/memancar, bridge PC bisa menyajikan halaman web
alternatif lewat kabel:

1. Jalankan bridge: `npm start` di folder `bridge` (atau klik 2×
   `start_bridge.bat`).
2. Buka `http://localhost:8080/` di PC, atau `http://<IP-PC>:8080/` dari HP
   yang tersambung WiFi yang sama (IP dicetak di log bridge, mis.
   `[web] http://192.168.1.5:8080/ (dari HP)`).
3. Yang bisa dilakukan: lihat lagu Spotify (judul, artis, progress bar), ganti
   layar, ganti mood, kasih makan, hapus notif, segarkan cuaca/jam, jeda WiFi,
   kirim notifikasi, dan restart ESP.

Halaman ini hanya ada selama bridge jalan; perintahnya diterjemahkan jadi
perintah serial `V`, `F`, `C`, `M`, `N`, `Q`, `R` di atas. Halaman web asli di
ESP tetap yang paling lengkap (GIF, peta, cari lokasi, dll.) dan otomatis
dipakai lagi begitu board tersambung ke WiFi.

> Port bisa diganti: `set WEB_PORT=9090 && npm start` (CMD) atau
> `$env:WEB_PORT="9090"; npm start` (PowerShell). Windows mungkin menanyakan
> izin firewall sekali saat pertama jalan — izinkan untuk jaringan privat.

## 8. Kalau ada masalah

| Gejala | Cek |
|---|---|
| OLED blank | alamat I2C (0x3C/0x3D), SDA/SCL tertukar, pin di `config.h` |
| OLED bergeser/noise | layar pakai driver SH1106 -> set `OLED_SH1106 1` |
| OLED garis-garis acak | cek `/face?frame=45`: kalau tetap rusak, masalah kabel/I2C (turunkan `Wire.setClock` ke `100000`) |
| Hotspot muncul sebentar lalu hilang | dicek: tx 13 dBm membuat beacon tidak keluar; pakai 8,5 dBm. retry STA dibatasi + auto-reconnect dimatikan. Kalau masih hilang, cek catu USB |
| Board tidak terdeteksi | kabel USB data (bukan charge-only), tahan BOOT saat upload |
| Jam `--:--` | buka `http://192.168.4.1` di HP yang tersambung hotspot `mochi-dasai`, atau tekan **Set jam dari HP sekarang**; cek `clock_src` di `/api/status` |
| Cuaca kosong | WiFi rumah ditolak/putus; kirim cuaca dari PC lewat serial `W<temp>\|<rh>\|...`, atau perbaiki kredensial router di `config_local.h` |
| Lokasi kosong | kirim lokasi HP lewat `/location?src=hp` (butuh HTTPS), biarkan pakai geolokasi IP, atau isi manual `/location?lat=...&lon=...` |
| Telegram tidak masuk | token salah/kedaluwarsa, bot belum di-`/start`, WiFi rumah belum dapat IP; cek Serial `[tg]` (`connect=1`, `http=200`, `body=...`) |
| Web lewat INDRA tidak terbuka | cek `http://192.168.1.50/` dan `ping 192.168.1.50`; pastikan IP tidak bentrok DHCP; mDNS `mochi-01.local` butuh HP/PC di jaringan yang sama |
| Web hanya jalan saat kabel USB dicolok | bukan syarat web, tapi daya. Cabut USB lalu nyalakan sakelar baterai; kalau OLED mati berarti board tidak dapat daya. Cek `boot_count`/`reset` di `/api/status` setelah hidup lagi: `reset: power-on`/`brownout` = board memang boot ulang |
| Hotspot `mochi-dasai` hilang timbul | channel hotspot beda dengan router; samakan `AP_CHANNEL` dengan channel router, jauhkan ESP dari sumber daya lemah |
| Hotspot **sama sekali** tidak terlihat di HP maupun PC (padahal `[ap] softAP=1`) | uji dengan sketch AP minimal; kalau tetap tak terlihat di jarak <10 cm, pemancar board bermasalah: cek antena (konektor u.FL perlu antena, komponen 0Ω dekat antena), ganti kabel/port USB (catu lemah membuat PA lemah), atau ganti board. Bukan masalah channel/password |
| Spotify tidak tampil | cek `spotify_error` di `/api/status`; `refresh ditolak` → ulangi `spotify_auth.js`; pastikan redirect URI dan Test User di Dashboard sesuai, lagu sedang diputar, WiFi rumah aktif |
| Lirik kosong / `tidak ada` | cek `spotify_lyrics_msg` dan log `[lrc]`; butuh WiFi + lagu yang ada di lrclib.net. Judul/artis yang aneh (fitur, remix) kadang tidak ketemu — coba lagu lain |
| ESP restart sendiri | catu daya lemah atau brownout; pakai kabel USB pendek |
| Layar patah-patah | normal; refresh 10 fps, fetching cuaca sesekali memblokir ~1-2 s |
| Hotspot muncul lalu hilang | cek log `[ap]`/`[wifi]` di Serial. Penyebab dulu: auto-reconnect STA + tx 13 dBm. Sekarang retry dibatasi, tx 8,5 dBm, ada watchdog AP |
| Wajah jadi garis-garis | buka `http://192.168.4.1/face?frame=45` — kalau tetap garis, cek kabel SDA/SCL; kalau normal, masalahnya di transisi frame |

---

## 9. Batasan & ide lanjutan

- C3 single core, tanpa PSRAM: animasi wajah ±15 fps (delay 60/70 ms dari GIF), layar lain 10 fps supaya bus I2C tidak penuh.
- Cuaca: Open-Meteo (gratis, tanpa API key), update tiap 10 menit.
- Navigasi: rute OSRM + panah kompas, memakai lokasi HP/web/IP (tanpa modul GPS).
- Jam: setelah mati lampu / RTC reset, set ulang dari HP, kabel, atau NTP.
- Ide: tampilkan pesan penuh dengan scroll, grafik suhu, jam alarm, casing 3D print,
  tombol fisik supaya tidak perlu buka HP untuk pindah layar.

### Animasi wajah (idle + mood)

Frame ada di `include/mood_frames.h` (6 set × 75 frame, 128x64 1-bit, PROGMEM):

| Kondisi | GIF | Set |
|---|---|---|
| Idle (belum ada mood dipilih) | `happy.gif` | 5 |
| Senang | `happy_2.gif` | 0 |
| Sedih | `love.gif` | 1 |
| Marah | `angry.gif` | 2 |
| Ngantuk | `embarrassed.gif` | 3 |
| Lapar | `excited_2.gif` | 4 |

Diputar looping di `drawFace()` (`src/main.cpp`) dengan delay asli 60/70 ms per
frame. Splash restart dan diagnosa `/face?frame=N` memakai set idle. Generator
memilih **satu ambang stabil per GIF di "lembah" histogram** (bukan di puncak),
plus **ordered dithering Bayer 4x4 hanya di piksel dekat ambang** (±15).

Ambang di lembah penting: kalau ambang jatuh di puncak histogram, pergeseran
kecerahan 0,5 level antar frame bisa membalik ribuan piksel sekaligus sehingga
wajah kelihatan berubah-ubah/berkedip. Dengan ambang di lembah, bentuk wajah
stabil; dithering melunakkan pinggirannya di OLED 1-bit. Catatan: OLED 128x64
cuma bisa hitam/putih, jadi gradasi GIF tetap tampil sebagai pola titik halus.

File animasi lama (`dasai_frames.h`, `mochi_gif.h`, `mochi_frames.h`) sudah
dihapus. `include/mochi_web_gif.h` berisi versi kecil `happy.gif` untuk
endpoint `/mochi.gif`.

| Mau ubah | Di mana |
|---|---|
| ganti GIF mood/idle | edit `$gifs` di `tools/make_mood_frames.ps1`, lalu jalankan `powershell -File tools\make_mood_frames.ps1` |
| crop / target kecerahan | `-CropX -CropY -CropW -CropH -TargetWhite -MinThreshold` di script tersebut |
| kehalusan pinggiran | `-DitherAmp` / `-DitherBand` di script tersebut (0 = matikan dithering) |
| kecepatan animasi | `MOOD_DELAYS` di `include/mood_frames.h` (unit 10 ms) |
| label mood kecil | `drawMoodBadge()` di `src/main.cpp` |

### Navigasi otomatis (turn-by-turn)

Cukup masukkan tujuan, ESP32 yang menentukan belokannya:

1. Posisi diambil berurutan dari: lokasi HP/browser lewat `/location?src=hp` →
   geolokasi IP → titik default `HOME_LAT/HOME_LON`. Buka halaman web di HP
   lewat tunnel HTTPS (`lokasi_hp.bat`) dan biarkan **Ikuti lokasi HP otomatis**
   aktif; posisi HP dikirim otomatis lewat `watchPosition()` setiap bergeser
   ≥5 m (maks. 1× per 5 detik).
2. Buka halaman web → **navigasi otomatis**.
3. Ketik nama tempat di **Cari tempat** (misal `Monas Jakarta`) → klik **Cari**;
   koordinat tujuan otomatis terisi. Boleh juga isi `latitude`/`longitude`
   langsung.
4. Klik **Mulai navigasi**. OLED langsung menampilkan panah belokan pertama.
   Di Android, tautan **Buka rute di Google Maps (aplikasi HP)** membuka
   aplikasi Google Maps dengan rute ke tujuan yang sama (butuh internet di HP).

Selanjutnya **otomatis**: saat kamu bergerak, jarak ke belokan dihitung mundur
dari posisi terbaik yang tersedia, dan panah berganti ke belokan berikutnya.
Sesampainya di tujuan muncul **TIBA DI TUJUAN**. Tombol **Hentikan navigasi**
mengakhiri rute.

Rute diambil dari **OSRM** lewat **HTTP biasa** (`routing.openstreetmap.de`,
cadangan `router.project-osrm.org`). Di jaringan ini TLS/HTTPS ke host OSRM
sering gagal, jadi HTTP dicoba lebih dulu dan HTTPS hanya cadangan. Geocoding
memakai **Nominatim** (HTTPS, akurat untuk nama tempat) dengan cadangan
**Open-Meteo geocoding** lewat HTTP biasa, jadi pencarian tetap jalan walau TLS
Nominatim sedang gagal. Kalau server rute tetap tidak bisa diajak bicara (WiFi
belum join `WiFi rumah`, internet mati, atau OSRM sibuk), firmware otomatis
memakai **panah kompas langsung ke tujuan** (8 arah + jarak + derajat), jadi
navigasi tetap bisa dipakai. Tombol **Panah kompas (tanpa rute)** memaksa mode
ini. Akurasi geocoding IP setingkat kota.

Kalau pencarian gagal, pesan di halaman web sekarang menyebut alasan aslinya
(`WiFi mati`, `Server sibuk`, atau `Tempat tidak ditemukan`). Query pendek
sering miss; tambahkan nama kota, misal `Monas` → `Monas Jakarta`. ESP32 juga
mencoba ulang otomatis dengan `, Indonesia` kalau hasil pertama kosong.
Nominatim membatasi 1 request/detik, jadi jeda sekitar 1 detik antar pencarian.

Endpoint:

```
/goto?lat=-6.1754&lon=106.8272     mulai rute otomatis (OSRM)
/goto?nogeo=1&lat=-6.1754&lon=106.8272  panah kompas tanpa OSRM
/find?q=Monas%20Jakarta            cari tempat -> lat/lon
/goto?stop=1                       hentikan rute
```

Status rute ada di `/api/status`: `route_active`, `route_total`, `nav`, `nav_dist`.

### Rute manual (cadangan)

Tanpa rute otomatis, panah bisa dikirim satu per satu dari HP:

```
http://192.168.4.1/nav?kind=left&dist=200&road=Jl.%20Sudirman
```

> Alamat: `192.168.4.1` — HP/PC harus tersambung ke hotspot `mochi-dasai`
> (password `mochi1234`, channel sama dengan `AP_CHANNEL`). Alamat LAN
> (`192.168.1.x`) hanya muncul kalau ESP berhasil join WiFi rumah saat boot.

| Parameter | Isi |
|---|---|
| `kind` | `straight` `left` `right` `slightleft` `slightright` `uturn` `roundabout` |
| `dist` | jarak ke belokan dalam meter (`50`, `200`, atau `1200` → otomatis tampil km) |
| `road` | nama jalan, maksimal ~24 karakter |

Selama rute aktif (30 menit sejak kiriman terakhir) layar tidak ikut pindah
otomatis, jadi panah belokan tetap kelihatan. Mode kompas juga memperbarui
`nav.at` tiap detik supaya tidak kedaluwarsa selama posisi masih dikirim.

---

## Chronos dari Play Store (BLE, opsional)

Firmware bisa menerima **semua data dari aplikasi Chronos** (fbiego) lewat
Bluetooth BLE. Aktifkan dengan `HAS_CHRONOS 1` di `include/config.h`; nama
perangkat BLE default `Mochi Dasai` (`CHRONOS_NAME`).

Cara pairing:

1. Nyalakan Bluetooth HP, install Chronos dari Play Store.
2. Di Chronos buka **Watch / Pair / Search**, pilih **Mochi Dasai**.
3. Izinkan akses notifikasi saat diminta agar notif bisa diteruskan.

Data yang diterima Chronos:

| Data | Tampilan di mochi |
|---|---|
| Jam | `clock_src` jadi `hp` (jam tidak perlu NTP/hotspot) |
| Notifikasi & panggilan | masuk layar Notif (app / pengirim / pesan) |
| Navigasi (Maps / OsmAnd) | panah belokan, jarak, nama jalan di layar Navigasi |
| Cuaca | layar Cuaca (kode ikon Chronos dipetakan ke kode cuaca mochi) |
| Baterai HP | layar Monitor HP |
| Musik | layar Spotify / Now playing |
| Find watch | OLED menampilkan "HP MENCARI..." |

Status sambungan bisa dicek di `/api/status`: `chronos`, `chronos_connected`,
`chronos_addr`.

Catatan: ESP32-C3 memakai **satu radio** untuk WiFi dan BLE. Hotspot/web mochi
tetap berjalan, tetapi stabilitas coexistence WiFi+BLE perlu diuji di perangkat
(asal data tetap bisa diambil dari web/APK bila BLE sedang terganggu).
