# APK Android — Mochi Dasai (native)

Aplikasi **native** (bukan WebView/browser) untuk mengontrol & memantau mochi
dasai lewat API ESP32. Dibuat tanpa AndroidX/Gradle; UI dari widget Android
asli bergaya **Pixel OS / Material You**.

- **File:** `android-app/MochiDasai.apk`
- **Package:** `com.xx1ndr.mochi`
- **minSdk 23** (Android 6.0), **targetSdk 34**
- **Izin:** INTERNET, ACCESS_NETWORK_STATE, ACCESS_WIFI_STATE,
  ACCESS_FINE_LOCATION, ACCESS_COARSE_LOCATION
- **Ukuran:** ± 70 KB

Aplikasi ini **tidak** memuat halaman web. Semua data diambil dari JSON
`/api/status`, dan tombol memanggil endpoint aksi firmware (`/next`, `/feed`,
`/mood`, `/clear`, `/find`, `/goto`, `/battery`, `/location`, `/notify`).

## Tab

| Tab | Isi |
|---|---|
| **Beranda** | Jam, tanggal, suasana + layar aktif, cuaca, kartu baterai HP, jaringan, notif, Spotify. Aksi: Layar berikut, Beri makan, Segarkan, Suasana (5 mood), Tampilan (pilih layar OLED 0–11). |
| **Notif** | Notif terakhir dari mochi + 40 notif terakhir yang diteruskan HP ini. **Hapus di mochi** → `/clear`. |
| **Navigasi** | Cari tempat (`/find`) → **Kirim ke mochi** (`/goto`). **Navigasi GPS · Google Maps** membuka navigasi turn-by-turn di HP. Bisa tempel **link Google Maps** (koordinat diambil otomatis). |
| **Monitor** | Baterai, jaringan, status izin notifikasi, sakelar penerusan notif, **Akses notifikasi**, **Alamat mochi**, **Kirim lokasi**. |

## Alamat mochi

Disimpan di `SharedPreferences` (`base_url`). Default:

1. `http://192.168.1.50/` — WiFi rumah `INDRA`
2. `http://mochi-01.local/` — mDNS
3. `http://192.168.4.1/` — hotspot `mochi-dasai`

Ganti kapan saja lewat **Monitor → Alamat mochi**. Baris status di bawah judul
menampilkan “tersambung · <alamat>” atau “tidak tersambung”.

## Mode offline (tanpa kuota)

- **Deteksi hotspot:** kalau SSID HP berawalan `mochi`, APK mencoba
  `http://192.168.4.1/` lebih dulu supaya tidak menunggu IP rumah timeout.
- **Urutan alamat:** alamat terakhir yang berhasil, hotspot `192.168.4.1`,
  IP rumah `192.168.1.50`, lalu `mochi-01.local`. Alamat yang berhasil
  disimpan otomatis ke `base_url`.
- **Paksa lewat WiFi:** request ke alamat lokal memakai
  `Network.openConnection()` pada jaringan WiFi. Ini penting karena Android
  sering menganggap hotspot tanpa internet sebagai "offline" lalu mengarahkan
  trafik ke data seluler.
- **Captive portal:** firmware menjalankan DNS catch-all, jadi semua domain
  dijawab `192.168.4.1` dan HP biasanya langsung menampilkan **Masuk ke
  jaringan / Sign in**. Pilih **Tetap sambung / Stay connected**.
- **Tanpa internet tetap jalan:** kontrol OLED, menu/mood/makan, jam dari HP,
  notifikasi, monitor baterai, dan navigasi **panah kompas** (`/goto?...&nogeo=1`).
- **Butuh internet:** Spotify, Telegram, cuaca, pencarian nama tempat, rute
  OSRM, dan Google Maps turn-by-turn (kecuali peta offline sudah diunduh).
- **Tab Monitor:** ada tombol **Setelan WiFi / hotspot mochi** serta baris
  WiFi dan status internet.

## Monitoring otomatis

- **Baterai + jaringan** — saat app dibuka dan tiap 10 menit (hanya kalau level
  berubah ≥5%, status cas berubah, atau jaringan berubah) mengirim
  `/battery?level=<0-100>&charging=<0|1>&net=wifi|data|off`.
  Tidak perlu MacroDroid/Shortcuts.
- **Notifikasi Android** — `MochiNotifService` (NotificationListenerService)
  membaca notifikasi baru, menyimpan 40 terakhir secara lokal, lalu **POST JSON**
  `{"src","from","text"}` ke `/notify`. Label `src` otomatis: WhatsApp `WA`,
  Telegram `TG`, Instagram `IG`, lainnya `HP`. Butuh izin **Akses notifikasi**.
  Ringkasan grup & notifikasi layanan latar dilewati; teks dipotong 120
  karakter; duplikat <3 detik diabaikan.
- **Lokasi** — GPS HP dikirim ke `/location?src=hp`. Diperlukan karena browser
  memblokir `navigator.geolocation` di `http://192.168.x.x` (butuh HTTPS).

Firmware menampilkannya di layar **MONITOR HP** (baterai, cas, wifi/data,
jumlah notif belum dibaca).

## Navigasi GPS (Google Maps)

Di tab **Navigasi**:

- Ketik nama tempat → **Cari** (`/find` memakai geocoder di ESP32), lalu
  **Kirim ke mochi** (`/goto`) untuk rute OSRM + panah kompas di OLED.
- **Navigasi GPS · Google Maps** membuka aplikasi Google Maps dengan
  navigasi turn-by-turn (`google.navigation:q=<lat>,<lon>&mode=d`), memakai
  GPS HP. Penting: **koma koordinat tidak di-encode** (bukan `%2C`) supaya
  rute terbaca. Urutan percobaan: paket `com.google.android.apps.maps` →
  intent tanpa paket (Maps Go/nama lain) → `https://www.google.com/maps/dir/`
  (app atau browser) → `geo:`.
- **Tempel link Google Maps** (mis. `https://maps.google.com/.../@-7.65,111.33,...`
  atau `!3d..!4d..` / `?q=lat,lon`) → koordinat dibaca otomatis dari link.
  Link yang ditempel bisa langsung dinavigasi tanpa menekan **Cari** dulu.
- **Lihat peta** membuka `geo:` ke tujuan; **Hentikan** → `/goto?stop=1`.
- Kalau tombol tidak membuka apa pun, pastikan aplikasi **Google Maps**
  terpasang dan tidak dinonaktifkan. Tanpa Maps, tombol membuka Google Maps
  di browser.

### Share lokasi langsung dari Google Maps

Tidak perlu mencari ulang tempat di dalam app:

1. Buka **Google Maps** → pilih tempat → **Share** (Bagikan).
2. Pilih **Mochi Dasai** (terdaftar sebagai tujuan share `text/plain`).
3. App terbuka di tab **Navigasi**, membaca koordinat dari teks/link Maps,
   lalu otomatis mengirim rute ke mochi (`/goto`).

Cara kerjanya: `ACTION_SEND` (`EXTRA_TEXT`) atau link `geo:` dibaca oleh
`handleSharedIntent()`; koordinat diambil dari pola `@lat,lon`,
`!3d..!4d..`, `?q/ll/destination/daddr/...`, `geo:`, atau pasangan angka.
Link pendek (`maps.app.goo.gl`) diikuti redirect-nya; kalau tetap tidak ada
koordinat, nama tempat dicari lewat geocoder ESP32 (`/find`).
`onNewIntent()` membuat share tetap diproses walau app sudah terbuka.

## Tampilan

Gaya **Pixel OS / Material You**, tanpa AndroidX:

- latar `#0E0F12`, permukaan `#17181C`, chip `#26282E`;
- judul besar *Mochi* + *Dasai* beraksen, baris status dengan titik sambung;
- kartu sudut membulat (`GradientDrawable`) + garis tepi tipis, chip pil,
  hero card bergradasi mengikuti aksen;
- **bottom navigation melayang** (pil membulat, elevasi, margin) dengan ikon
  vektor garis (rumah, lonceng, panah, ponsel) yang digambar lewat `Canvas`,
  bukan resource drawable;
- aksen mengikuti `system_accent1_200` di Android 12+, cadangan `#3DDC97`;
- ikon **mochi** (wajah + daun) adaptif + **monochrome layer** untuk ikon
  bertema Android 13+, serta ikon legacy per density.

> Pilih layar OLED (`Tampilan`) sudah dipetakan benar: *Menu*, *Ubah mood*,
> dan *Makan* tidak lewat `/next` (yang hanya memutar layar 0–8), tetapi ke
> `/menu?open=1`, `/menu?pick=mood`, dan `/feed`; *Wajah* ke `/menu?close=1`.

## Struktur proyek

```
android-app/
  AndroidManifest.xml
  build_apk.ps1                  # build tanpa Gradle
  make_icon.ps1                  # gambar ulang semua ikon (GDI+, tanpa alat desain)
  res/drawable/ic_launcher.png   # fallback
  res/drawable/ic_launcher_foreground.png  # mochi berwarna
  res/drawable/ic_launcher_monochrome.png  # siluet putih
  res/mipmap-*/ic_launcher.png   # legacy per density
  res/mipmap-anydpi-v26/ic_launcher.xml
  res/values/strings.xml
  res/values/colors.xml
  src/com/xx1ndr/mochi/MainActivity.java
  src/com/xx1ndr/mochi/MochiNotifService.java
  MochiDasai.apk                 # hasil build, tidak di-commit
```

Tidak ada AndroidX, tidak ada Gradle.

## Ikon aplikasi

Ikon digambar oleh `android-app/make_icon.ps1` (System.Drawing), jadi tidak
butuh file desain:

```powershell
powershell -ExecutionPolicy Bypass -File android-app\make_icon.ps1
```

Yang dihasilkan: mochi krim gemuk dengan wajah dasai (dua mata besar + mulut
`ω` + pipi blush) dan daun mint di bahu kiri, di atas latar hijau gelap
bergradasi. Skrip menulis `mipmap-mdpi..xxxhdpi`, `drawable/ic_launcher.png`,
serta lapisan `ic_launcher_foreground` + `ic_launcher_monochrome` untuk
adaptive icon (Material You). Komposisi sudah muat area aman 66dp/108dp,
jadi tidak terpotong di mask bulat/squircle. Warna latar adaptive ada di
`res/values/colors.xml` (`ic_launcher_background`).

## Build

Butuh:

- Android SDK dengan `build-tools` (aapt2, d8, zipalign, apksigner) dan
  `platforms/android-34`
- JDK 17/21 (`JAVA_HOME` atau JDK di `~/.gradle/jdks`)

```powershell
powershell -ExecutionPolicy Bypass -File android-app\build_apk.ps1
```

Tahapan script:

1. `aapt2 compile` resource → `build/res/*.flat`
2. `aapt2 link` manifest + resource + `R.java`
3. `javac` (source/target 8, `-bootclasspath android.jar`)
4. `d8` → `classes.dex`
5. `aapt add classes.dex` → `zipalign -p 4`
6. `apksigner` dengan `%USERPROFILE%\.android\debug.keystore`
   (dibuat otomatis oleh `keytool`)

Hasil: `android-app/MochiDasai.apk`. Verifikasi manual:

```powershell
& "$env:LOCALAPPDATA\Android\Sdk\build-tools\36.0.0\apksigner.bat" verify --verbose android-app\MochiDasai.apk
```

APK ditandatangani dengan **debug keystore**. Untuk Play Store, ganti dengan
keystore rilis dan naikkan `versionCode` di `AndroidManifest.xml`.

## Install

Lewat adb:

```powershell
& "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe" install -r android-app\MochiDasai.apk
```

Tanpa kabel: kirim APK ke HP, buka, izinkan install dari sumber tidak dikenal.

Kalau update ditolak (`INSTALL_FAILED_UPDATE_INCOMPATIBLE`), uninstall dulu
karena tanda tangan berbeda:

```powershell
adb uninstall com.xx1ndr.mochi
```

## Catatan teknis

- `android:usesCleartextTraffic="true"` wajib karena firmware memakai HTTP
  biasa di jaringan lokal.
- API HTTP lewat `HttpURLConnection` di thread latar; hasil JSON di-parse
  `org.json` lalu diperbarui di UI thread.
- `/api/status` di-poll tiap 5 detik saat app terbuka.
- `MochiNotifService` memakai
  `android.permission.BIND_NOTIFICATION_LISTENER_SERVICE` (permission sistem)
  dan `android:exported="true"` supaya bisa di-bind SystemUI. Service membaca
  alamat dari `SharedPreferences` yang sama dengan activity.
- `<queries>` intent MAIN/LAUNCHER agar nama aplikasi pengirim notifikasi
  terbaca di Android 11+ (tanpa `QUERY_ALL_PACKAGES`).
- Baterai/jaringan hanya ditulis ke NVS firmware kalau berubah, supaya flash
  tidak cepat aus saat app melapor tiap 10 menit.
- `Back` HP kembali ke tab Beranda lebih dulu, baru keluar.

## Uji cepat

1. Buka APK saat HP di WiFi `INDRA` → tab **Beranda** menampilkan jam, cuaca,
   baterai, jaringan, notif. Status “tersambung · …”.
2. **Beranda → Layar berikut / Tampilan** → OLED mochi berganti layar.
3. **Suasana** → pilih *Marah* → mochi berubah mood.
4. Tab **Navigasi** → ketik tempat → **Cari** → **Kirim ke mochi** → OLED
   menampilkan rute. Tekan **Navigasi GPS · Google Maps** → Google Maps
   turn-by-turn terbuka.
5. Tempel link Google Maps ke kolom → **Cari** → koordinat muncul.
6. Tab **Notif** → kirim pesan WhatsApp/Telegram → notif masuk (OLED pindah,
   daftar di app bertambah). **Hapus di mochi** membersihkan.
7. Tab **Monitor** → **Akses notifikasi** → aktifkan **Mochi Dasai**;
   **Alamat mochi** → `192.168.4.1` saat pakai hotspot.
