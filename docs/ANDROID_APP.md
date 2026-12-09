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

| Tombol | Fungsi |
|---|---|
| **Alamat** | Ubah/simpan alamat mochi di `SharedPreferences` |
| **Peta** | Buka `<alamat>/maps` |
| **Lokasi** | Ambil GPS HP, kirim ke `/location?src=hp` |
| **Muat** | Muat ulang halaman |

Alamat default dicoba berurutan saat pertama buka:

1. `http://192.168.1.50/` — WiFi rumah `INDRA`
2. `http://mochi-01.local/` — mDNS
3. `http://192.168.4.1/` — hotspot `mochi-dasai`

Kalau alamat tersimpan sendiri (bukan salah satu default), APK tidak
mencoba alamat lain; tampil halaman bantuan **Tidak bisa terhubung**.

Status bar tipis di bawah tombol menampilkan alamat yang sedang tersambung
atau pesan gagal. Halaman error bawaan WebView diganti halaman bantuan
berwarna gelap.

## Struktur proyek

```
android-app/
  AndroidManifest.xml
  build_apk.ps1              # build tanpa Gradle
  res/drawable/ic_launcher.png
  res/values/strings.xml
  src/com/xx1ndr/mochi/MainActivity.java
  MochiDasai.apk             # hasil build, tidak di-commit
```

Tidak ada AndroidX, tidak ada Gradle. Semua UI dibuat dari kode
(`LinearLayout`, `Button`, `WebView`) supaya build cukup dengan tool SDK.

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

## Uji cepat

1. Buka APK saat HP di WiFi `INDRA` → halaman utama mochi muncul.
2. Kirim notifikasi dari MacroDroid/`/notify` → muncul di web.
3. Tekan **Peta** → `/maps` terbuka, tombol Google Maps membuka aplikasi Maps.
4. Tekan **Lokasi** → izinkan akses lokasi → status "lokasi HP terkirim",
   cek `http://192.168.1.50/api/status` (`gps.src = "hp"`).
5. Pindah ke hotspot `mochi-dasai` → **Alamat** → `192.168.4.1` → **Muat**.
6. Matikan mochi → buka APK → muncul halaman bantuan, bukan error putih.
