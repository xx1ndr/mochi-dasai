# APK Android — Mochi Dasai

APK kecil (WebView wrapper) supaya web mochi bisa dibuka seperti aplikasi:
tanpa mengetik alamat, satu tekan untuk peta dan kirim lokasi HP.

- **File:** `android-app/MochiDasai.apk`
- **Package:** `com.xx1ndr.mochi`
- **minSdk 23** (Android 6.0), **targetSdk 34**
- **Izin:** INTERNET, ACCESS_NETWORK_STATE, ACCESS_FINE_LOCATION,
  ACCESS_COARSE_LOCATION
- **Ukuran:** ± 25 KB

## Kenapa ada tombol "Lokasi"

Browser memblokir `navigator.geolocation` di halaman `http://192.168.x.x`
(harus HTTPS atau `localhost`). Tombol **Lokasi** di APK mengambil posisi HP
lewat `LocationManager` Android, lalu mengirimnya langsung ke firmware:

```
GET http://<alamat-mochi>/location?lat=<lat>&lon=<lon>&src=hp
```

Firmware menyimpannya di NVS dan memakainya untuk cuaca, peta, dan rute.
Alternatif lama tetap ada: `bridge\lokasi_hp.bat` (cloudflared) atau isi
koordinat manual di halaman web.

## Tombol di APK

| Chip | Fungsi |
|---|---|
| **Alamat** | Ubah/simpan alamat mochi di `SharedPreferences` |
| **Peta** | Buka `<alamat>/maps` |
| **Lokasi** | Ambil GPS HP, kirim ke `/location?src=hp` |
| **Monitor** | Status HP, izin notifikasi, sakelar penerusan notif, muat ulang |
| **Muat** | Muat ulang halaman |

APK adalah **agen monitoring HP**:

- **Baterai + jaringan** — saat dibuka dan tiap 10 menit (hanya kalau level
  berubah ≥5%, status cas berubah, atau jaringan berubah) mengirim
  `/battery?level=<0-100>&charging=<0|1>&net=wifi|data|off`.
  Tidak perlu MacroDroid/Shortcuts.
- **Notifikasi Android** — `MochiNotifService` (NotificationListenerService)
  membaca notifikasi baru lalu memanggil
  `/notify?src=WA&from=<judul>&text=<isi>`. Label `src` dipetakan otomatis:
  WhatsApp `WA`, Telegram `TG`, Instagram `IG`, lainnya `HP`.
  Butuh izin **Akses notifikasi** (dibuka dari chip Monitor).
  Ringkasan grup dan notifikasi layanan latar dilewati; teks dipotong 120
  karakter; duplikat <3 detik diabaikan.

Firmware menampilkannya di layar **MONITOR HP** (baterai, cas, wifi/data,
jumlah notif belum dibaca) dan di kartu **monitor HP** pada web.

Alamat default dicoba berurutan saat pertama buka:

1. `http://192.168.1.50/` — WiFi rumah `INDRA`
2. `http://mochi-01.local/` — mDNS
3. `http://192.168.4.1/` — hotspot `mochi-dasai`

Kalau alamat tersimpan sendiri (bukan salah satu default), APK tidak
mencoba alamat lain; tampil halaman bantuan **Tidak bisa terhubung**.

Baris status di bawah judul menampilkan alamat yang sedang tersambung atau
pesan gagal. Halaman error bawaan WebView diganti kartu bantuan berwarna
gelap.

## Tampilan

Gaya **Pixel OS / Material You**, tanpa AndroidX:

- latar `#101114`, permukaan `#17181B`, chip `#23252B`;
- judul besar *Mochi Dasai* + baris status kecil;
- aksi berupa **chip pil** yang bisa digeser horizontal;
- WebView di dalam **kartu sudut membulat** (20dp, `clipToOutline`);
- aksen mengikuti warna sistem `system_accent1_200` di Android 12+, cadangan
  hijau `#3DDC97`;
- ikon adaptif (background gelap + cincin/M) dan **monochrome layer** untuk
  ikon bertema Android 13+.

## Struktur proyek

```
android-app/
  AndroidManifest.xml
  build_apk.ps1                  # build tanpa Gradle
  res/drawable/ic_launcher.png   # fallback
  res/drawable/ic_launcher_foreground.png
  res/drawable/ic_launcher_monochrome.png
  res/mipmap-*/ic_launcher.png   # legacy per density
  res/mipmap-anydpi-v26/ic_launcher.xml
  res/values/strings.xml
  res/values/colors.xml
  src/com/xx1ndr/mochi/MainActivity.java
  src/com/xx1ndr/mochi/MochiNotifService.java
  MochiDasai.apk                 # hasil build, tidak di-commit
```

Tidak ada AndroidX, tidak ada Gradle. UI dibuat dari kode (`LinearLayout`,
`TextView` chip, `HorizontalScrollView`, `WebView`) dan drawable program
(`GradientDrawable`, `RippleDrawable`).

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

APK ditandatangani dengan **debug keystore**. Untuk rilis ke Play Store,
ganti dengan keystore rilis dan naikkan `versionCode` di
`AndroidManifest.xml`.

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
- `shouldOverrideUrlLoading` membuka host **selain** alamat mochi di aplikasi
  luar (Google Maps, OSM). Link internal tetap di WebView.
- Geolocation WebView diizinkan otomatis (`onGeolocationPermissionsShowPrompt`)
  untuk jaga-jaga kalau nanti dibuka lewat HTTPS.
- `onReceivedError` main-frame memicu fallback ke alamat default berikutnya;
  setelah pernah berhasil tersambung (`connected = true`), error hanya
  ditampilkan di status tanpa berpindah alamat.
- Config changes (rotasi) ditangani activity sendiri, WebView tidak dimuat
  ulang.
- `Back` HP = riwayat WebView.
- `MochiNotifService` memakai `android.permission.BIND_NOTIFICATION_LISTENER_SERVICE`
  (permission sistem, bukan izin runtime) dan `android:exported="true"` supaya
  bisa di-bind SystemUI. Service membaca alamat dari `SharedPreferences` yang
  sama dengan activity.
- `<queries>` untuk intent MAIN/LAUNCHER dibutuhkan agar nama aplikasi
  pengirim notifikasi terbaca di Android 11+ (tanpa `QUERY_ALL_PACKAGES`).
- Baterai/jaringan hanya ditulis ke NVS kalau berubah, supaya flash tidak
  cepat aus saat APK melapor tiap 10 menit.

## Uji cepat

1. Buka APK saat HP di WiFi `INDRA` → header Pixel, chip, dan halaman mochi
   muncul di kartu membulat.
2. Chip **Peta** → `/maps` terbuka, tombol Google Maps membuka aplikasi Maps.
3. Chip **Lokasi** → izinkan akses lokasi → status "lokasi HP terkirim",
   cek `http://192.168.1.50/api/status` (`gps.src = "hp"`).
4. Chip **Monitor** → cek baterai/jaringan, tekan **Akses notifikasi**,
   aktifkan **Mochi Dasai**.
5. Kirim pesan WhatsApp/Telegram → layar OLED pindah ke notif, sumber `WA`
   atau `TG`, web menampilkan unread.
6. Pindah ke hotspot `mochi-dasai` → **Alamat** → `192.168.4.1` → **Muat**.
7. Matikan mochi → buka APK → muncul kartu bantuan, bukan error putih.
