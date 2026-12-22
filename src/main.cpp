/*
 *  mochi dasai — jam, cuaca, notifikasi WhatsApp & Telegram
 *  Target : ESP32-C3 Super Mini   + OLED SH1106/SSD1306 128x64 (I2C)
 *  Lokasi: dari HP/browser (tanpa modul GPS)
 *
 *  Layar  : tombol pendek = ganti layar, tombol lama = refresh / hapus notif
 *           tanpa tombol: http://<ip>/next  /clear  /refresh  (ada tombolnya di web)
 *  Notif  : GET/POST http://<ip>/notify?from=..&text=..
 *  Status : GET http://<ip>/api/status
 */

#include <Arduino.h>
#include <Wire.h>
#include <U8g2lib.h>
#include <WiFi.h>
#include <esp_wifi.h>          // esp_wifi_set_max_tx_power / esp_wifi_set_ps
#include <esp_mac.h>           // esp_read_mac() untuk uji blokir MAC router
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <DNSServer.h>         // captive portal: semua domain -> IP hotspot
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include <sys/time.h>
#include <esp_system.h>        // esp_random() untuk ekspresi acak
#include <esp_timer.h>         // esp_timer_get_time() untuk waktu tombol di ISR
#include <driver/gpio.h>       // gpio_get_level() di ISR tombol
#include <math.h>
#include <string.h>

#include "../include/config.h"

// ChronosESP32.h harus diinclude SETELAH config.h: HAS_CHRONOS didefinisikan
// di config.h, jadi #if di bawah baru benar kalau config.h sudah dibaca.
#if HAS_CHRONOS
#include <ChronosESP32.h>
#endif

#include "../include/mood_frames.h"    // 6 set frame: 5 mood + idle (sleepy_3.gif)
#include "../include/mochi_web_gif.h"  // mi_bef.gif untuk endpoint /mochi.gif

// ------------------------------------------------------------ objek global
// clock/data ikut diberikan supaya U8g2 memakai pin I2C dari config.h
// (urutan argumen U8g2: rotation, reset, clock/SCL, data/SDA)
#if OLED_SH1106
U8G2_SH1106_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, PIN_SCL, PIN_SDA);
#else
U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE, PIN_SCL, PIN_SDA);
#endif
WebServer      web(80);
DNSServer      dns;            // DNS catch-all supaya HP langsung membuka mochi
static bool    dnsOk = false;
WiFiClient     mqttNet;
PubSubClient   mqtt(mqttNet);

// ------------------------------------------------------------ konstanta
static const char* DAY_ID[] = {"Min", "Sen", "Sel", "Rab", "Kam", "Jum", "Sab"};
static const char* MON_ID[] = {"Jan", "Feb", "Mar", "Apr", "Mei", "Jun",
                               "Jul", "Agu", "Sep", "Okt", "Nov", "Des"};

enum Screen : uint8_t {
  SCR_FACE, SCR_HOME, SCR_NAV, SCR_WX, SCR_MSG, SCR_SPOTIFY, SCR_LYRICS,
  SCR_SYS, SCR_BATT, SCR_MENU, SCR_MOOD, SCR_EAT, SCR_COUNT
};
static Screen screen = SCR_FACE;

static const char* SCREEN_NAME[] = {
  "wajah", "jam", "navigasi", "cuaca", "notif", "spotify", "lirik",
  "sistem", "monitor hp", "menu", "ubah mood", "makan"
};

// ---- mood & interaksi ----
enum class Mood : uint8_t { Happy = 0, Sad, Angry, Sleepy, Hungry, Count };
enum class React : uint8_t { None = 0, Love, Shake };

static const char* MOOD_NAME[] = {"Senang", "Sedih", "Marah", "Ngantuk", "Lapar"};
static const char* moodName(Mood m) {
  uint8_t i = (uint8_t)m;
  return i < (uint8_t)Mood::Count ? MOOD_NAME[i] : MOOD_NAME[0];
}

static Mood  mood        = Mood::Happy;
static bool  moodIdle    = true;   // belum pilih mood -> pakai animasi idle (happy.gif)
static React react       = React::None;
static uint32_t reactUntil = 0;   // millis() akhir animasi reaksi
static uint32_t faceHintUntil = 0;// millis() akhir petunjuk "tahan = menu"
static uint32_t lastInput  = 0;   // input terakhir (auto-close menu)
static uint32_t screenSince= 0;   // layar mulai (auto-close makan)
static int    angryPets   = 0;    // elusan sebelum marah -> sedih
static int    menuIndex   = 0;
static int    moodIndex   = 0;
static uint8_t noteIndex  = 0;

static uint32_t lastFed   = 0;    // epoch terakhir diberi makan
static bool     fedOffline= false;// sudah makan tapi jam belum siap
static bool     hungerAnnounced = false;
static Preferences prefs;         // NVS: mood + waktu makan bertahan saat reboot

// Frame lanjutan setelah splash boot, biar animasi tidak loncat ke frame 0.
static uint16_t faceStartFrame = 0;

static const uint8_t INBOX_MAX = 8;

struct Note {
  char src[4];
  char from[20];
  char text[72];
  uint32_t epoch;
  bool unread;
};

static Note    inbox[INBOX_MAX];
static uint8_t inboxCount = 0;
static uint8_t unreadCount = 0;

// Nama sengaja beda dari ChronosESP32::Weather supaya tidak tabrakan saat
// library BLE di-include (WxInfo = cuaca versi mochi).
struct WxInfo {
  bool     valid;
  float    temp, feels, rh, wind;
  int      code;
  uint32_t updated;
};
static WxInfo wx = {false, NAN, NAN, NAN, NAN, -1, 0};
static bool     wxFromSerial = false;   // data cuaca dikirim PC lewat kabel USB

// Lokasi untuk cuaca. Urutan prioritas:
//   lokasi dari web/HP (NVS) -> geolokasi IP publik -> HOME.
static float    wxLat = HOME_LAT, wxLon = HOME_LON;
static bool     wxLocSet = false;
static bool     wxLocPhone = false;   // koordinat berasal dari lokasi HP lewat web

// Lokasi otomatis dari IP publik ESP32 (tidak disimpan di NVS, refresh 30 mnt).
static float    wxIpLat = NAN, wxIpLon = NAN;
static uint32_t wxIpAge = 0;

static const char* wxSource() {
  if (wxLocSet && wxLocPhone) return "hp";   // HP dikirim lewat web/geolocation
  if (wxFromSerial) return "serial";
  if (wxLocSet) return "web";
  if (!isnan(wxIpLat)) return "ip";
  return "default";
}

static bool     forceWeather = false;

// ---- perintah belokan (/nav manual) + rute otomatis (/goto, OSRM tanpa API key)
enum NavKind : uint8_t {
  NAV_STRAIGHT, NAV_LEFT, NAV_RIGHT, NAV_SLIGHT_LEFT,
  NAV_SLIGHT_RIGHT, NAV_UTURN, NAV_ROUNDABOUT, NAV_ARRIVE,
  // Panah kompas ke tujuan (mode tanpa OSRM).
  NAV_N, NAV_NE, NAV_E, NAV_SE, NAV_S, NAV_SW, NAV_W, NAV_NW
};

struct NavStep {
  bool     valid;
  uint8_t  kind;
  uint16_t dist;      // meter
  char     road[26];
  uint32_t at;        // millis() saat diterima
};
static NavStep nav = {false, NAV_STRAIGHT, 0, "", 0};
static const uint32_t NAV_TTL_MS = 30UL * 60UL * 1000UL;  // 30 menit (dulu 5 menit)
// Info nav dari Chronos (diisi saat BLE aktif).
static char chronosNavTitle[40] = "";
static char chronosNavEta[16] = "";
static char chronosNavSpeed[16] = "";

// Rute otomatis: petunjuk diambil dari OSRM, maju mengikuti posisi HP/web/IP.
struct RouteStep {
  uint8_t  kind;
  uint32_t atM;       // jarak kumulatif dari titik awal sampai belokan ini
  char     road[26];
};
static RouteStep routeSteps[24];
static uint8_t  routeCount   = 0;
static uint8_t  routeIdx     = 0;
static bool     routeActive  = false;
static uint32_t routeTravelled = 0;
static uint32_t routeTotal   = 0;
static double   routeLastLat = 0, routeLastLon = 0;

// Tujuan navigasi terakhir, dipakai mode kompas saat OSRM tidak tersedia.
static double   navDestLat = NAN, navDestLon = NAN;

static bool     apOk    = false;   // hasil WiFi.softAP()
static uint8_t  apCh    = AP_CHANNEL;  // channel hotspot, sebaiknya sama dengan router
static uint32_t frameMs = 0;       // lama kirim 1 frame ke OLED
static uint16_t frameBytes = 0;    // byte yang benar-benar dikirim ke OLED

// Snapshot isi OLED terakhir yang sudah dikirim. Dipakai supaya render hanya
// mengirim baris/tile yang berubah (diam = 0 byte, bukan 1024 byte tiap frame).
static uint8_t  oledSentBuf[MOOD_FRAME_BYTES];
static bool     oledSentValid = false;

// Monitoring HP (Android lewat APK, iOS lewat Shortcuts; atau kabel: B<level>|<0/1>).
static int8_t   phoneBatt     = -1;   // -1 = belum pernah ada data
static bool     phoneCharging = false;
static uint32_t phoneBattAt   = 0;
static char     phoneNet[10]  = "";   // "wifi", "data", "off", atau "" (belum ada)
static uint32_t phoneNetAt    = 0;

// Baterai hardware ESP32 (pembagi tegangan + pin CHRG TP4056).
// Kalau tidak ada pembaca hardware, data iPhone yang dipakai.
static int8_t   hwBatt        = -1;
static bool     hwCharging    = false;
static uint32_t hwBattAt      = 0;

// ------------------------------------------------------------ utilitas
static bool localNow(struct tm* out) {
  time_t now = time(nullptr);
  if (now < 1700000000) return false;
  if (out) localtime_r(&now, out);
  return true;
}

// Sumber jam supaya jelas di OLED: NTP (WiFi rumah), HP (hotspot, tanpa
// internet), atau PC/kabel USB. ESP32 tidak punya baterai RTC, jadi setelah
// mati lampu jam harus diset ulang dari salah satu sumber ini.
enum ClockSrc : uint8_t { CLOCK_NONE = 0, CLOCK_NTP, CLOCK_PHONE, CLOCK_PC };
static ClockSrc clockSrc = CLOCK_NONE;

static const char* clockSrcName() {
  switch (clockSrc) {
    case CLOCK_NTP:   return "ntp";
    case CLOCK_PHONE: return "hp";
    case CLOCK_PC:    return "pc";
    default:          return "-";
  }
}

/* buang newline, emoji, dan spasi berlebih supaya aman di OLED */
static void sanitize(char* dst, size_t n, const char* src) {
  if (!src) src = "";
  size_t o = 0;
  bool lastSpace = true;
  char lastCh = 0;
  for (size_t i = 0; src[i] && o + 1 < n; ++i) {
    unsigned char c = (unsigned char)src[i];
    if (c == '\r' || c == '\n' || c == '\t') c = ' ';
    if (c < 32 || c > 126) c = '?';
    if (c == ' ' && lastSpace) continue;
    if (c == '?' && lastCh == '?') continue;
    dst[o++] = (char)c;
    lastSpace = (c == ' ');
    lastCh = (char)c;
  }
  while (o > 0 && dst[o - 1] == ' ') o--;
  dst[o] = 0;
}

static const char* wxText(int code) {
  if (code < 0)                              return "belum ada data";
  if (code == 0)                             return "Cerah";
  if (code <= 2)                             return "Cerah berawan";
  if (code == 3)                             return "Mendung";
  if (code == 45 || code == 48)              return "Berkabut";
  if (code >= 51 && code <= 57)              return "Gerimis";
  if (code >= 61 && code <= 67)              return "Hujan";
  if (code >= 71 && code <= 77)              return "Salju";
  if (code >= 80 && code <= 82)              return "Hujan lebat";
  if (code == 85 || code == 86)              return "Hujan salju";
  if (code >= 95)                            return "Badai guntur";
  return "Cuaca tak dikenal";
}

static void addNotification(const char* src, const char* from, const char* text) {
  for (int i = INBOX_MAX - 1; i > 0; --i) inbox[i] = inbox[i - 1];
  sanitize(inbox[0].src, sizeof(inbox[0].src), (src && *src) ? src : "?");
  sanitize(inbox[0].from, sizeof(inbox[0].from), (from && *from) ? from : "Tanpa nama");
  sanitize(inbox[0].text, sizeof(inbox[0].text), (text && *text) ? text : "(kosong)");
  inbox[0].epoch  = (uint32_t)time(nullptr);
  inbox[0].unread = true;
  if (inboxCount < INBOX_MAX) inboxCount++;
  if (unreadCount < 99) unreadCount++;
  // Notif langsung terlihat. Sewaktu buzzer dicabut, tidak ada lagi bunyi yang
  // menandakan pesan masuk, jadi layar NOTIF yang jadi penandanya.
  if (screen != SCR_EAT && screen != SCR_MOOD) {
    screen = SCR_MSG;
    noteIndex = 0;
  }
  Serial.printf("[%s] %s: %s\n", inbox[0].src, inbox[0].from, inbox[0].text);
}

static void markAllRead() {
  unreadCount = 0;
  for (uint8_t i = 0; i < INBOX_MAX; ++i) inbox[i].unread = false;
}

static void clearInbox() {
  inboxCount = 0;
  unreadCount = 0;
  noteIndex = 0;
  for (uint8_t i = 0; i < INBOX_MAX; ++i) inbox[i].text[0] = 0;
}

// ------------------------------------------------------------ mood / NVS
static void nvsBegin() { prefs.begin("mochi", false); }
static uint32_t nvsGet(const char* key, uint32_t def) { return prefs.getUInt(key, def); }
static void nvsSet(const char* key, uint32_t val) { prefs.putUInt(key, val); }

// Diagnosa daya: jumlah boot dan penyebab reset terakhir. Kalau board dicabut
// dari USB lalu hidup dari baterai, angka ini naik; kalau malah mati total,
// angkanya tidak berubah (berarti memang tidak dapat daya).
static uint32_t bootCount = 0;
static uint8_t  lastWifiReason = 0;      // reason dari event STA_DISCONNECTED
static uint8_t  lastResetCode  = 255;    // reset sebelumnya (diagnosa baterai)

static const char* resetReasonName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON:   return "power-on";
    case ESP_RST_EXT:       return "ext-pin";
    case ESP_RST_SW:        return "software";
    case ESP_RST_PANIC:     return "panic";
    case ESP_RST_INT_WDT:   return "int-wdt";
    case ESP_RST_TASK_WDT:  return "task-wdt";
    case ESP_RST_WDT:       return "wdt";
    case ESP_RST_DEEPSLEEP: return "deep-sleep";
    case ESP_RST_BROWNOUT:  return "brownout";
    case ESP_RST_SDIO:      return "sdio";
    case ESP_RST_USB:       return "usb";
    case ESP_RST_JTAG:      return "jtag";
    case ESP_RST_EFUSE:     return "efuse";
    case ESP_RST_PWR_GLITCH:return "power-glitch";
    case ESP_RST_CPU_LOCKUP:return "cpu-lockup";
    default:                return "tidak-diketahui";
  }
}

/* Simpan baterai HP. level -1 berarti "hapus data". Tulis NVS hanya kalau
   berubah supaya flash tidak cepat aus saat APK mengirim berkala. */
static void setPhoneBattery(int level, bool charging) {
  if (level < 0 || level > 100) return;
  bool changed = (level != phoneBatt) || (charging != phoneCharging);
  phoneBatt     = (int8_t)level;
  phoneCharging = charging;
  phoneBattAt   = millis();
  if (changed) {
    nvsSet("batt", (uint32_t)level);
    nvsSet("battchg", charging ? 1u : 0u);
  }
  Serial.printf("[monitor] baterai HP %d%% %s\n", level,
                charging ? "(mengisi)" : "");
}

/* Jaringan HP: "wifi", "data", "off". Dari APK Android lewat /battery?net=.. */
static void setPhoneNet(const char* net) {
  char n[sizeof(phoneNet)];
  size_t j = 0;
  if (net) {
    for (size_t i = 0; net[i] && j < sizeof(n) - 1; ++i) {
      char c = net[i];
      if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
      if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) n[j++] = c;
    }
  }
  n[j] = 0;
  if (j == 0) snprintf(n, sizeof(n), "off");
  if (strcmp(n, phoneNet) == 0 && phoneNetAt) { phoneNetAt = millis(); return; }
  snprintf(phoneNet, sizeof(phoneNet), "%s", n);
  phoneNetAt = millis();
  prefs.putString("phonnet", phoneNet);
  Serial.printf("[monitor] jaringan HP: %s\n", phoneNet);
}

/* Baterai yang ditampilkan: hardware ESP32 lebih prioritas kalau ada. */
static int  battLevel()    { return hwBatt >= 0 ? hwBatt : phoneBatt; }
static bool battCharging() { return hwBatt >= 0 ? hwCharging : (phoneBatt >= 0 && phoneCharging); }
static const char* battSource() { return hwBatt >= 0 ? "ESP32" : "HP"; }

/* Baca baterai Li-ion lewat pembagi tegangan + pin CHRG TP4056. */
static void updateHardwareBattery() {
#if HAS_BAT_ADC
  static uint32_t last = 0;
  uint32_t now = millis();
  if (last && (uint32_t)(now - last) < 5000) return;
  last = now;

  uint32_t sum = 0;
  for (int i = 0; i < BAT_SAMPLES; ++i) {
    sum += analogReadMilliVolts((gpio_num_t)PIN_BAT_ADC);
    delay(2);
  }
  int mv = (int)(sum / BAT_SAMPLES * BAT_DIV_RATIO);

  // Pin ADC yang belum disolder mengambang dan serialnya bisa membaca
  // 1800-3000 mV secara acak. Tolak bacaan di luar rentang baterai Li-ion
  // dan lonjakan mendadak supaya OLED tidak berkedip 0%.
  if (mv < BAT_MIN_MV || mv > BAT_MAX_MV + 200) return;
  static int lastMv = -1;
  if (lastMv >= 0) {
    int diff = mv > lastMv ? mv - lastMv : lastMv - mv;
    if (diff > 600) return;
  }
  lastMv = mv;

  int pct = (mv - BAT_MIN_MV) * 100 / (BAT_MAX_MV - BAT_MIN_MV);
  if (pct < 0)   pct = 0;
  if (pct > 100) pct = 100;

  if (hwBatt < 0) hwBatt = (int8_t)pct;
  else            hwBatt = (int8_t)((hwBatt * 3 + pct) / 4);   // smoothing ringan

#if HAS_CHRG_PIN
  hwCharging = digitalRead(PIN_CHRG) == LOW;   // CHRG TP4056 aktif LOW
#endif
  hwBattAt = now;
  Serial.printf("[baterai] ESP32 %d%% %u mV %s\n", (int)hwBatt, mv,
                hwCharging ? "(mengisi)" : "");
#endif
}

// Koordinat cuaca disimpan supaya tetap dipakai setelah reboot walau HP belum kirim lokasi.
// fromPhone=true kalau sumbernya lokasi HP (browser geolocation lewat /location?src=hp).
static void saveWxLocation(float lat, float lon, bool fromPhone = false,
                           bool persist = true) {
  if (persist) {
    prefs.putBool("wxlocset", true);
    prefs.putBool("wxlocphone", fromPhone);
    prefs.putFloat("wxlat", lat);
    prefs.putFloat("wxlon", lon);
  }
  wxLat = lat; wxLon = lon; wxLocSet = true; wxLocPhone = fromPhone;
}
static void clearWxLocation() {
  prefs.remove("wxlocset");
  prefs.remove("wxlocphone");
  wxLat = HOME_LAT; wxLon = HOME_LON; wxLocSet = false; wxLocPhone = false;
}

static void goFace() {
  screen = SCR_FACE;
  faceHintUntil = millis() + 6000;
}

static void openMenu() {
  screen = SCR_MENU;
  menuIndex = 0;
  lastInput = millis();
}

static void setMood(Mood next) {
  mood = next;
  moodIdle = false;               // mood dipilih -> hentikan animasi idle
  nvsSet("mood", (uint32_t)next);
  if (next != Mood::Angry) angryPets = 0;
  Serial.printf("[mood] %s\n", moodName(next));
}

// Kembali ke animasi idle (happy.gif) dan hapus mood tersimpan.
static void setIdle() {
  moodIdle = true;
  mood = Mood::Happy;
  nvsSet("mood", 0);
  Serial.println("[mood] idle (happy.gif)");
}

static void markFed() {
  fedOffline = true;           // tandai dulu kalau jam belum siap
  hungerAnnounced = false;
  if (localNow(nullptr)) {
    lastFed = (uint32_t)time(nullptr);
    nvsSet("fed", lastFed);
    fedOffline = false;
  }
}

static void updateHunger() {
  if (!localNow(nullptr)) return;
  uint32_t nowEpoch = (uint32_t)time(nullptr);

  if (fedOffline || lastFed == 0) {
    lastFed = nowEpoch;
    nvsSet("fed", lastFed);
    fedOffline = false;
    hungerAnnounced = false;
    return;
  }

  bool due = nowEpoch > lastFed && (nowEpoch - lastFed) >= HUNGER_SEC;
  if (!due) { hungerAnnounced = false; return; }

  if (!hungerAnnounced) {
    hungerAnnounced = true;
    if (screen == SCR_FACE && (mood == Mood::Happy || mood == Mood::Sleepy))
      setMood(Mood::Hungry);
  }
}

static void onFaceTap() {
  uint32_t now = millis();
  if (mood == Mood::Hungry) {              // lapar -> langsung kasih makan
    screen = SCR_EAT;
    screenSince = now;
    markFed();
    return;
  }
  if (mood == Mood::Angry) {               // elus 3x -> jadi sedih
    angryPets++;
    react = React::Shake;
    reactUntil = now + 700;
    if (angryPets >= 3) setMood(Mood::Sad);
    return;
  }
  if (mood == Mood::Sad || mood == Mood::Sleepy) setMood(Mood::Happy);
  react = React::Love;
  reactUntil = now + 1400;
}

enum MenuItem : uint8_t {
  MENU_CLOCK = 0, MENU_WEATHER, MENU_NAV, MENU_NOTIF, MENU_SPOTIFY,
  MENU_LYRICS, MENU_MOOD, MENU_FEED, MENU_CLOSE, MENU_COUNT
};
static const char* MENU_LABEL[] = {
  "Jam", "Cuaca", "Navigasi", "Notif", "Spotify",
  "Lirik", "Ubah mood", "Kasih makan", "Tutup"
};

// Pilihan tambahan di picker mood supaya selalu ada jalan keluar ke menu.
static const int MOOD_CANCEL = (int)Mood::Count;

static void onMenuSelect() {
  switch (menuIndex) {
    case MENU_CLOCK:
      screen = SCR_HOME;
      break;
    case MENU_WEATHER:
      screen = SCR_WX;
      forceWeather = true;
      configTzTime(TZ_STRING, "pool.ntp.org", "id.pool.ntp.org");
      break;
    case MENU_NAV:
      screen = SCR_NAV;
      break;
    case MENU_NOTIF:
      screen = SCR_MSG;
      noteIndex = 0;
      markAllRead();
      break;
    case MENU_SPOTIFY:
      screen = SCR_SPOTIFY;
      break;
    case MENU_LYRICS:
      screen = SCR_LYRICS;
      break;
    case MENU_MOOD:
      screen = SCR_MOOD;
      moodIndex = (int)mood;
      if (moodIndex < 0 || moodIndex >= (int)Mood::Count) moodIndex = 0;
      break;
    case MENU_FEED:
      screen = SCR_EAT;
      screenSince = millis();
      markFed();
      return;
    default:
      goFace();
      return;
  }
  lastInput = millis();
}

// ------------------------------------------------------------ WiFi / waktu
static void onWifiEvent(WiFiEvent_t ev, WiFiEventInfo_t info) {
  if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    lastWifiReason = info.wifi_sta_disconnected.reason;
    Serial.printf("[wifi] putus, reason=%u\n",
                  (unsigned)info.wifi_sta_disconnected.reason);
  } else if (ev == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    Serial.printf("[wifi] dapat IP %s\n", WiFi.localIP().toString().c_str());
  }
}

static bool    wifiHaveAp  = false;
static uint8_t wifiChannel = 0;
static uint8_t wifiBssid[6] = {0};

// Mac asli dari eFuse, disimpan saat boot supaya bisa dikembalikan (perintah Y0).
static uint8_t staMacAsli[6] = {0};
// true = berhenti mencoba WiFi rumah (radio khusus hotspot). Perintah Q.
static bool    staPaused   = false;
// Kredensial WiFi dari web diterapkan setelah respons HTTP terkirim, supaya
// browser tidak kehilangan koneksi tepat saat data dikirim.
static uint32_t wifiApplyAt = 0;

// Kredensial WiFi rumah: bisa diganti dari halaman /wifi tanpa upload ulang.
// Nilai dari NVS menang; kalau belum pernah disimpan, pakai config.h.
static char staSsid[33] = WIFI_SSID;
static char staPass[65] = WIFI_PASS;

static void muatWifiCreds() {
  String s = prefs.getString("wssid", "");
  String p = prefs.getString("wpass", "");
  if (s.length()) {
    snprintf(staSsid, sizeof(staSsid), "%s", s.c_str());
    snprintf(staPass, sizeof(staPass), "%s", p.c_str());
  }
}

// IP tetap hanya untuk WiFi rumah yang tercantum di config.h. Kalau SSID
// diganti lewat web, pakai DHCP supaya tidak bentrok dengan jaringan lain.
static bool pakaiIpTetap() {
#if WIFI_STATIC_IP
  return strlen(staSsid) > 0 && strcmp(staSsid, WIFI_SSID) == 0;
#else
  return false;
#endif
}

static void terapkanIp() {
#if WIFI_STATIC_IP
  if (!pakaiIpTetap()) return;
  WiFi.config(IPAddress(WIFI_IP_OCT1, WIFI_IP_OCT2, WIFI_IP_OCT3, WIFI_IP_OCT4),
              IPAddress(WIFI_IP_OCT1, WIFI_IP_OCT2, WIFI_IP_OCT3, WIFI_GW_OCT4),
              IPAddress(255, 255, 255, 0),
              IPAddress(8, 8, 8, WIFI_DNS1_OCT4),
              IPAddress(1, 1, 1, WIFI_DNS2_OCT4));
#endif
}

// Scan sekali untuk mendapat channel + BSSID. Menyambung dengan BSSID yang
// dipatok menghindari "reason=201 NO_AP_FOUND" yang muncul saat driver
// gagal menemukan AP-nya sendiri di tengah proses connect.
static void findAp() {
  Serial.println("[wifi] scan AP...");
  int n = WiFi.scanNetworks(false, true);
  int best = -1, bestRssi = -127;
  for (int i = 0; i < n; ++i) {
    if (WiFi.SSID(i) == staSsid && (int)WiFi.RSSI(i) > bestRssi) {
      best = i;
      bestRssi = (int)WiFi.RSSI(i);
    }
  }
  if (best >= 0) {
    wifiChannel = (uint8_t)WiFi.channel(best);
    memcpy(wifiBssid, WiFi.BSSID(best), 6);
    wifiHaveAp = true;
    Serial.printf("[wifi] AP ketemu ch%u rssi=%d bssid=%02X:%02X:%02X:%02X:%02X:%02X\n",
                  wifiChannel, bestRssi,
                  wifiBssid[0], wifiBssid[1], wifiBssid[2],
                  wifiBssid[3], wifiBssid[4], wifiBssid[5]);
  } else {
    Serial.println("[wifi] AP tidak ada di scan (5GHz-only? terlalu jauh?)");
  }
  WiFi.scanDelete();
  delay(100);
}

static void wifiTask() {
  if (AP_ONLY) return;                 // mode hotspot saja: tidak perlu router
  if (staPaused) return;               // STA dijeda lewat perintah Q
  static uint32_t lastTry = 0;
  static uint8_t  tries   = 0;

  if (WiFi.status() == WL_CONNECTED) { tries = 0; return; }
  // Auto-reconnect driver dimatikan. 6 percobaan pertama tiap 10 detik, lalu
  // tiap 60 detik (bukan 10 menit) supaya cepat pulih setelah router reboot
  // atau pindah channel.
  uint32_t now = millis();
  uint32_t interval = (tries < 6) ? 10000UL : 60000UL;
  if (lastTry && now - lastTry < interval) return;
  lastTry = now;
  if (tries < 250) tries++;

  Serial.printf("[wifi] menyambung ke \"%s\" (coba %u)...\n", staSsid, tries);
  WiFi.setAutoReconnect(false);
  // Scan sudah dilakukan sekali di setup(); scan ulang di sini hanya membuat
  // radio pindah channel dan mengganggu beacon hotspot.

#if WIFI_STATIC_IP
  // IP tetap di WiFi rumah: http://192.168.1.50/ selalu sama. AP hotspot tetap
  // 192.168.4.1 (WiFi.config hanya mengatur STA). Kalau SSID diganti lewat web,
  // terapkanIp() memakai DHCP.
  terapkanIp();
#endif

  // Coba dengan channel+BSSID dari scan (lebih cepat/akurat), fallback ke biasa.
  if (wifiHaveAp && wifiChannel > 0) {
    WiFi.begin(staSsid, staPass, wifiChannel, wifiBssid);
  } else {
    WiFi.begin(staSsid, staPass);
  }

  if (tries == 6)
    Serial.println("[wifi] 6x gagal -> tetap dicoba tiap 60 detik, hotspot tetap jalan");
}

static void timeTask() {
  static bool     ntpStarted = false;
  static uint32_t lastSync   = 0;

  if (!localNow(nullptr) && clockSrc != CLOCK_NONE) clockSrc = CLOCK_NONE;

  // Tanpa WiFi rumah tetap ada jam: HP yang connect ke hotspot "mochi-dasai"
  // mengirim /time?epoch=... otomatis lewat browser. NTP hanya tambahan saat
  // ESP32 benar-benar online.
  if (WiFi.status() != WL_CONNECTED) { ntpStarted = false; return; }

  if (!ntpStarted) {
    // configTzTime penting: configTime(0,0,...) menimpa TZ jadi UTC0, sehingga
    // jam yang dikirim browser tampil 7 jam lebih awal (WIB jadi UTC).
    configTzTime(TZ_STRING, "pool.ntp.org", "id.pool.ntp.org", "time.google.com");
    ntpStarted = true;
    lastSync   = millis();
    return;
  }

  if (localNow(nullptr)) {
    // Jam dari HP/PC sengaja dipertahankan labelnya walaupun WiFi menyala.
    if (clockSrc == CLOCK_NONE || clockSrc == CLOCK_NTP) clockSrc = CLOCK_NTP;
    if (millis() - lastSync > 3600000UL) {   // resync tiap jam
      configTzTime(TZ_STRING, "pool.ntp.org", "id.pool.ntp.org");
      lastSync = millis();
    }
    return;
  }
}

// ------------------------------------------------------------ cuaca
static bool fetchWeather(float lat, float lon) {
  WiFiClientSecure tls;
  tls.setInsecure();                       // open-meteo tanpa pinning

  HTTPClient http;
  http.setConnectTimeout(3500);
  http.setTimeout(6000);

  char url[260];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
           "&current=temperature_2m,relative_humidity_2m,apparent_temperature,"
           "weather_code,wind_speed_10m&timezone=auto",
           lat, lon);

  if (!http.begin(tls, url)) {
    Serial.println("[cuaca] begin gagal");
    return false;
  }

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[cuaca] HTTP %d\n", code);
    http.end();
    return false;
  }

  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, http.getString());
  http.end();
  if (err) {
    Serial.printf("[cuaca] json: %s\n", err.c_str());
    return false;
  }

  JsonObject cur = doc["current"];
  if (cur.isNull()) return false;

  float t = cur["temperature_2m"] | NAN;
  if (isnan(t)) return false;

  wx.temp    = t;
  wx.rh      = cur["relative_humidity_2m"] | 0.0f;
  wx.feels   = cur["apparent_temperature"]  | t;
  wx.wind    = cur["wind_speed_10m"]        | 0.0f;
  wx.code    = cur["weather_code"]          | -1;
  wx.updated = millis();
  wx.valid   = true;

  Serial.printf("[cuaca] %.1fC  %d%%  %s\n", wx.temp, (int)wx.rh, wxText(wx.code));
  return true;
}

// Tanya layanan geolokasi IP publik supaya cuaca mengikuti kota tempat ESP32
// tersambung WiFi. Gratis, tanpa API key, dan jalan di background walaupun HP
// tidak membuka halaman web. Akurasinya setingkat kota (bukan GPS presisi).
#if AUTO_IP_GEO
static void geoIpTask() {
  static uint32_t lastTry = 0;
  if (WiFi.status() != WL_CONNECTED) return;

  uint32_t now      = millis();
  uint32_t interval = isnan(wxIpLat) ? 60000UL : 1800000UL;  // coba / refresh
  if (lastTry != 0 && now - lastTry < interval) return;
  lastTry = now;

  WiFiClientSecure tls;
  tls.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(3500);
  http.setTimeout(6000);
  if (!http.begin(tls, "https://ipwho.is/")) return;

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[geo] HTTP %d\n", code);
    http.end();
    return;
  }
  JsonDocument doc;
  DeserializationError err = deserializeJson(doc, http.getString());
  http.end();
  if (err || !(doc["success"] | false)) return;

  float la = doc["latitude"] | NAN;
  float lo = doc["longitude"] | NAN;
  if (isnan(la) || isnan(lo)) return;

  wxIpLat = la;
  wxIpLon = lo;
  wxIpAge = now;
  // Supaya /api/status, peta, dan cuaca ikut lokasi IP (bukan Jakarta default).
  // wxLocSet sengaja tidak diset: sumber tetap dilaporkan sebagai "ip".
  if (!wxLocSet) { wxLat = la; wxLon = lo; }
  Serial.printf("[geo] IP -> %.4f,%.4f (%s)\n", la, lo, doc["city"] | "?");
}
#endif // AUTO_IP_GEO

static void weatherTask() {
  static uint32_t lastTry = 0;
  static float    usedLat = NAN, usedLon = NAN;

  // Lokasi HP/web > IP publik > default HOME. Tidak ada modul GPS.
  float lat, lon;
  if (wxLocSet) {
    lat = wxLat;
    lon = wxLon;
  } else if (!isnan(wxIpLat)) {
    lat = wxIpLat;
    lon = wxIpLon;
  } else {
    lat = HOME_LAT;
    lon = HOME_LON;
  }

  uint32_t now = millis();

  // Permintaan manual (menu Cuaca / reset lokasi) tetap dijalankan segera.
  if (forceWeather) {
    forceWeather = false;
    lastTry = 0;
  } else {
    // Lokasi HP dikirim tiap beberapa detik. Kalau tiap perubahan langsung
    // fetch HTTPS, loop ESP32 terblokir 2-7 detik web/navigasi/OLED jadi lag.
    // Batasi refresh cuaca karena perubahan posisi maksimal tiap 5 menit.
    bool jauh = isnan(usedLat) ||
                fabs(lat - usedLat) > 0.01f || fabs(lon - usedLon) > 0.01f;
    if (jauh) {
      usedLat = lat;
      usedLon = lon;
      if (lastTry != 0 && now - lastTry < 300000UL) return;
      lastTry = 0;
    }
  }
  if (WiFi.status() != WL_CONNECTED) return;

  uint32_t interval = wx.valid ? 600000UL : 15000UL;  // 10 menit / coba 15 detik
  if (lastTry != 0 && now - lastTry < interval) return;
  lastTry = now;

  fetchWeather(lat, lon);
}

// ------------------------------------------------------------ MQTT
static bool mqttEnabled() { return strlen(MQTT_HOST) > 0; }

static void onMqttMessage(char* topic, byte* payload, unsigned int len) {
  (void)topic;
  char buf[96];
  size_t n = len < sizeof(buf) - 1 ? len : sizeof(buf) - 1;
  memcpy(buf, payload, n);
  buf[n] = 0;

  JsonDocument doc;
  if (deserializeJson(doc, buf) == DeserializationError::Ok &&
      doc["text"].is<const char*>()) {
    const char* from = doc["from"] | "MQTT";
    addNotification("MQ", from, doc["text"] | "");
  } else {
    addNotification("MQ", "MQTT", buf);
  }
}

static void mqttTask() {
  if (!mqttEnabled()) return;
  if (WiFi.status() != WL_CONNECTED) return;

  static uint32_t lastTry = 0;

  if (!mqtt.connected()) {
    uint32_t now = millis();
    if (lastTry != 0 && now - lastTry < 5000) return;
    lastTry = now;

    String cid = String("mochi-") + DEVICE_ID + "-" + String((uint32_t)ESP.getEfuseMac(), HEX);
    bool ok = strlen(MQTT_USER) > 0
                  ? mqtt.connect(cid.c_str(), MQTT_USER, MQTT_PASS)
                  : mqtt.connect(cid.c_str());

    if (ok) {
      String sub = String("mochi/") + DEVICE_ID + "/notify";
      String st  = String("mochi/") + DEVICE_ID + "/status";
      mqtt.subscribe(sub.c_str());
      mqtt.publish(st.c_str(), "online", true);
      Serial.printf("[mqtt] tersambung, subscribe %s\n", sub.c_str());
    }
  }
  mqtt.loop();
}

// ------------------------------------------------------------ Telegram
// Token bisa diisi dari web (/telegram?token=...) dan disimpan di NVS.
static char     tgToken[96] = TELEGRAM_TOKEN;
static uint32_t tgGen       = 0;     // naik tiap token diganti -> reset polling

static bool telegramEnabled() { return strlen(tgToken) > 20; }

static void setTelegramToken(const char* tok) {
  if (!tok) return;
  size_t n = strlen(tok);
  if (n > sizeof(tgToken) - 1) n = sizeof(tgToken) - 1;
  memcpy(tgToken, tok, n);
  tgToken[n] = 0;
  tgGen++;
  prefs.putString("tgtok", tgToken);
  Serial.printf("[tg] token disimpan (%zu char)\n", n);
}

static String urlEncode(const String& s);   // didefinisikan di bagian navigasi

static String base64Encode(const String& in) {
  static const char* TAB = "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
                           "abcdefghijklmnopqrstuvwxyz"
                           "0123456789+/";
  String out;
  for (size_t i = 0; i < in.length(); i += 3) {
    uint32_t v = (uint8_t)in[i] << 16;
    if (i + 1 < in.length()) v |= (uint8_t)in[i + 1] << 8;
    if (i + 2 < in.length()) v |= (uint8_t)in[i + 2];
    out += TAB[(v >> 18) & 63];
    out += TAB[(v >> 12) & 63];
    out += (i + 1 < in.length()) ? TAB[(v >> 6) & 63] : '=';
    out += (i + 2 < in.length()) ? TAB[v & 63] : '=';
  }
  return out;
}

// HTTPS mentah dipakai bareng Telegram & Spotify. HTTPClient sering gagal
// -1/-2 karena IPv6/reuse/redirect, jadi TLS dan SNI dipegang langsung.
// Satu WiFiClientSecure dipakai bergantian supaya hemat heap.
// ---- pembacaan TLS dengan batas waktu ----
// Stream::readString()/readStringUntil() tidak punya batas waktu yang ketat:
// kalau server memakai chunked dan koneksi berhenti di tengah, loop bisa
// menunggu selamanya (task polling mati). Semua pembacaan di bawah memakai
// deadline millis() dan menunggu data tanpa read() yang memblokir lama.

// available() bisa menunggu satu record TLS; deadline menjaga total waktu.
static int tungguData(WiFiClientSecure& tls, uint32_t deadline) {
  for (;;) {
    int a = tls.available();
    if (a > 0) return a;
    if ((int32_t)(millis() - deadline) >= 0) return 0;
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

// Baca maksimal n byte; -1 kalau deadline habis / koneksi putus.
static int bacaData(WiFiClientSecure& tls, uint8_t* buf, size_t n,
                    uint32_t deadline) {
  if (!n) return 0;
  int a = tungguData(tls, deadline);
  if (a <= 0) return -1;
  if ((size_t)a < n) n = (size_t)a;
  int got = tls.read(buf, n);
  return got > 0 ? got : -1;
}

// Baca satu baris (tanpa CR/LF). false kalau timeout.
static bool bacaBaris(WiFiClientSecure& tls, String& out, uint32_t deadline) {
  out = "";
  for (;;) {
    uint8_t c = 0;
    if (bacaData(tls, &c, 1, deadline) != 1) return false;
    if (c == '\n') return true;
    if (c != '\r' && out.length() < 512) out += (char)c;
  }
}

static bool httpsRaw(WiFiClientSecure& tls, const char* tag, const char* host,
                     const char* method, const String& path,
                     const String& headers, const String& postBody,
                     String& body, int& code, uint32_t maxMs = 15000) {
  body = "";
  uint32_t mulai    = millis();
  uint32_t deadline = mulai + maxMs;

  IPAddress ip;
  if (WiFi.hostByName(host, ip) != 1) {
    Serial.printf("[%s] DNS gagal\n", tag);
    code = -3;
    return false;
  }
  // Paksa IPv4: DNS sering mengembalikan IPv6 yang ditolak jaringan ini.
  int rc = tls.connect(ip, 443, host, nullptr, nullptr, nullptr);
  Serial.printf("[%s] connect=%d\n", tag, rc);
  if (rc != 1) { tls.stop(); return false; }

  String req = String(method) + " " + path + " HTTP/1.1\r\n"
               "Host: " + host + "\r\n"
               "User-Agent: mochi-dasai\r\n" + headers +
               "Connection: close\r\n";
  if (postBody.length())
    req += "Content-Length: " + String(postBody.length()) + "\r\n";
  req += "\r\n" + postBody;

  size_t sent = tls.write((const uint8_t*)req.c_str(), req.length());
  if (sent != req.length()) { tls.stop(); return false; }

  String line;
  if (!bacaBaris(tls, line, deadline)) {           // HTTP/1.1 200 OK
    Serial.printf("[%s] tanpa balasan\n", tag);
    tls.stop();
    return false;
  }
  int sp = line.indexOf(' ');
  code = (sp > 0) ? line.substring(sp + 1).toInt() : 0;

  bool chunked = false;
  long contentLen = -1;
  for (int i = 0; i < 60; ++i) {
    if (!bacaBaris(tls, line, deadline)) break;
    if (!line.length()) break;
    String low = line;
    low.toLowerCase();
    if (low.indexOf("transfer-encoding:") >= 0 && low.indexOf("chunked") >= 0)
      chunked = true;
    if (low.startsWith("content-length:"))
      contentLen = low.substring(15).toInt();
  }

  const size_t MAX_BODY = 24000;
  // lrclib menyertakan "lyricsfile" (±20 KB) yang tidak dipakai. Berhenti
  // begitu kuncinya terlihat supaya body tetap kecil dan heap aman.
  const char* stopKey = strcmp(tag, "lrc") == 0 ? "\"lyricsfile\"" : nullptr;
  bool dipotong = false;
  body.reserve(4096);
  if (chunked) {
    size_t left = 0;
    for (;;) {
      if (!left) {
        String sz;
        if (!bacaBaris(tls, sz, deadline)) break;
        sz.trim();
        if (!sz.length()) continue;                // baris kosong antar chunk
        left = (size_t)strtoul(sz.c_str(), nullptr, 16);
        if (!left) break;                          // chunk penutup
      }
      uint8_t tmp[256];
      size_t want = left < sizeof(tmp) ? left : sizeof(tmp);
      if (body.length() + want > MAX_BODY) want = MAX_BODY - body.length();
      if (!want) break;
      int got = bacaData(tls, tmp, want, deadline);
      if (got <= 0) break;
      body.concat((const char*)tmp, (unsigned)got);
      left -= (size_t)got;
      if (!left) {
        String buang;
        bacaBaris(tls, buang, deadline);           // CRLF setelah data chunk
      }
      if (body.length() >= MAX_BODY) break;
      if (stopKey && body.indexOf(stopKey) >= 0) { dipotong = true; break; }
    }
  } else {
    uint8_t tmp[256];
    size_t target = (contentLen > 0 && (size_t)contentLen < MAX_BODY)
                      ? (size_t)contentLen : MAX_BODY;
    while (body.length() < target) {
      size_t want = target - body.length();
      if (want > sizeof(tmp)) want = sizeof(tmp);
      int got = bacaData(tls, tmp, want, deadline);
      if (got <= 0) break;
      body.concat((const char*)tmp, (unsigned)got);
      if (stopKey && body.indexOf(stopKey) >= 0) { dipotong = true; break; }
    }
  }
  tls.stop();
  Serial.printf("[%s] http=%d body=%u %s %lums%s\n", tag, code,
                (unsigned)body.length(), chunked ? "chunked" : "panjang",
                (unsigned long)(millis() - mulai),
                body.length() >= MAX_BODY ? " (batas)"
                                          : (dipotong ? " (potong)" : ""));
  return code > 0;
}

static bool tgRawGet(WiFiClientSecure& tls, const String& path, String& body) {
  int code = 0;
  return httpsRaw(tls, "tg", "api.telegram.org", "GET", path,
                  "Accept: application/json\r\n", "", body, code) && code == 200;
}

/*
 *  Polling ringan: tiap 15 detik tanya getUpdates (timeout=0). Handshake TLS
 *  di board ini memakan beberapa detik, jadi 4 detik bikin webserver kelaparan.
 *  Saat pertama kali connect, update lama dibuang supaya inbox tidak banjir.
 */
static void telegramTask(WiFiClientSecure& tls) {
  if (!telegramEnabled()) return;
  if (WiFi.status() != WL_CONNECTED) return;

  static uint32_t lastTry = 0;
  static uint32_t wait    = 15000;
  static long     offset  = 0;
  static bool     primed  = false;
  static uint32_t seenGen = 0;

  if (seenGen != tgGen) {              // token baru -> buang state lama
    seenGen = tgGen;
    offset = 0; primed = false; wait = 15000; lastTry = 0;
  }

  uint32_t now = millis();
  if (lastTry != 0 && now - lastTry < wait) return;
  lastTry = now;

  String path = String("/bot") + tgToken +
                "/getUpdates?timeout=0&limit=10&offset=" +
                String(primed ? offset : -1L);
  String payload;
  if (!tgRawGet(tls, path, payload)) {
    Serial.println("[tg] HTTPS gagal");
    wait = wait < 30000 ? wait * 2 : 60000;
    return;
  }
  wait = 15000;

  JsonDocument doc;
  if (deserializeJson(doc, payload) != DeserializationError::Ok) return;
  if (!(doc["ok"] | false)) {
    Serial.printf("[tg] %s\n", (const char*)(doc["description"] | "error"));
    return;
  }

  JsonArray res = doc["result"];
  for (JsonVariant uv : res) {
    JsonObject u = uv.as<JsonObject>();
    if (u.isNull()) continue;
    long id = u["update_id"] | 0L;
    if (id >= offset) offset = id + 1;
    if (!primed) continue;            // buang backlog saat boot

    JsonObject m = u["message"];
    if (m.isNull()) continue;

    JsonObject chat = m["chat"];
    const char* name = chat["title"] | "";
    if (!*name) name = m["from"]["first_name"] | "";
    if (!*name) name = m["from"]["username"]  | "";
    if (!*name) name = "Telegram";

    const char* text = m["text"] | "";
    if (!*text) text = "[media]";

    // Perintah baterai dari Shortcuts iPhone: "#batt 85 1"
    // (1 = sedang mengisi). Tidak perlu PC/hotspot,ESP32 baca langsung dari bot.
    if (strncmp(text, "#batt", 5) == 0) {
      int lvl = -1, chg = 0;
      if (sscanf(text + 5, " %d %d", &lvl, &chg) >= 1 && lvl >= 0 && lvl <= 100) {
        setPhoneBattery(lvl, chg > 0);
        continue;
      }
    }

    addNotification("TG", name, text);
  }
  primed = true;
}

// ------------------------------------------------------------ Spotify
// Kredensial disimpan di NVS lewat /spotify. Token access tidak pernah
// ditulis ke Serial maupun dikirim balik ke browser.
static char spId[96]     = "";
static char spSecret[128]= "";
static char spRefresh[320]= "";
static char spAccess[512]= "";
static uint32_t spAccessUntil = 0;
static uint32_t spGen = 0;

static char     spTitle[80]  = "";
static char     spArtist[80] = "";
static bool     spPlaying    = false;
static bool     spHaveTrack  = false;
static uint32_t spProgress   = 0;
static uint32_t spDuration   = 0;
static uint32_t spUpdated    = 0;
static const char* spError   = "-";
// Buffer untuk pesan error dari kabel (isi JsonDocument tidak boleh dipakai
// setelah handler selesai).
static char     spErrorUsb[32] = "-";
// Diisi PC lewat kabel (perintah P) saat ESP tidak bisa internet.
static bool     spFromUsb    = false;
static uint32_t spUsbAt      = 0;

// ---- lirik (lrclib.net) ----
#define LRC_MAX      64
#define LRC_TEXT     58
struct LrcLine { uint32_t t; char text[LRC_TEXT]; };
static LrcLine  lrcLines[LRC_MAX];
static uint8_t  lrcCount   = 0;
static bool     lrcSynced  = true;
static uint8_t  lrcState   = 0;      // 0 belum, 1 memuat, 2 siap, 3 tidak ada
static uint32_t lrcKey     = 0;      // lagu yang liriknya sudah dimuat/dicoba
static uint32_t lrcRetryAt = 0;
static char     lrcInfo[40] = "";
static uint32_t spKey      = 0;      // hash lagu saat ini

static uint32_t textHash(const char* a, const char* b) {
  uint32_t h = 2166136261u;
  for (const char* p = a; p && *p; ++p) h = (h ^ (uint8_t)*p) * 16777619u;
  h = (h ^ '|') * 16777619u;
  for (const char* p = b; p && *p; ++p) h = (h ^ (uint8_t)*p) * 16777619u;
  return h ? h : 1;
}
static uint32_t spTrackHash() { return textHash(spTitle, spArtist); }

static void resetTrackExtras() {
  lrcCount      = 0;
  lrcSynced     = true;
  lrcState      = 0;
  lrcKey        = 0;
  lrcRetryAt    = 0;
  lrcInfo[0]    = 0;
}

// Client secret opsional: helper memakai PKCE, jadi cukup ID + refresh token.
static bool spotifyConfigured() {
  return spId[0] && spRefresh[0];
}

static void setSpotifyCredentials(const String& id, const String& secret,
                                  const String& refresh) {
  snprintf(spId,     sizeof(spId),     "%s", id.c_str());
  snprintf(spSecret, sizeof(spSecret), "%s", secret.c_str());
  snprintf(spRefresh,sizeof(spRefresh),"%s", refresh.c_str());
  spAccess[0] = 0; spAccessUntil = 0; spError = "-"; spGen++;
  prefs.putString("spid", spId);
  prefs.putString("spsec", spSecret);
  prefs.putString("sprt", spRefresh);
  Serial.printf("[sp] kredensial disimpan (%u/%u/%u char)\n",
                (unsigned)id.length(), (unsigned)secret.length(),
                (unsigned)refresh.length());
}

static void clearSpotifyCredentials() {
  spId[0] = spSecret[0] = spRefresh[0] = spAccess[0] = 0;
  spAccessUntil = 0; spError = "-"; spGen++;
  spHaveTrack = spPlaying = false;
  spTitle[0] = spArtist[0] = 0;
  spProgress = spDuration = 0;
  spFromUsb = false; spUsbAt = 0;
  spKey = 0; resetTrackExtras();
  prefs.remove("spid"); prefs.remove("spsec"); prefs.remove("sprt");
  Serial.println("[sp] kredensial dihapus");
}

// Refresh token Spotify bisa diganti server. Simpan yang baru diam-diam.
static bool spotifyRefresh(WiFiClientSecure& tls) {
  if (!spotifyConfigured()) { spError = "belum ada kredensial"; return false; }

  String body = "grant_type=refresh_token&refresh_token=" +
                urlEncode(String(spRefresh));
  String headers = "Content-Type: application/x-www-form-urlencoded\r\n";
  if (spSecret[0]) {
    // App confidential: tukar token pakai Basic auth.
    headers = "Authorization: Basic " +
              base64Encode(String(spId) + ":" + String(spSecret)) + "\r\n" + headers;
  } else {
    // App publik/PKCE: cukup client_id di body, tanpa secret.
    body += "&client_id=" + urlEncode(String(spId));
  }
  String resp;
  int code = 0;
  if (!httpsRaw(tls, "sp", "accounts.spotify.com", "POST", "/api/token",
                headers, body, resp, code) || code != 200) {
    spError = "refresh ditolak";
    spAccess[0] = 0;
    return false;
  }

  JsonDocument doc;
  if (deserializeJson(doc, resp)) { spError = "json token"; return false; }
  const char* tok = doc["access_token"];
  if (!tok || !*tok) { spError = "token kosong"; return false; }
  snprintf(spAccess, sizeof(spAccess), "%s", tok);

  long expires = doc["expires_in"] | 3600L;
  if (expires < 120) expires = 3600;
  spAccessUntil = millis() + (uint32_t)(expires - 60) * 1000UL;

  const char* rt = doc["refresh_token"];
  if (rt && *rt && strcmp(rt, spRefresh) != 0) {
    snprintf(spRefresh, sizeof(spRefresh), "%s", rt);
    prefs.putString("sprt", spRefresh);
    Serial.println("[sp] refresh token diperbarui");
  }
  spError = "-";
  return true;
}

// ------------------------------------------------------------ lirik
static void lrcAdd(uint32_t t, const char* txt) {
  if (lrcCount >= LRC_MAX) return;
  char clean[LRC_TEXT];
  sanitize(clean, sizeof(clean), txt);
  if (!clean[0]) return;
  lrcLines[lrcCount].t = t;
  memcpy(lrcLines[lrcCount].text, clean, sizeof(clean));
  lrcCount++;
}

static bool parseLrc(const char* src, bool synced) {
  lrcCount  = 0;
  lrcSynced = synced;
  if (!src) return false;
  const char* p = src;
  while (*p && lrcCount < LRC_MAX) {
    const char* e   = strchr(p, '\n');
    const char* end = e ? e : p + strlen(p);

    uint32_t stamps[6];
    int ns = 0;
    const char* q = p;
    while (q < end && *q == '[' && ns < 6) {
      const char* close = (const char*)memchr(q, ']', (size_t)(end - q));
      if (!close) break;
      char tag[20];
      size_t tl = (size_t)(close - q - 1);
      if (tl >= sizeof(tag)) break;
      memcpy(tag, q + 1, tl);
      tag[tl] = 0;
      int mm = -1, ss = -1, frac = 0;
      int n = sscanf(tag, "%d:%d.%d", &mm, &ss, &frac);
      if (n < 2 || mm < 0 || ss < 0 || ss > 59) break;
      uint32_t t = (uint32_t)mm * 60000UL + (uint32_t)ss * 1000UL;
      if (n >= 3) {
        int digits = 0;
        const char* dot = strchr(tag, '.');
        if (dot) digits = (int)strlen(dot + 1);
        uint32_t f = (frac < 0) ? 0 : (uint32_t)frac;
        if      (digits == 1) f *= 100;
        else if (digits == 2) f *= 10;
        else if (digits >  3) f /= 10;
        t += f;
      }
      stamps[ns++] = t;
      q = close + 1;
    }
    if (ns) {
      while (q < end && (*q == ' ' || *q == '\t')) ++q;
      if (q < end) {
        char tmp[LRC_TEXT];
        size_t n = (size_t)(end - q);
        if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
        memcpy(tmp, q, n);
        tmp[n] = 0;
        for (int i = 0; i < ns && lrcCount < LRC_MAX; ++i) lrcAdd(stamps[i], tmp);
      }
    }
    if (!e) break;
    p = e + 1;
  }

  for (int i = 1; i < lrcCount; ++i) {       // urutkan berdasarkan waktu
    LrcLine v = lrcLines[i];
    int j = i - 1;
    while (j >= 0 && lrcLines[j].t > v.t) { lrcLines[j + 1] = lrcLines[j]; --j; }
    lrcLines[j + 1] = v;
  }
  return lrcCount > 0;
}

// Lagu tanpa syncedLyrics: baris teks dibagi rata sepanjang durasi supaya
// tetap bisa dibaca (tanpa penanda sinkron).
static bool parsePlain(const char* src, uint32_t durMs) {
  lrcCount  = 0;
  lrcSynced = false;
  if (!src) return false;
  const char* p = src;
  while (*p && lrcCount < LRC_MAX) {
    const char* e   = strchr(p, '\n');
    const char* end = e ? e : p + strlen(p);
    char raw[LRC_TEXT], clean[LRC_TEXT];
    size_t n = (size_t)(end - p);
    if (n >= sizeof(raw)) n = sizeof(raw) - 1;
    memcpy(raw, p, n);
    raw[n] = 0;
    sanitize(clean, sizeof(clean), raw);
    if (clean[0]) {
      memcpy(lrcLines[lrcCount].text, clean, sizeof(clean));
      lrcCount++;
    }
    if (!e) break;
    p = e + 1;
  }
  if (!lrcCount) return false;
  uint32_t step = durMs > 10000 ? durMs / lrcCount : 4000;
  if (step < 1000) step = 1000;
  for (int i = 0; i < lrcCount; ++i) lrcLines[i].t = (uint32_t)i * step;
  return true;
}

static void lyricsTask(WiFiClientSecure& tls) {
  if (!spHaveTrack || !spTitle[0]) return;
  if (WiFi.status() != WL_CONNECTED) return;

  uint32_t key = spTrackHash();
  uint32_t now = millis();
  if (lrcState == 1 && now - lrcRetryAt > 45000) {  // jaga-jaga kalau macet
    lrcState = 0;
    lrcKey   = 0;
  }
  if (lrcKey == key && lrcState != 0) {
    if (lrcState != 3) return;                       // sudah ada / sedang ambil
    if (now - lrcRetryAt < 300000UL) return;         // coba lagi tiap 5 menit
  }

  lrcKey     = key;
  lrcState   = 1;
  lrcRetryAt = now;
  lrcCount   = 0;
  snprintf(lrcInfo, sizeof(lrcInfo), "mencari lirik");

  String path = String("/api/get?artist_name=") + urlEncode(String(spArtist)) +
                "&track_name=" + urlEncode(String(spTitle));
  if (spDuration) path += "&duration=" + String(spDuration / 1000);

  String resp;
  int code = 0;
  bool ok = httpsRaw(tls, "lrc", "lrclib.net", "GET", path,
                     "Accept: application/json\r\n", "", resp, code, 20000);
  if (!ok || code != 200 || !resp.length()) {
    lrcState   = 3;
    lrcRetryAt = now - 280000UL;                     // coba lagi ~20 detik
    snprintf(lrcInfo, sizeof(lrcInfo), "lirik tidak ditemukan");
    Serial.printf("[lrc] gagal http=%d body=%u\n", code, (unsigned)resp.length());
    return;
  }

  // Body sengaja dipotong tepat sebelum "lyricsfile"; rapikan jadi JSON sah
  // dengan memotong koma terakhir lalu menutup objek.
  int lfKey = resp.indexOf("\"lyricsfile\"");
  if (lfKey > 0) {
    int cut = resp.lastIndexOf(',', lfKey);
    if (cut > 0) {
      resp.remove(cut);
      resp += "}";
    }
  }

  // Ambil dua kolom saja: lyricsfile/metadata tidak perlu dan boros heap.
  JsonDocument filter;
  filter["syncedLyrics"] = true;
  filter["plainLyrics"]  = true;
  JsonDocument doc;
  DeserializationError jerr =
      deserializeJson(doc, resp, DeserializationOption::Filter(filter));
  if (jerr) {
    lrcState   = 3;
    lrcRetryAt = now - 280000UL;
    snprintf(lrcInfo, sizeof(lrcInfo), "balasan lirik rusak");
    char potong[81];
    snprintf(potong, sizeof(potong), "%.80s", resp.c_str());
    Serial.printf("[lrc] json gagal: %s | %s\n", jerr.c_str(), potong);
    return;
  }
  const char* synced = doc["syncedLyrics"] | "";
  const char* plain  = doc["plainLyrics"] | "";
  bool okLrc = (synced && *synced) ? parseLrc(synced, true) : false;
  if (!okLrc && plain && *plain) okLrc = parsePlain(plain, spDuration);
  if (okLrc) {
    lrcState = 2;
    snprintf(lrcInfo, sizeof(lrcInfo), "%s", lrcSynced ? "sinkron" : "teks");
    Serial.printf("[lrc] %s: %u baris (%s)\n", spTitle, (unsigned)lrcCount,
                  lrcSynced ? "sinkron" : "tanpa waktu");
  } else {
    lrcState = 3;
    snprintf(lrcInfo, sizeof(lrcInfo), "lirik tidak ada");
    Serial.printf("[lrc] kosong: %s\n", spTitle);
  }
}

static void spotifyTask(WiFiClientSecure& tls) {
  static uint32_t lastTry = 0;
  static uint32_t wait    = 10000;
  static uint32_t seenGen = 0;

  if (seenGen != spGen) {              // kredensial baru -> token lama dibuang
    seenGen = spGen;
    spAccess[0] = 0; spAccessUntil = 0; wait = 10000; lastTry = 0;
  }
  if (!spotifyConfigured()) return;
  if (WiFi.status() != WL_CONNECTED) return;
  // Kalau PC sedang mengirim lagu lewat kabel, jangan rebutan dengan polling.
  if (spFromUsb && millis() - spUsbAt < 20000) return;

  uint32_t now = millis();
  if (lastTry && now - lastTry < wait) return;
  lastTry = now;

  if (!spAccess[0] || now >= spAccessUntil) {
    if (!spotifyRefresh(tls)) { wait = 30000; return; }
  }

  String headers = String("Authorization: Bearer ") + spAccess +
                   "\r\nAccept: application/json\r\n";
  String resp;
  int code = 0;
  bool ok = httpsRaw(tls, "sp", "api.spotify.com", "GET",
                     "/v1/me/player/currently-playing?additional_types=track,episode",
                     headers, "", resp, code);
  if (!ok) { spError = "HTTPS gagal"; tls.stop(); wait = 30000; return; }
  if (code == 401) {                   // token kedaluwarsa lebih awal
    spAccess[0] = 0; spAccessUntil = 0; wait = 10000; return;
  }
  if (code == 204 || !resp.length()) {
    spHaveTrack = spPlaying = false;
    spTitle[0] = spArtist[0] = 0;
    spProgress = spDuration = 0;
    if (spKey) { spKey = 0; resetTrackExtras(); }
    spUpdated = millis(); spError = "-"; wait = 10000;
    return;
  }
  if (code != 200) { spError = "HTTP"; wait = 30000; return; }

  JsonDocument doc;
  if (deserializeJson(doc, resp)) { spError = "json"; wait = 30000; return; }
  JsonObject item = doc["item"];
  if (item.isNull()) {
    spHaveTrack = spPlaying = false;
    spTitle[0] = spArtist[0] = 0;
    spProgress = spDuration = 0;
    if (spKey) { spKey = 0; resetTrackExtras(); }
    spUpdated = millis(); wait = 10000;
    return;
  }

  sanitize(spTitle,  sizeof(spTitle),  item["name"] | "");
  sanitize(spArtist, sizeof(spArtist), item["artists"][0]["name"] | "");
  uint32_t h = spTrackHash();
  if (h != spKey) {                 // lagu berganti -> lirik lama dibuang
    spKey = h;
    resetTrackExtras();
  }
  spFromUsb  = false;               // data WiFi ini yang paling baru

  spPlaying  = doc["is_playing"] | false;
  spProgress = doc["progress_ms"] | 0UL;
  spDuration = item["duration_ms"] | 0UL;
  spHaveTrack = true;
  spUpdated = millis();
  spError = "-";
  wait = 10000;
  Serial.printf("[sp] %s - %s (%s)\n", spTitle, spArtist,
                spPlaying ? "play" : "pause");
}

// Poll Telegram & Spotify bergantian dalam satu task. Handshake TLS bisa
// makan beberapa detik; kalau dipanggil dari loop(), webserver/OLED tersendat.
static bool netTaskStarted = false;

static void networkPollingTask(void*) {
  static WiFiClientSecure tls;
  tls.setInsecure();
  tls.setHandshakeTimeout(8000);
  tls.setTimeout(3000);              // batas antar-byte untuk Stream
  tls.setConnectionTimeout(5000);    // batas recv/send socket (anti-hang)

  for (;;) {
    // Tanpa router/internet, jangan buang waktu & radio untuk TLS. Webserver,
    // hotspot, OLED, dan navigasi kompas tetap jalan penuh secara lokal.
    if (WiFi.status() == WL_CONNECTED) {
      telegramTask(tls);
      spotifyTask(tls);
      lyricsTask(tls);
#if AUTO_IP_GEO
      geoIpTask();      // dipindah dari loop(): HTTP bisa memblokir ~7 detik
#endif
      weatherTask();    // sama; kalau di loop(), halaman web ikut tersendat
    }
    vTaskDelay(pdMS_TO_TICKS(500));
  }
}

// Posisi "fix" sekarang berarti ada lokasi dari HP/web atau IP publik.
static bool havePhonePos() {
  return wxLocSet || !isnan(wxIpLat);
}

// ------------------------------------------------------------ gambar
static void drawTrunc(int x, int y, const char* s, int maxChars) {
  char b[80];
  strncpy(b, s, sizeof(b) - 1);
  b[sizeof(b) - 1] = 0;
  int n = (int)strlen(b);
  if (n > maxChars && maxChars >= 4) {
    b[maxChars - 3] = '.';
    b[maxChars - 2] = '.';
    b[maxChars - 1] = '.';
    b[maxChars]     = 0;
  }
  oled.drawStr(x, y, b);
}

static void drawStatusBar() {
  oled.setFont(u8g2_font_5x7_tf);
  char b[32];
  if (!localNow(nullptr)) {
    oled.drawStr(0, 63, "HP: 192.168.4.1");
  } else {
    snprintf(b, sizeof(b), "%s j:%s%s",
             WiFi.status() == WL_CONNECTED ? "wifi" : "ap",
             clockSrcName(),
             mqtt.connected() ? " mq" : "");
    oled.drawStr(0, 63, b);
  }

  char u[10] = "";
  if (unreadCount) {
    snprintf(u, sizeof(u), "msg%u", (unsigned)unreadCount);
    oled.drawStr(127 - oled.getStrWidth(u), 63, u);
  }
  if (battLevel() >= 0) {
    char p[10];
    snprintf(p, sizeof(p), "%d%%%s", battLevel(), battCharging() ? "+" : "");
    int px = 127 - oled.getStrWidth(p);
    if (unreadCount) px -= oled.getStrWidth(u) + 4;
    oled.drawStr(px, 63, p);
  }
}

// ------------------------------------------------------------ wajah mochi
// Animasi ada di include/mood_frames.h: 5 set mood + 1 set idle.
// Idle = happy.gif, Ngantuk = embarrassed.gif (request user).
// Threshold adaptif per frame di generator supaya tidak ada frame blok putih.

static int16_t  faceFrozen = -1;   // >= 0 = tampilkan 1 frame saja (diagnosa /face)

// ---- transisi halus antar wajah ----
#define FACE_BLEND_MS 180
static uint8_t facePrevBuf[MOOD_FRAME_BYTES];  // snapshot frame sebelumnya (1024 byte)
static uint32_t faceBlendUntil = 0;

static uint8_t faceModeNow() {
  if (faceFrozen >= 0) return 3;                     // frame diagnosa
  return 0;                                          // selalu animasi dari GIF
}

// Crossfade 1-bit memakai pola Bayer 4x4 supaya tidak ada garis-garis.
static void blendFromPrev(uint32_t now) {
  if (now >= faceBlendUntil) return;
  uint32_t remain = faceBlendUntil - now;
  int progress = 255 - (int)(remain * 255UL / FACE_BLEND_MS);
  if (progress < 0) progress = 0;
  if (progress > 255) progress = 255;
  uint8_t* bufFast = oled.getBufferPtr();
  if (!bufFast) return;
  if (progress >= 255) return;                     // pakai frame baru semua
  if (progress <= 0) {                             // pakai frame lama semua
    memcpy(bufFast, facePrevBuf, MOOD_FRAME_BYTES);
    return;
  }

  static const uint8_t kBayer[16] = {
     0, 8, 2,10, 12, 4,14, 6, 3,11, 1, 9, 15, 7,13, 5
  };
  uint8_t* buf = oled.getBufferPtr();
  if (!buf) return;

  for (int y = 0; y < MOOD_FRAME_H; ++y) {
    for (int x = 0; x < MOOD_FRAME_W; ++x) {
      int th = kBayer[(y & 3) * 4 + (x & 3)] * 17;  // 0..255
      if (th <= progress) continue;                 // pakai pixel baru
      // framebuffer u8g2 = vertikal, LSB di atas: byte = baris 8 px, bit = y%8
      int idx = (y & ~7) * (MOOD_FRAME_W / 8) + x;
      uint8_t mask = (uint8_t)(1u << (y & 7));
      if (facePrevBuf[idx] & mask) buf[idx] |= mask;
      else                         buf[idx] &= (uint8_t)~mask;
    }
  }
}

// ---- ekspresi mood: ikon kecil di kiri atas, karakter DASAI tetap utuh ----
static void moodHeart(int x, int y, int r) {
  oled.drawDisc(x - r, y, r);
  oled.drawDisc(x + r, y, r);
  oled.drawTriangle(x - 2 * r, y, x + 2 * r, y, x, y + 3 * r);
}

static void drawMoodBadge(uint32_t now) {
  if (moodIdle) return;           // idle = animasi happy.gif tanpa badge mood
  bool eating = (screen == SCR_EAT);
  bool hearts = (react == React::Love && now < reactUntil && !eating);
  bool shake  = (react == React::Shake && now < reactUntil);
  if (mood == Mood::Happy && !eating && !hearts && !shake) return;

  const char* label = moodName(mood);
  if (eating)      label = "Nyam";
  else if (hearts) label = "Elus";
  else if (shake)  label = "Hmph";

  // Badge diletakkan di kiri-bawah: area itu hitam di semua frame GIF, jadi
  // teks putih tidak lagi tertutup karakter (di kiri-atas dulu jadi tidak
  // terbaca). Latar hitam juga dipaksa supaya aman kalau GIF diganti.
  oled.setDrawColor(0);
  oled.drawBox(0, 55, 64, 9);
  oled.setDrawColor(1);
  oled.setFont(u8g2_font_5x7_tf);

  int ix = 3, iy = 59;
  if (hearts) {
    moodHeart(ix, iy, 1);
  } else if (mood == Mood::Sad) {
    oled.drawTriangle(ix, iy - 3, ix - 2, iy, ix + 2, iy);
    oled.drawDisc(ix, iy, 1);
  } else if (mood == Mood::Angry || shake) {
    oled.drawLine(ix - 3, iy - 3, ix + 3, iy + 3);
    oled.drawLine(ix + 3, iy - 3, ix - 3, iy + 3);
  } else if (mood == Mood::Sleepy) {
    oled.drawStr(0, 63, "z");
  } else {
    // lapar / makan: mangkuk kecil
    oled.drawBox(ix - 3, iy + 1, 6, 2);
    oled.drawBox(ix - 2, iy - 1, 4, 1);
  }
  oled.drawStr(10, 63, label);
}
static void drawFace() {
  // Idle = happy.gif (set ke-5). Mood = 5 set ekspresi sesuai enum Mood.
  static uint8_t  whichNow = 0xFF;   // set yang sedang diputar
  static uint16_t frame = 0;
  static uint32_t last  = 0;
  uint32_t now = millis();

  // habis reaksi, kembalikan ke animasi kalau mood-nya Senang
  if (react != React::None && now >= reactUntil) react = React::None;

  if (faceFrozen >= 0) {
    uint16_t cnt = pgm_read_word(&MOOD_FRAME_COUNTS[MOOD_IDLE_SET]);
    int16_t n = faceFrozen;
    if (n >= cnt) n = cnt - 1;
    oled.drawXBMP(0, 0, MOOD_FRAME_W, MOOD_FRAME_H,
                  moodFrame(MOOD_IDLE_SET, (uint16_t)n));
    return;
  }

  uint8_t which = moodIdle ? MOOD_IDLE_SET : (uint8_t)mood;
  if (which >= MOOD_GIF_COUNT) which = 0;
  if (which != whichNow) {              // ganti ekspresi -> mulai dari frame 0
    whichNow = which;
    frame = faceStartFrame;             // 0 normal, atau lanjutan setelah splash
    faceStartFrame = 0;
    last = now;
  }

  uint16_t cnt  = pgm_read_word(&MOOD_FRAME_COUNTS[which]);
  uint16_t base = (uint16_t)(pgm_read_dword(&MOOD_FRAME_OFFSETS[which]) /
                             MOOD_FRAME_BYTES);
  uint16_t delay = (uint16_t)pgm_read_byte(&MOOD_DELAYS[base + frame]) * 10;
  if (delay == 0) delay = 70;

  if (now - last >= delay) {
    uint32_t steps = (now - last) / delay;
    if (steps > 8) steps = 8;                   // kejar waktu setelah jeda panjang
    last = now;
    frame = (frame + steps) % cnt;
  }

  oled.drawXBMP(0, 0, MOOD_FRAME_W, MOOD_FRAME_H, moodFrame(which, frame));
  drawMoodBadge(now);
}

static void drawHome() {
  struct tm t;
  bool tOK = localNow(&t);
  char b[40];

  oled.setFont(u8g2_font_6x10_tf);
  if (tOK)
    snprintf(b, sizeof(b), "%s %02d %s", DAY_ID[t.tm_wday], t.tm_mday, MON_ID[t.tm_mon]);
  else
    snprintf(b, sizeof(b), "sinkron waktu...");
  oled.drawStr(0, 9, b);

  if (unreadCount) {
    snprintf(b, sizeof(b), "MSG %u", (unsigned)unreadCount);
    oled.drawStr(127 - oled.getStrWidth(b), 9, b);
  }

  // jam besar
  char hm[8];
  if (tOK) snprintf(hm, sizeof(hm), "%02d:%02d", t.tm_hour, t.tm_min);
  else     snprintf(hm, sizeof(hm), "--:--");

  oled.setFont(u8g2_font_logisoso26_tn);
  int w = oled.getStrWidth(hm);
  oled.drawStr(0, 40, hm);

  // suhu di kanan
  int tempX = 128;
  if (wx.valid) {
    char tb[8];
    snprintf(tb, sizeof(tb), "%.0f", wx.temp);
    oled.setFont(u8g2_font_helvB14_tf);
    int tw = oled.getStrWidth(tb);
    tempX  = 127 - tw - 12;
    oled.drawStr(tempX, 40, tb);
    oled.drawDisc(tempX + tw + 3, 30, 1);
    oled.drawStr(tempX + tw + 6, 40, "C");
  }

  // detik kalau masih ada ruang
  if (tOK && w + 22 < tempX) {
    oled.setFont(u8g2_font_6x10_tf);
    snprintf(b, sizeof(b), "%02d", t.tm_sec);
    oled.drawStr(w + 4, 40, b);
  }

  // baris cuaca; kalau jam belum ada, prioritaskan petunjuk set jam dari HP
  oled.setFont(u8g2_font_6x10_tf);
  if (!tOK) {
    oled.drawStr(0, 53, "WiFi: mochi-dasai");
  } else if (wx.valid) {
    oled.drawStr(0, 53, wxText(wx.code));
    snprintf(b, sizeof(b), "%d%%", (int)roundf(wx.rh));
    oled.drawStr(127 - oled.getStrWidth(b), 53, b);
  } else {
    oled.drawStr(0, 53, "cuaca: butuh internet");
  }

  drawStatusBar();
}

// ---- ikon belokan: panah besar, digambar dari segitiga + kotak
static void thickLine(int x0, int y0, int x1, int y1, int w) {
  int dx = x1 - x0, dy = y1 - y0;
  for (int i = -w / 2; i <= w / 2; i++) {
    if (dx > dy) oled.drawLine(x0, y0 + i, x1, y1 + i);
    else         oled.drawLine(x0 + i, y0, x1 + i, y1);
  }
}

// Panah kompas: 0=Utara, 1=Timur Laut, ... 7=Barat Laut.
static void drawCompassArrow(int cx, int cy, uint8_t dir) {
  const float kRad = 0.0174532925f;
  float rad = (float)dir * 45.0f * kRad;
  float dx = sin(rad), dy = -cos(rad);       // 0 derajat = atas
  float px = -dy, py = dx;                   // tegak lurus
  int x0 = cx - (int)(dx * 11), y0 = cy - (int)(dy * 11);
  int x1 = cx + (int)(dx * 11), y1 = cy + (int)(dy * 11);
  thickLine(x0, y0, x1, y1, 5);
  int hx = x1 - (int)(dx * 8), hy = y1 - (int)(dy * 8);
  oled.drawTriangle(x1, y1,
                    hx + (int)(px * 7), hy + (int)(py * 7),
                    hx - (int)(px * 7), hy - (int)(py * 7));
}

static void drawTurnIcon(int cx, int cy, uint8_t kind) {
  if (kind >= NAV_N && kind <= NAV_NW) {
    drawCompassArrow(cx, cy, (uint8_t)(kind - NAV_N));
    return;
  }
  switch (kind) {
    case NAV_LEFT:
      oled.drawTriangle(cx - 17, cy, cx - 1, cy - 12, cx - 1, cy + 12);
      oled.drawBox(cx - 2, cy - 5, 19, 10);
      break;

    case NAV_RIGHT:
      oled.drawTriangle(cx + 17, cy, cx + 1, cy - 12, cx + 1, cy + 12);
      oled.drawBox(cx - 17, cy - 5, 19, 10);
      break;

    case NAV_SLIGHT_LEFT:
      thickLine(cx + 12, cy + 17, cx - 6, cy - 5, 9);
      oled.drawTriangle(cx - 13, cy - 15, cx - 1, cy - 9, cx - 9, cy + 2);
      break;

    case NAV_SLIGHT_RIGHT:
      thickLine(cx - 12, cy + 17, cx + 6, cy - 5, 9);
      oled.drawTriangle(cx + 13, cy - 15, cx + 1, cy - 9, cx + 9, cy + 2);
      break;

    case NAV_UTURN:
      oled.drawEllipse(cx, cy - 4, 11, 10,
                       U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
      oled.drawBox(cx - 12, cy - 5, 6, 20);          // kaki kiri turun
      oled.drawBox(cx + 6, cy - 5, 6, 9);            // kaki kanan pendek
      oled.drawTriangle(cx + 9, cy + 14, cx + 2, cy + 4, cx + 16, cy + 4);
      break;

    case NAV_ROUNDABOUT:
      oled.drawCircle(cx - 2, cy, 11);
      oled.drawDisc(cx - 2, cy, 4);
      oled.drawBox(cx + 12, cy - 4, 12, 8);          // jalan keluar
      oled.drawTriangle(cx + 19, cy + 9, cx + 8, cy + 2, cx + 8, cy + 16);
      break;

    case NAV_ARRIVE:
      oled.drawDisc(cx, cy - 6, 5);                   // tiang bendera
      oled.drawBox(cx - 1, cy - 1, 3, 15);
      oled.drawBox(cx + 2, cy - 12, 12, 8);           // bendera
      break;

    default:  // NAV_STRAIGHT
      oled.drawTriangle(cx, cy - 17, cx - 12, cy + 1, cx + 12, cy + 1);
      oled.drawBox(cx - 5, cy - 1, 10, 19);
      break;
  }
}

static const char* navText(uint8_t kind) {
  switch (kind) {
    case NAV_LEFT:         return "BELOK KIRI";
    case NAV_RIGHT:        return "BELOK KANAN";
    case NAV_SLIGHT_LEFT:  return "AGAK KIRI";
    case NAV_SLIGHT_RIGHT: return "AGAK KANAN";
    case NAV_UTURN:        return "PUTAR BALIK";
    case NAV_ROUNDABOUT:   return "BUNDARAN";
    case NAV_ARRIVE:       return "TIBA DI TUJUAN";
    case NAV_N:            return "ARAH UTARA";
    case NAV_NE:           return "ARAH TIMUR LAUT";
    case NAV_E:            return "ARAH TIMUR";
    case NAV_SE:           return "ARAH TENGGARA";
    case NAV_S:            return "ARAH SELATAN";
    case NAV_SW:           return "ARAH BARAT DAYA";
    case NAV_W:            return "ARAH BARAT";
    case NAV_NW:           return "ARAH BARAT LAUT";
    default:               return "LURUS";
  }
}

static bool navActive() {
  return nav.valid && (routeActive || (millis() - nav.at) < NAV_TTL_MS);
}

static void drawNav() {
  char b[48];
  bool pos = havePhonePos();

  if (navActive()) {
    // Header
    oled.setFont(u8g2_font_5x7_tf);
    oled.drawStr(0, 7, "NAVIGASI");
#if HAS_CHRONOS
    if (chronosNavEta[0]) {
      int ew = oled.getUTF8Width(chronosNavEta);
      oled.drawStr(127 - ew, 7, chronosNavEta);
    } else
#endif
    {
      const char* src = pos ? wxSource() : "-";
      int sw = oled.getUTF8Width(src);
      oled.drawStr(127 - sw, 7, src);
    }
    oled.drawHLine(0, 9, 128);

    // Ikon belokan kiri
    drawTurnIcon(20, 38, nav.kind);

    // Jarak besar
    if (nav.dist >= 1000)
      snprintf(b, sizeof(b), "%.1f", nav.dist / 1000.0f);
    else
      snprintf(b, sizeof(b), "%u", (unsigned)nav.dist);
    oled.setFont(u8g2_font_logisoso20_tn);
    int dw = oled.getStrWidth(b);
    int dx = 48;
    oled.drawStr(dx, 36, b);

    // Unit
    const char* unit = nav.dist >= 1000 ? "km" : "m";
    oled.setFont(u8g2_font_6x10_tf);
    oled.drawStr(dx + dw + 3, 25, unit);

    // Arah/manuver
    drawTrunc(48, 47, navText(nav.kind), 13);

    // Nama jalan / tujuan
    oled.setFont(u8g2_font_5x7_tf);
    const char* road = nav.road[0] ? nav.road
#if HAS_CHRONOS
                     : (chronosNavTitle[0] ? chronosNavTitle : "ikut arah panah");
#else
                     : "ikut arah panah";
#endif
    drawTrunc(0, 57, road, 21);

    // Footer: kecepatan Chronos atau status rute
#if HAS_CHRONOS
    if (chronosNavSpeed[0]) {
      drawTrunc(0, 64, chronosNavSpeed, 10);
      const char* r = routeActive ? "rute aktif" : "chronos";
      oled.drawStr(127 - oled.getUTF8Width(r), 64, r);
    } else
#endif
    {
      const char* r = routeActive ? "rute aktif" : (pos ? "siap navigasi" : "butuh lokasi HP");
      oled.drawStr(0, 64, r);
    }
    return;
  }

  // ---- mode standby: belum ada navigasi aktif
  oled.setFont(u8g2_font_5x7_tf);
  oled.drawStr(0, 7, "NAVIGASI");
  const char* st = pos ? wxSource() : "kosong";
  oled.drawStr(127 - oled.getUTF8Width(st), 7, st);
  oled.drawHLine(0, 9, 128);

  oled.setFont(u8g2_font_6x10_tf);
  if (pos) {
    oled.drawStr(0, 24, "Lokasi siap");
    oled.setFont(u8g2_font_5x7_tf);
    snprintf(b, sizeof(b), "Lat  %.5f", wxLat);
    oled.drawStr(0, 36, b);
    snprintf(b, sizeof(b), "Lon  %.5f", wxLon);
    oled.drawStr(0, 45, b);
    snprintf(b, sizeof(b), "Sumber: %s", wxSource());
    oled.drawStr(0, 55, b);
  } else {
    oled.drawStr(0, 24, "Belum ada lokasi");
    oled.setFont(u8g2_font_5x7_tf);
    oled.drawStr(0, 38, "Kirim lokasi dari HP/web");
    oled.drawStr(0, 48, "atau mulai navigasi Maps");
  }
  oled.setFont(u8g2_font_5x7_tf);
  oled.drawStr(0, 64, routeActive ? "rute aktif" : "buka /maps di HP");
}

static void drawWx() {
  char b[40];

  oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 9, "CUACA");

  if (!wx.valid) {
    oled.drawStr(0, 38, "mengambil data...");
    oled.setFont(u8g2_font_5x7_tf);
    oled.drawStr(0, 52, WiFi.status() == WL_CONNECTED ? "coba lagi sebentar"
                                                     : "wifi belum tersambung");
    return;
  }

  oled.setFont(u8g2_font_5x7_tf);
  snprintf(b, sizeof(b), "%lum lalu", (unsigned long)((millis() - wx.updated) / 60000));
  oled.drawStr(127 - oled.getStrWidth(b), 9, b);

  // suhu besar
  snprintf(b, sizeof(b), "%.1f", wx.temp);
  oled.setFont(u8g2_font_helvB18_tf);
  int w = oled.getStrWidth(b);
  oled.drawStr(0, 36, b);
  oled.drawDisc(w + 5, 20, 2);
  oled.drawStr(w + 10, 36, "C");

  oled.setFont(u8g2_font_helvB10_tf);
  oled.drawStr(0, 49, wxText(wx.code));

  oled.setFont(u8g2_font_5x7_tf);
  snprintf(b, sizeof(b), "terasa %.0fC  RH%d%%  %.0fkm/j",
           wx.feels, (int)roundf(wx.rh), wx.wind);
  oled.drawStr(0, 59, b);
}

static void drawMsg() {
  oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 9, "PESAN");

  if (inboxCount == 0) {
    oled.drawStr(16, 34, "belum ada pesan");
    oled.setFont(u8g2_font_5x7_tf);
    oled.drawStr(16, 46, "web: /next /clear");
    oled.drawStr(16, 55, "notif: /notify");
    oled.drawStr(16, 63, "atau bot Telegram");
    return;
  }

  oled.setFont(u8g2_font_5x7_tf);
  char b[12];
  snprintf(b, sizeof(b), "%u/%u", (unsigned)inboxCount, (unsigned)INBOX_MAX);
  oled.drawStr(127 - oled.getStrWidth(b), 9, b);

  for (int i = 0; i < 2 && (int)noteIndex + i < inboxCount; ++i) {
    int idx = noteIndex + i;
    int y = 21 + i * 23;
    char line[36];
    snprintf(line, sizeof(line), "[%s] %s", inbox[idx].src, inbox[idx].from);
    oled.setFont(u8g2_font_6x10_tf);
    drawTrunc(0, y, line, 19);
    if (inbox[idx].unread) oled.drawDisc(124, y - 3, 1);
    oled.setFont(u8g2_font_6x10_tf);
    drawTrunc(4, y + 11, inbox[idx].text, 20);
  }

  if (inboxCount > 2) {
    oled.setFont(u8g2_font_5x7_tf);
    snprintf(b, sizeof(b), "+%d lagi", inboxCount - 2);
    oled.drawStr(0, 63, b);
  }
}

static void drawBattery() {
  char b[40];
  int  lvl = battLevel();
  bool chg = battCharging();
  const char* src = battSource();
  bool hp = hwBatt < 0;                 // tidak ada ADC -> data dari HP

  oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 9, hp ? "MONITOR HP" : "BATERAI");
  if (hp && phoneNet[0])
    oled.drawStr(127 - oled.getStrWidth(phoneNet), 9, phoneNet);
  else
    oled.drawStr(127 - oled.getStrWidth(src), 9, src);

  if (lvl < 0) {
    oled.setFont(u8g2_font_helvB14_tf);
    oled.drawStr(0, 42, "-");
    oled.setFont(u8g2_font_6x10_tf);
    oled.drawStr(20, 42, "belum ada data");
    oled.setFont(u8g2_font_5x7_tf);
    oled.drawStr(0, 62, hp ? "buka APK Mochi di HP" : "pasang pembagi tegangan");
    return;
  }

  snprintf(b, sizeof(b), "%d", lvl);
  oled.setFont(u8g2_font_logisoso26_tn);
  int w = oled.getStrWidth(b);
  oled.drawStr(0, 40, b);
  oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(w + 4, 40, "%");

  // ikon baterai: bingkai + isian sesuai level
  const int bx = 90, by = 26, bw = 28, bh = 14;
  oled.drawFrame(bx, by, bw, bh);
  oled.drawBox(bx + bw + 1, by + 4, 3, 6);
  int fill = (bw - 4) * lvl / 100;
  if (fill > 0) oled.drawBox(bx + 2, by + 2, fill, bh - 4);
  if (chg) {
    // kilat kecil di atas ikon
    oled.drawLine(bx + 16, by - 4, bx + 12, by + 1);
    oled.drawLine(bx + 12, by + 1, bx + 16, by + 1);
    oled.drawLine(bx + 16, by + 1, bx + 12, by + 6);
  }

  oled.setFont(u8g2_font_5x7_tf);
  oled.drawStr(0, 53, chg ? "mengisi" : "tidak mengisi");
  uint32_t stamp = hwBatt >= 0 ? hwBattAt : phoneBattAt;
  if (stamp == 0)
    snprintf(b, sizeof(b), "tersimpan");
  else {
    uint32_t age = (millis() - stamp) / 1000;
    if (age < 60)        snprintf(b, sizeof(b), "baru");
    else if (age < 3600) snprintf(b, sizeof(b), "%lum lalu", (unsigned long)(age / 60));
    else                 snprintf(b, sizeof(b), "%luh lalu", (unsigned long)(age / 3600));
  }
  oled.drawStr(127 - oled.getStrWidth(b), 53, b);
  if (hp) {
    if (unreadCount)
      snprintf(b, sizeof(b), "notif %u belum dibaca", (unsigned)unreadCount);
    else
      snprintf(b, sizeof(b), "HP terhubung");
  } else {
    snprintf(b, sizeof(b), "dari %s (ADC)", src);
  }
  oled.drawStr(0, 63, b);
}

// Potong teks supaya muat di satu baris (dipakai untuk nama artis).
static void drawFit(int x, int y, const char* s, int maxW) {
  if (!s || !*s) return;
  if (oled.getUTF8Width(s) <= maxW) { oled.drawStr(x, y, s); return; }
  char t[96];
  size_t n = strlen(s);
  if (n >= sizeof(t)) n = sizeof(t) - 1;
  memcpy(t, s, n);
  t[n] = 0;
  while (n > 0) {
    t[n] = 0;
    if (n + 2 < sizeof(t)) { t[n] = '.'; t[n + 1] = '.'; t[n + 2] = 0; }
    if (oled.getUTF8Width(t) <= maxW) break;
    --n;
  }
  oled.drawStr(x, y, t);
}

// Salin teks ke buffer, potong dengan ".." kalau lebih lebar dari maxW.
// Font yang dipakai adalah font OLED yang sedang aktif.
static void fitInto(char* dst, size_t n, const char* s, int maxW) {
  if (!dst || !n) return;
  if (!s) s = "";
  if (oled.getUTF8Width(s) <= maxW) { snprintf(dst, n, "%s", s); return; }
  size_t len = strlen(s);
  if (len >= n) len = n - 1;
  memcpy(dst, s, len);
  dst[len] = 0;
  while (len > 0) {
    if (len + 3 <= n) { dst[len] = '.'; dst[len + 1] = '.'; dst[len + 2] = 0; }
    if (oled.getUTF8Width(dst) <= maxW) break;
    --len;
    dst[len] = 0;
  }
}

// Bagi teks jadi maksimal 2 baris pada spasi terakhir yang masih muat.
static void splitWrap(const char* s, int maxW, char* a, size_t an,
                      char* b, size_t bn) {
  b[0] = 0;
  fitInto(a, an, s, maxW);
  if (!s || oled.getUTF8Width(s) <= maxW) return;

  char tmp[160];
  snprintf(tmp, sizeof(tmp), "%s", s);
  int cut = -1;
  for (char* p = tmp; *p; ++p) {
    if (*p != ' ') continue;
    *p = 0;
    int w = oled.getUTF8Width(tmp);
    *p = ' ';
    if (w <= maxW) cut = (int)(p - tmp);
    else break;
  }
  if (cut > 0) {
    size_t n1 = (size_t)cut;
    if (n1 >= an) n1 = an - 1;
    memcpy(a, s, n1);
    a[n1] = 0;
    const char* rest = s + cut + 1;
    while (*rest == ' ') ++rest;
    fitInto(b, bn, rest, maxW);
  }
}

static bool spIsPlaying() {
  return spPlaying && (!spFromUsb || millis() - spUsbAt < 30000);
}

static uint32_t spPositionMs() {
  uint32_t pos = spProgress;
  if (spIsPlaying() && spUpdated) {
    uint32_t age = (millis() - spUpdated) / 1000;
    if (age < 300) pos += age * 1000UL;
  }
  if (spDuration && pos > spDuration) pos = spDuration;
  return pos;
}

static void drawSpotify() {
  bool playing = spIsPlaying();
  const char* src = spFromUsb ? "USB" : "wifi";

  auto header = [&](const char* right, bool showState) {
    oled.setFont(u8g2_font_5x7_tf);
    oled.drawStr(0, 7, "MUSIK");
    if (showState) {
      int iconX = 34;
      if (playing) {
        oled.drawTriangle(iconX, 1, iconX, 7, iconX + 5, 4);
      } else {
        oled.drawBox(iconX, 1, 2, 6);
        oled.drawBox(iconX + 4, 1, 2, 6);
      }
    }
    int rw = oled.getUTF8Width(right);
    oled.drawStr(127 - rw, 7, right);
    oled.drawHLine(0, 9, 128);
  };

  // ---- belum ada sumber lagu
  if (!spotifyConfigured() && !spHaveTrack) {
    header("off", false);
    oled.setFont(u8g2_font_6x10_tf);
    const char* a = "Belum ada musik";
    oled.drawStr((128 - oled.getUTF8Width(a)) / 2, 30, a);
    oled.setFont(u8g2_font_5x7_tf);
    const char* b = "Play dari Spotify/Chronos";
    oled.drawStr((128 - oled.getUTF8Width(b)) / 2, 44, b);
    char alamat[40];
    snprintf(alamat, sizeof(alamat), "http://%s",
             WiFi.status() == WL_CONNECTED
               ? WiFi.localIP().toString().c_str()
               : WiFi.softAPIP().toString().c_str());
    oled.drawStr((128 - oled.getUTF8Width(alamat)) / 2, 60, alamat);
    return;
  }

  // ---- tidak ada lagu diputar
  if (!spHaveTrack) {
    header(src, true);
    oled.setFont(u8g2_font_6x10_tf);
    const char* a = "Tidak ada lagu";
    oled.drawStr((128 - oled.getUTF8Width(a)) / 2, 30, a);
    oled.setFont(u8g2_font_5x7_tf);
    const char* b = playing ? "Sedang memutar..." : "Putar lagu dari HP";
    oled.drawStr((128 - oled.getUTF8Width(b)) / 2, 44, b);
    const char* c = "Chronos / Spotify";
    oled.drawStr((128 - oled.getUTF8Width(c)) / 2, 60, c);
    return;
  }

  header(src, true);

  // Judul + artis
  oled.setFont(u8g2_font_helvB08_tf);
  char l1[64], l2[64];
  splitWrap(spTitle, 124, l1, sizeof(l1), l2, sizeof(l2));
  if (l2[0]) {
    oled.drawStr(0, 22, l1);
    oled.drawStr(0, 33, l2);
    oled.setFont(u8g2_font_5x7_tf);
    drawFit(0, 44, spArtist[0] ? spArtist : "Artis tidak diketahui", 126);
  } else {
    oled.drawStr(0, 27, l1);
    oled.setFont(u8g2_font_5x7_tf);
    drawFit(0, 41, spArtist[0] ? spArtist : "Artis tidak diketahui", 126);
  }

  // Progress bar + waktu
  uint32_t pos = spPositionMs();
  const int barX = 0;
  const int barY = 50;
  const int barW = 128;
  oled.drawFrame(barX, barY, barW, 4);
  int fill = spDuration ? (int)((long)(barW - 4) * (long)pos / (long)spDuration) : 0;
  if (fill < 0) fill = 0;
  if (fill > barW - 4) fill = barW - 4;
  if (fill > 0) oled.drawBox(barX + 2, barY + 1, fill, 2);

  auto fmt = [](uint32_t ms, char* out, size_t n) {
    uint32_t s = ms / 1000;
    snprintf(out, n, "%u:%02u", (unsigned)(s / 60), (unsigned)(s % 60));
  };
  char elapsed[12], total[12];
  fmt(pos, elapsed, sizeof(elapsed));
  if (spDuration) fmt(spDuration, total, sizeof(total));
  else snprintf(total, sizeof(total), "--:--");

  oled.setFont(u8g2_font_5x7_tf);
  oled.drawStr(0, 63, elapsed);
  int tw = oled.getUTF8Width(total);
  oled.drawStr(127 - tw, 63, total);

  const char* mid = playing ? "PLAY" : "PAUSE";
  int mw = oled.getUTF8Width(mid);
  oled.drawStr((128 - mw) / 2, 63, mid);
}

// ------------------------------------------------------------ lirik
static int lrcIndexAt(uint32_t pos) {
  int cur = 0;
  for (int i = 0; i < lrcCount; ++i) {
    if (lrcLines[i].t <= pos) cur = i;
    else break;
  }
  return cur;
}

static void drawLyrics() {
  oled.setFont(u8g2_font_5x7_tf);
  oled.drawStr(0, 8, "LIRIK");
  const char* st = lrcState == 2 ? (lrcSynced ? "sinkron" : "teks")
                  : lrcState == 1 ? "memuat"
                  : lrcState == 3 ? "tidak ada" : "";
  oled.drawStr(127 - oled.getUTF8Width(st), 8, st);
  oled.drawHLine(0, 11, 128);

  if (!spHaveTrack) {
    oled.setFont(u8g2_font_6x10_tf);
    const char* a = "Putar lagu dulu";
    oled.drawStr((128 - oled.getUTF8Width(a)) / 2, 33, a);
    oled.setFont(u8g2_font_5x7_tf);
    const char* b = "Buka Spotify, lalu play";
    oled.drawStr((128 - oled.getUTF8Width(b)) / 2, 47, b);
    return;
  }

  if (lrcState != 2 || lrcCount == 0) {
    oled.setFont(u8g2_font_5x7_tf);
    drawFit(0, 21, spTitle, 128);
    drawFit(0, 30, spArtist, 128);
    const char* m = lrcState == 1 ? "mencari lirik..."
                  : lrcState == 3 ? (lrcInfo[0] ? lrcInfo : "lirik tidak ada")
                  : "menunggu lirik...";
    oled.setFont(u8g2_font_6x10_tf);
    oled.drawStr((128 - oled.getUTF8Width(m)) / 2, 50, m);
    return;
  }

  uint32_t pos = spPositionMs();
  int cur = lrcIndexAt(pos);

  oled.setFont(u8g2_font_5x7_tf);
  if (cur > 0) drawFit(2, 21, lrcLines[cur - 1].text, 124);

  oled.setFont(u8g2_font_6x10_tf);
  char a[80], b[80];
  splitWrap(lrcLines[cur].text, 124, a, sizeof(a), b, sizeof(b));
  if (b[0]) {
    oled.drawStr(2, 33, a);
    oled.drawStr(2, 45, b);
  } else {
    oled.drawStr(2, 39, a);
  }

  oled.setFont(u8g2_font_5x7_tf);
  if (cur + 1 < lrcCount) drawFit(2, 55, lrcLines[cur + 1].text, 124);
  if (cur + 2 < lrcCount) drawFit(2, 63, lrcLines[cur + 2].text, 124);
}

static void drawSys() {
  char b[48];
  int y = 21;

  oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 9, "SISTEM");

  oled.setFont(u8g2_font_5x7_tf);

  snprintf(b, sizeof(b), "ap   %s", WiFi.softAPIP().toString().c_str());
  oled.drawStr(0, y, b); y += 9;

  snprintf(b, sizeof(b), "ip   %s", WiFi.localIP().toString().c_str());
  oled.drawStr(0, y, b); y += 9;

  snprintf(b, sizeof(b), "web  %s",
           WiFi.status() == WL_CONNECTED ? DEVICE_ID ".local" : "192.168.4.1");
  oled.drawStr(0, y, b); y += 9;

  snprintf(b, sizeof(b), "wifi %d dBm   %s",
           (int)WiFi.RSSI(), WiFi.status() == WL_CONNECTED ? "ok" : "putus");
  oled.drawStr(0, y, b); y += 9;

  uint32_t s = millis() / 1000;
  snprintf(b, sizeof(b), "up %luh%02lum  jam %s",
           (unsigned long)(s / 3600), (unsigned long)((s % 3600) / 60),
           clockSrcName());
  oled.drawStr(0, y, b);
}

// ---- menu sentuh (tahan lama dari wajah) ----
static void drawMenuScreen() {
  oled.setFont(u8g2_font_5x7_tf);
  const int ROWS = 5;
  for (int i = 0; i < MENU_COUNT; ++i) {
    int col = i / ROWS, row = i % ROWS;
    int x = col ? 67 : 2;
    int baseline = 9 + row * 11;              // 9,20,31,42,53
    if (i == menuIndex) {
      oled.setDrawColor(1);
      oled.drawBox(col ? 65 : 0, baseline - 7, 63, 9);
      oled.setDrawColor(0);
    } else {
      oled.setDrawColor(1);
    }
    oled.drawStr(x, baseline, MENU_LABEL[i]);
  }
  oled.setDrawColor(1);
  oled.drawStr(0, 63, "tap=pindah  tahan=pilih");
}

static void drawMoodPicker() {
  oled.setDrawColor(1);
  oled.setFont(u8g2_font_5x7_tf);
  oled.drawStr(0, 8, "tap pindah, tahan pilih");
  for (int i = 0; i <= MOOD_CANCEL; ++i) {
    int baseline = 14 + i * 8;
    if (i == moodIndex) {
      oled.setDrawColor(1);
      oled.drawBox(0, baseline - 7, 128, 8);
      oled.setDrawColor(0);
    } else {
      oled.setDrawColor(1);
    }
    oled.drawStr(6, baseline, i == MOOD_CANCEL ? "Batal (ke menu)" : MOOD_NAME[i]);
  }
  oled.setDrawColor(1);
}

// Kirim frame ke OLED. Kirim seluruh buffer (1024 byte) supaya urutan tile
// SH1106 selalu konsisten. Percobaan update per-tile pernah bikin layar
// bergaris/noise, jadi tidak dipakai. Frame yang benar-benar identik dilewati
// supaya I2C tidak sibuk tanpa perlu mengubah isi layar.
static void sendOledSmart() {
  uint8_t* buf = oled.getBufferPtr();
  if (!buf) {
    oled.sendBuffer();
    frameBytes = MOOD_FRAME_BYTES;
    return;
  }

  if (oledSentValid && memcmp(buf, oledSentBuf, MOOD_FRAME_BYTES) == 0) {
    frameBytes = 0;
    return;                                  // layar identik, I2C tidak disentuh
  }

  oled.sendBuffer();
  memcpy(oledSentBuf, buf, MOOD_FRAME_BYTES);
  oledSentValid = true;
  frameBytes = MOOD_FRAME_BYTES;
}

static void render() {
  uint32_t now = millis();

  uint8_t mode = (screen == SCR_FACE || screen == SCR_EAT) ? faceModeNow() : 255;
  static uint8_t prevMode = 255;
  if (mode != 255 && prevMode != 255 && mode != prevMode) {
    // Ambil snapshot buffer SEBELUM clear, hanya saat transisi wajah.
    uint8_t* prev = oled.getBufferPtr();
    if (prev) memcpy(facePrevBuf, prev, MOOD_FRAME_BYTES);
    faceBlendUntil = now + FACE_BLEND_MS;
  }
  prevMode = mode;

  oled.clearBuffer();
  switch (screen) {
    case SCR_FACE: drawFace(); break;
    case SCR_HOME: drawHome(); break;
    case SCR_NAV:  drawNav();  break;
    case SCR_WX:   drawWx();   break;
    case SCR_MSG:  drawMsg();  break;
    case SCR_SPOTIFY: drawSpotify(); break;
    case SCR_LYRICS:  drawLyrics();  break;
    case SCR_SYS:  drawSys();  break;
    case SCR_BATT: drawBattery(); break;
    case SCR_MENU: drawMenuScreen(); break;
    case SCR_MOOD: drawMoodPicker(); break;
    case SCR_EAT:  drawFace(); break;   // wajah "Nyam"
    default: break;
  }
  if (mode != 255) blendFromPrev(now);
  uint32_t t0 = micros();
  sendOledSmart();
  frameMs = (micros() - t0) / 1000;
}

// ------------------------------------------------------------ tombol
static const uint32_t LONG_PRESS_MS = 500;

// Edge tombol dicatat di interrupt, bukan cuma di-polling di loop. Kalau loop
// sedang sibuk (fetch HTTPS/Telegram), durasi tahan tetap terukur benar dan
// tahan panjang tidak salah jadi sentuhan pendek.
struct BtnEdge { int64_t us; bool down; };
static volatile BtnEdge btnEdgeQ[4];
static volatile uint8_t btnEdgeHead  = 0;
static volatile uint8_t btnEdgeCount = 0;
static int64_t          btnLastIrqUs = 0;
static volatile bool    btnSeen      = false;
static volatile bool    btnLastDown  = false;

static void IRAM_ATTR btnIsr() {
  int64_t t = esp_timer_get_time();
  if (t - btnLastIrqUs < 30000) return;          // debounce 30 ms
  bool down = gpio_get_level((gpio_num_t)PIN_BTN) == (BTN_ACTIVE ? 1 : 0);
  // TTP223 bisa memantul/berdenyut. Edge dengan level yang sama seperti edge
  // terakhir yang diterima bukan transisi asli, jadi buang.
  if (btnSeen && down == btnLastDown) return;
  btnLastIrqUs = t;
  btnSeen      = true;
  btnLastDown  = down;
  uint8_t h = btnEdgeHead;
  btnEdgeQ[h].us   = t;
  btnEdgeQ[h].down = down;
  btnEdgeHead = (h + 1) & 3;
  if (btnEdgeCount < 4) ++btnEdgeCount;
}

static void onShortPress() {
  uint32_t now = millis();
  lastInput = now;
  switch (screen) {
    case SCR_FACE:
      onFaceTap();                       // elus / kasih makan kalau lapar
      break;
    case SCR_MENU:
      menuIndex = (menuIndex + 1) % MENU_COUNT;
      break;
    case SCR_MOOD:
      moodIndex = (moodIndex + 1) % (MOOD_CANCEL + 1);
      break;
    case SCR_EAT:
      break;                             // sedang makan, abaikan tap
    case SCR_MSG:
      markAllRead();
      if (inboxCount > 1) noteIndex = (noteIndex + 1) % inboxCount;
      break;
    case SCR_WX:
      forceWeather = true;               // tap = segar cuaca
      break;
    default:
      screen = (Screen)(((int)screen + 1) % (SCR_BATT + 1));
      if (screen == SCR_MSG) markAllRead();
      break;
  }
  Serial.printf("[ui] tap screen=%s mood=%s\n", SCREEN_NAME[screen], moodName(mood));
}

static void onLongPress() {
  uint32_t now = millis();
  lastInput = now;
  switch (screen) {
    case SCR_FACE:
      openMenu();                        // tahan = buka menu
      break;
    case SCR_MENU:
      onMenuSelect();                    // tahan = pilih item menu
      break;
    case SCR_MOOD:
      if (moodIndex == MOOD_CANCEL) {
        openMenu();                        // "Batal" = kembali ke menu
      } else {
        setMood((Mood)moodIndex);
        react = React::None;
        goFace();
      }
      break;
    case SCR_EAT:
      setMood(Mood::Happy);
      react = React::Love;
      reactUntil = now + 1200;
      goFace();
      break;
    case SCR_MSG:
      clearInbox();
      Serial.println("[ui] notif dihapus");
      openMenu();                          // jangan sampai nyangkut di layar notif
      break;
    default:
      // PERBAIKAN: dari layar jam/cuaca/gps/sistem, tahan harus membuka menu.
      // Sebelumnya cabang ini cuma refresh cuaca sehingga menu tak terjangkau
      // dan ESP32 harus di-reset untuk bisa masuk menu lagi.
      openMenu();
      break;
  }
  Serial.printf("[ui] tahan screen=%s mood=%s\n", SCREEN_NAME[screen], moodName(mood));
}

static void updateButton() {
  if (!HAS_BUTTON) return;

  static bool     held      = false;
  static int64_t  downUs    = 0;
  static bool     longFired = false;
  int64_t nowUs = esp_timer_get_time();

  // Antrean edge: kalau loop sempat terblokir, tekan ANTARA blok itu tetap
  // tercatat (dulu cuma edge terakhir yang tersimpan, jadi bisa hilang).
  while (btnEdgeCount) {
    noInterrupts();
    uint8_t n   = btnEdgeCount;
    uint8_t idx = (btnEdgeHead + 4 - n) & 3;
    BtnEdge e;
    e.us   = btnEdgeQ[idx].us;
    e.down = btnEdgeQ[idx].down;
    btnEdgeCount = n - 1;
    interrupts();

    if (e.down && !held) {
      held = true; downUs = e.us; longFired = false;
    } else if (!e.down && held) {
      uint32_t ms = (uint32_t)((e.us - downUs) / 1000);
      held = false;
      if (!longFired) {
        if (ms >= LONG_PRESS_MS) onLongPress();
        else if (ms >= 30)       onShortPress();
      }
    }
  }

  // Tahan panjang dieksekusi begitu ambang tercapai, tanpa menunggu dilepas.
  if (held && !longFired &&
      (uint32_t)((nowUs - downUs) / 1000) >= LONG_PRESS_MS) {
    longFired = true;
    onLongPress();
  }
}

// Serial USB: 's' = sentuh pendek, 'l' = tahan (tes tanpa tombol).
// Perintah dari bridge PC lewat kabel USB (tanpa WiFi):
//   N<pengirim>|<pesan>\n             notifikasi WhatsApp
//   T<epoch UTC>\n                    jam dari PC
//   W<temp>|<rh>|<feels>|<wind>|<code>\n  cuaca dari PC
//   G<lat>|<lon>\n                    lokasi cuaca dari PC
//   M<0..4>\n                         ganti mood (0 Senang ... 4 Lapar)
//   B<level>|<0/1>\n                 baterai iPhone (%) + status mengisi
//   K<token>\n                       token bot Telegram (disimpan di NVS)
//   P{"p":1,"t":"judul","a":"artis","pr":1234,"du":234000}\n
//                                    lagu Spotify dari PC (tanpa WiFi)
static void handleSerialLine(const char* line) {
  char kind = line[0];
  const char* p = line + 1;

  if (kind == 'N' || kind == 'n') {
    char from[sizeof(inbox[0].from)], text[sizeof(inbox[0].text)];
    const char* bar = strchr(p, '|');
    if (bar) {
      size_t nf = (size_t)(bar - p);
      if (nf >= sizeof(from)) nf = sizeof(from) - 1;
      memcpy(from, p, nf);
      from[nf] = 0;
      snprintf(text, sizeof(text), "%s", bar + 1);
    } else {
      snprintf(from, sizeof(from), "%s", p);
      text[0] = 0;
    }
    addNotification("WA", from, text);
    return;
  }

  if (kind == 'T' || kind == 't') {
    long long epoch = atoll(p);
    if (epoch > 1700000000LL) {
      struct timeval tv = { (time_t)epoch, 0 };
      settimeofday(&tv, nullptr);
      tzset();
      clockSrc = CLOCK_PC;
      Serial.println("[jam] diset dari PC (serial)");
    }
    return;
  }

  if (kind == 'M' || kind == 'm') {
    int v = atoi(p);
    if (v >= 0 && v < (int)Mood::Count) {
      setMood((Mood)v);
      react = React::None;
      goFace();
    }
    return;
  }

  if (kind == 'B' || kind == 'b') {
    int lvl = atoi(p);
    const char* bar = strchr(p, '|');
    const char* c = bar ? bar + 1 : "";
    bool chg = atoi(c) > 0 || *c == 't' || *c == 'T' || *c == 'y' || *c == 'Y';
    setPhoneBattery(lvl, chg);
    return;
  }

  if (kind == 'K' || kind == 'k') {
    setTelegramToken(p);
    return;
  }

  // X<dbm> : ubah daya pancar radio untuk uji jangkauan/beacon.
  // Contoh: X19.5 (maks 20 dBm, min 2 dBm).
  if (kind == 'X' || kind == 'x') {
    float dbm = atof(p);
    if (dbm < 2.f)  dbm = 2.f;
    if (dbm > 20.f) dbm = 20.f;
    esp_err_t e = esp_wifi_set_max_tx_power((int8_t)(dbm * 4.f));
    int8_t got = 0;
    esp_wifi_get_max_tx_power(&got);
    Serial.printf("[rf] tx=%.2f dBm err=%s baca=%.2f dBm\n",
                  dbm, esp_err_to_name(e), got / 4.0f);
    return;
  }

  // Z<client_id>|<refresh_token>[|<secret>] : isi kredensial Spotify lewat
  // kabel (tanpa web/WiFi). Nilai tidak pernah dicetak balik.
  if (kind == 'Z' || kind == 'z') {
    char cid[96] = "", rt[320] = "", sec[128] = "";
    const char* q = p;
    char* dst[3] = { cid, rt, sec };
    size_t cap[3] = { sizeof(cid), sizeof(rt), sizeof(sec) };
    for (int i = 0; i < 3 && q; ++i) {
      const char* bar = strchr(q, '|');
      size_t len = bar ? (size_t)(bar - q) : strlen(q);
      if (len >= cap[i]) len = cap[i] - 1;
      memcpy(dst[i], q, len);
      dst[i][len] = 0;
      q = bar ? bar + 1 : nullptr;
    }
    if (strlen(cid) > 10 && strlen(rt) > 20) {
      setSpotifyCredentials(cid, sec, rt);
      Serial.println("[sp] kredensial dari kabel disimpan");
    } else {
      Serial.println("[sp] format: Z<client_id>|<refresh_token>");
    }
    return;
  }

  // Q : jeda/aktifkan lagi percobaan WiFi rumah. Saat dijeda, radio hanya
  // melayani hotspot -> kalau hotspot jadi terlihat, penyebabnya rebutan radio.
  if (kind == 'Q' || kind == 'q') {
    staPaused = !staPaused;
    if (staPaused) {
      WiFi.disconnect(false);   // putuskan link, mode AP+STA tetap (AP-only tidak memancar di board ini)
      Serial.println("[wifi] STA dijeda, radio khusus hotspot (kirim Q lagi untuk aktif)");
    } else {
      Serial.println("[wifi] STA aktif lagi");
    }
    return;
  }

  // Y / Y0 : uji blokir MAC di router. Y = pakai MAC alternatif, Y0 = MAC asli.
  if (kind == 'Y' || kind == 'y') {
    uint8_t mac[6];
    bool asli = (p && p[0] == '0');
    if (asli) {
      memcpy(mac, staMacAsli, 6);
    } else {
      mac[0] = 0x02; mac[1] = 0x4D; mac[2] = 0x4F;
      mac[3] = 0x43; mac[4] = 0x48; mac[5] = 0x49;   // "02:MOCHI"
    }
    staPaused = false;
    // esp_wifi_set_mac menolak kalau mode tidak memuat STA (mis. setelah
    // disconnect(true) yang menyisakan AP-only). Pastikan AP+STA dulu.
    WiFi.mode(AP_ONLY ? WIFI_AP : WIFI_AP_STA);
    WiFi.disconnect(false);
    delay(300);
    esp_err_t e = esp_wifi_set_mac(WIFI_IF_STA, mac);
    Serial.printf("[mac] %s %02X:%02X:%02X:%02X:%02X:%02X set=%s\n",
                  asli ? "kembali ke MAC asli" : "MAC uji",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                  esp_err_to_name(e));
    delay(200);
    WiFi.begin(staSsid, staPass);
    return;
  }

  // P{json} : lagu Spotify dikirim PC lewat kabel. Dipakai saat ESP tidak
  // punya internet (mis. board hanya USB). Format JSON supaya judul/artis
  // boleh mengandung karakter apa pun.
  if (kind == 'P' || kind == 'p') {
    JsonDocument doc;
    if (deserializeJson(doc, p)) {
      Serial.println("[sp] json usb salah");
      return;
    }
    sanitize(spTitle,  sizeof(spTitle),  doc["t"]  | "");
    sanitize(spArtist, sizeof(spArtist), doc["a"]  | "");
    uint32_t key = spTitle[0] ? spTrackHash() : 0;
    if (key != spKey) {
      spKey = key;
      resetTrackExtras();
    }
    const char* err = doc["e"] | "";
    spPlaying  = doc["p"] | false;
    spProgress = doc["pr"] | 0UL;
    spDuration = doc["du"] | 0UL;
    spHaveTrack = spTitle[0] != 0;
    spUpdated  = millis();
    spFromUsb  = true;
    spUsbAt    = millis();
    snprintf(spErrorUsb, sizeof(spErrorUsb), "%s", (err && *err) ? err : "-");
    spError    = spErrorUsb;
    Serial.printf("[sp] usb: %s - %s (%s)\n",
                  spTitle[0] ? spTitle : "(kosong)",
                  spArtist[0] ? spArtist : "-",
                  spPlaying ? "play" : "pause");
    return;
  }

  // V / V<n> : pindah layar dari web lewat kabel. V saja = layar berikutnya.
  if (kind == 'V' || kind == 'v') {
    if (p[0] >= '0' && p[0] <= '9') {
      int v = atoi(p);
      if (v >= 0 && v <= (int)SCR_BATT) screen = (Screen)v;
    } else {
      screen = (Screen)(((int)screen + 1) % (SCR_BATT + 1));
    }
    if (screen == SCR_MSG) markAllRead();
    screenSince = millis();
    Serial.printf("[ui] layar=%s\n", SCREEN_NAME[screen]);
    return;
  }

  // F : kasih makan lewat kabel (sama dengan tombol /feed di web asli).
  if (kind == 'F' || kind == 'f') {
    screen = SCR_EAT;
    screenSince = millis();
    markFed();
    Serial.println("[ui] makan");
    return;
  }

  // C : hapus semua notifikasi.
  if (kind == 'C' || kind == 'c') {
    clearInbox();
    Serial.println("[ui] notif dihapus");
    return;
  }

  if (kind == 'R' || kind == 'r') {
    Serial.println("[sys] restart dari serial");    delay(150);
    ESP.restart();
  }

  if (kind == 'W' || kind == 'w') {
    // Diagnosa WiFi aman (tanpa password): W? status, WC hapus kredensial NVS.
    if (p[0] == '?') {
      bool hasNvs = prefs.isKey("wssid");
      Serial.printf("[wifi] ssid=\"%s\" pass_len=%u src=%s sta=%d reason=%u ch=%u scanch=%u ip=%s rssi=%d\n",
                    staSsid, (unsigned)strlen(staPass),
                    hasNvs ? "nvs" : "config",
                    (int)WiFi.status(), (unsigned)lastWifiReason,
                    (unsigned)WiFi.channel(), (unsigned)wifiChannel,
                    WiFi.localIP().toString().c_str(), WiFi.RSSI());
      return;
    }
    if (p[0] == 'C' || p[0] == 'c') {
      prefs.remove("wssid");
      prefs.remove("wpass");
      snprintf(staSsid, sizeof(staSsid), "%s", WIFI_SSID);
      snprintf(staPass, sizeof(staPass), "%s", WIFI_PASS);
      staPaused = false;
      WiFi.disconnect(false);
      delay(150);
      terapkanIp();
      WiFi.begin(staSsid, staPass);
      Serial.println("[wifi] kredensial NVS dihapus, kembali ke config.h dan reconnect");
      return;
    }
    char fld[5][32] = {{0}};
    uint8_t n = 0;
    const char* q = p;
    while (n < 5) {
      const char* bar = strchr(q, '|');
      size_t len = bar ? (size_t)(bar - q) : strlen(q);
      if (len >= sizeof(fld[n])) len = sizeof(fld[n]) - 1;
      memcpy(fld[n], q, len);
      fld[n][len] = 0;
      n++;
      if (!bar) break;
      q = bar + 1;
    }
    if (n >= 5) {
      float t = atof(fld[0]), rh = atof(fld[1]);
      float feels = atof(fld[2]), wind = atof(fld[3]);
      int code = atoi(fld[4]);
      if (isfinite(t) && !isnan(t)) {
        wx.temp    = t;
        wx.rh      = rh;
        wx.feels   = isnan(feels) ? t : feels;
        wx.wind    = wind;
        wx.code    = code;
        wx.updated = millis();
        wx.valid   = true;
        wxFromSerial = true;
        Serial.printf("[cuaca] dari PC: %.1fC %d%% %s\n",
                      wx.temp, (int)wx.rh, wxText(wx.code));
      }
    }
    return;
  }

  if (kind == 'G' || kind == 'g') {
    const char* bar = strchr(p, '|');
    if (bar) {
      char s[32];
      size_t len = (size_t)(bar - p);
      if (len >= sizeof(s)) len = sizeof(s) - 1;
      memcpy(s, p, len);
      s[len] = 0;
      float la = atof(s);
      snprintf(s, sizeof(s), "%s", bar + 1);
      float lo = atof(s);
      if (isfinite(la) && isfinite(lo) && la >= -90.f && la <= 90.f &&
          lo >= -180.f && lo <= 180.f) {
        wxFromSerial = true;
        if (wxLocSet && wxLocPhone) {
          // HP sedang mengirim koordinat asli: jangan ditimpa lokasi IP dari PC.
          Serial.println("[cuaca] lokasi HP aktif, G dari PC diabaikan");
        } else {
          saveWxLocation(la, lo);
          Serial.printf("[cuaca] lokasi dari PC: %.4f,%.4f\n", la, lo);
        }
      }
    }
    return;
  }
}

static void updateSerialInput() {
  // Bridge bisa mengirim N<pengirim>|<pesan> sampai ~180 karakter dan
  // P{json} dengan judul/artis + URL cover (~300 karakter).
  static char   line[448];
  static uint16_t n = 0;

  while (Serial.available()) {
    char c = (char)Serial.read();

    // tombol tes via Serial Monitor (karakter tunggal, tanpa newline)
    if (n == 0 && (c == 's' || c == 'S')) { onShortPress(); continue; }
    if (n == 0 && (c == 'l' || c == 'L')) { onLongPress(); continue; }

    if (c == '\n' || c == '\r') {
      if (n) {
        line[n] = 0;
        handleSerialLine(line);
        n = 0;
      }
      continue;
    }
    if (n < sizeof(line) - 1) line[n++] = c;
    else n = 0;                       // baris terlalu panjang -> buang
  }
}

// ------------------------------------------------------------ web server
static const char PAGE_HTML[] PROGMEM = R"HTML(
<!doctype html><meta name=viewport content="width=device-width,initial-scale=1">
<title>mochi dasai</title>
<style>
body{font-family:system-ui,sans-serif;background:#121212;color:#eee;margin:0;padding:20px;max-width:420px}
h3{margin:20px 0 8px}
h3:first-child{margin-top:0}
h3 span{color:#3ddc97;font-weight:400}
input,select,button{font:inherit;width:100%;box-sizing:border-box;margin:6px 0;padding:10px;
  border-radius:10px;border:1px solid #333;background:#1c1c1c;color:#eee}
button{background:#3ddc97;color:#0b0b0b;border:0;font-weight:700}
button.alt{background:#1c1c1c;color:#eee;border:1px solid #3a3a3a;font-weight:600}
a{color:#3ddc97}
</style>
<img src="/mochi.gif?v=5" alt="animasi mochi dasai" width=256
     style="image-rendering:pixelated;display:block;margin:0 auto 6px;border-radius:12px">
<p style="text-align:center;font-size:12px;color:#888;margin:0 0 12px">
  animasi mochi &middot; happy.gif &middot; <a href="/mochi.gif">buka GIF</a>
</p>
<h3>akses web <span id=webIp>-</span></h3>
<p style="font-size:12px;color:#888;margin:0 0 6px">
  WiFi rumah INDRA: <a id=lanLink href="http://192.168.1.50/">http://192.168.1.50/</a>
  &middot; mDNS: <a href="http://mochi-01.local/">mochi-01.local</a><br>
  Tanpa WiFi rumah, sambung HP ke hotspot <b>mochi-dasai</b> lalu buka
  <a href="http://192.168.4.1/">192.168.4.1</a>.
</p>
<p style="font-size:12px;margin:0 0 6px">
  WiFi rumah bisa diganti tanpa kabel USB: <a href="/wifi">atur WiFi</a>.
</p>
<h3>layar <span id=now>-</span></h3>
<button id=next>Layar berikutnya</button>
<button class=alt id=refresh>Refresh cuaca + jam</button>
<button class=alt id=clear>Hapus semua notif</button>
<h3>menu OLED dari HP <span id=menuNow>-</span></h3>
<p style="font-size:12px;color:#888;margin:0 0 6px">
  Sama seperti tombol <b>tahan</b> di mochi. Menu otomatis tutup setelah
  12 detik tanpa input. Buka dulu, lalu sorot &amp; pilih — atau langsung tekan
  salah satu item di bawah.
</p>
<button onclick="menuCmd('open=1')">Buka menu di OLED</button>
<button class=alt onclick="menuCmd('prev=1')">▲ Sebelumnya</button>
<button class=alt onclick="menuCmd('next=1')">▼ Berikutnya</button>
<button class=alt onclick="menuCmd('select=1')">Pilih yang tersorot</button>
<button class=alt onclick="menuCmd('pick=0')">Jam</button>
<button class=alt onclick="menuCmd('pick=1')">Cuaca</button>
<button class=alt onclick="menuCmd('pick=2')">Navigasi</button>
<button class=alt onclick="menuCmd('pick=3')">Notif</button>
<button class=alt onclick="menuCmd('pick=4')">Spotify</button>
<button class=alt onclick="menuCmd('pick=5')">Lirik lagu</button>
<button class=alt onclick="menuCmd('pick=6')">Ubah mood</button>
<button class=alt onclick="menuCmd('pick=7')">Kasih makan</button>
<button class=alt onclick="menuCmd('pick=8')">Tutup menu</button>
<h3>jam <span id=jamNow>-</span></h3>
<p style="font-size:12px;color:#888;margin:0 0 6px">
  Tanpa WiFi rumah, sambung HP ke hotspot <b>mochi-dasai</b> lalu buka
  <b>192.168.4.1</b>. Halaman ini otomatis mengirim jam HP tiap menit
  (tidak perlu internet). Tombol di bawah untuk set sekarang.
</p>
<button class=alt onclick="syncClock().then(clockUpd)">Set jam dari HP sekarang</button>
<h3>mochi <span id=moodNow>-</span></h3>
<button class=alt onclick="fetch('/mood?set=senang').then(upd)">Senang</button>
<button class=alt onclick="fetch('/mood?set=sedih').then(upd)">Sedih</button>
<button class=alt onclick="fetch('/mood?set=marah').then(upd)">Marah</button>
<button class=alt onclick="fetch('/mood?set=ngantuk').then(upd)">Ngantuk</button>
<button class=alt onclick="fetch('/mood?set=lapar').then(upd)">Lapar</button>
<button id=feed>Kasih makan</button>
<h3>kirim notifikasi <span id=notifNow>-</span></h3>
<form onsubmit="event.preventDefault();
  fetch('/notify?from='+encodeURIComponent(f.value)+'&text='+encodeURIComponent(t.value))
  .then(r=>r.json()).then(d=>{if(d.ok){t.value='';upd()}})">
  <input id=f value="Tes">
  <input id=t value="Halo dari browser">
  <button>Kirim</button>
</form>
<p id=lastNotif style="font-size:13px;color:#3ddc97;margin:4px 0 8px">-</p>
<h3>monitor HP <span id=battNow>-</span></h3>
<p style="font-size:12px;color:#888;margin:0 0 6px">
  Otomatis dari APK Mochi (Android) atau Shortcuts (iOS): baterai, status cas,
  dan jaringan. Bisa juga isi manual di sini untuk mencoba.
</p>
<form onsubmit="event.preventDefault();
  fetch('/battery?level='+encodeURIComponent(bl.value)+'&charging='+encodeURIComponent(bc.value)
    +(bn.value?'&net='+encodeURIComponent(bn.value):''))
  .then(r=>r.json()).then(()=>battUpd())">
  <input id=bl type=number min=0 max=100 value=85 placeholder="level 0-100">
  <select id=bc>
    <option value=0>tidak mengisi</option>
    <option value=1>mengisi</option>
  </select>
  <select id=bn>
    <option value="">jaringan -</option>
    <option value=wifi>wifi</option>
    <option value=data>data</option>
    <option value=off>off</option>
  </select>
  <button>Kirim status HP</button>
</form>
<h3>bot Telegram <span id=tgNow>-</span></h3>
<p style="font-size:12px;color:#888;margin:0 0 6px">
  Token dari @BotFather. Tanpa ini, notifikasi Telegram &amp; perintah
  <code>#batt</code> tidak aktif. Butuh WiFi ESP32 yang bisa internet.
</p>
<form onsubmit="event.preventDefault();
  fetch('/telegram?token='+encodeURIComponent(tg.value))
  .then(r=>r.json()).then(d=>{tg.value='';tgUpd()})">
  <input id=tg type=password placeholder="token: 123456789:AAH...">
  <button>Simpan token</button>
</form>
<button class=alt onclick="fetch('/telegram?clear=1').then(r=>r.json()).then(()=>tgUpd())">Hapus token</button>
<h3>Spotify <span id=spNow>-</span></h3>
<p style="font-size:12px;color:#888;margin:0 0 6px">
  Cara paling gampang: jalankan <code>bridge/spotify_auth.js</code> di PC.
  Script itu membuat refresh token sekaligus mengisinya ke mochi otomatis.
  Kalau mau isi manual, cukup Client ID + Refresh token di bawah. Tersimpan di
  NVS dan tidak pernah dikirim balik ke browser.
</p>
<p id=spTrack style="font-size:13px;color:#3ddc97">-</p>
<p id=spLyric style="font-size:13px;color:#ddd;font-style:italic;margin:0 0 8px"> </p>
<form onsubmit="event.preventDefault();
  fetch('/spotify?cid='+encodeURIComponent(spcid.value)+'&refresh='+encodeURIComponent(sprt.value))
  .then(r=>r.json()).then(()=>{spcid.value='';sprt.value='';upd()})">
  <input id=spcid placeholder="client ID">
  <input id=sprt type=password placeholder="refresh token">
  <button>Simpan Spotify</button>
</form>
<button class=alt onclick="fetch('/spotify?clear=1').then(r=>r.json()).then(()=>upd())">Hapus kredensial Spotify</button>
<button class=alt onclick="menuCmd('pick=4')">Tampilkan lagu di OLED</button>
<button class=alt onclick="menuCmd('pick=5')">Tampilkan lirik di OLED</button>
<h3>lokasi HP / IP</h3>
<p style="font-size:12px;color:#888;margin:0 0 6px">
  Lokasi HP dikirim ke ESP32 lewat WiFi hotspot (dipakai navigasi &amp; cuaca).
  Modul GPS tidak dipasang. Prioritas: HP &rarr; IP WiFi.
  <b>Geolocation butuh HTTPS</b> atau localhost; kalau tidak, pakai lokasi IP/manual.
</p>
<form onsubmit="event.preventDefault();
  fetch('/location?lat='+encodeURIComponent(la.value)+'&lon='+encodeURIComponent(lo.value))
  .then(r=>r.json()).then(l=>{
    $('locNow').textContent=l.lat+', '+l.lon+(l.set?'':' (default)');
    $('autoLoc').checked=false; localStorage.setItem('mochiAutoLoc','0');
    stopWatch(); $('geoErr').textContent='Lokasi manual dikunci (auto dimatikan)';
  })">
  <input id=la type=number step=0.0001 placeholder="latitude, mis -6.2000">
  <input id=lo type=number step=0.0001 placeholder="longitude, mis 106.8167">
  <button>Simpan lokasi</button>
</form>
<p style="font-size:12px">Sekarang: <b id=locNow>-</b> &middot;
  <a href="#" onclick="fetch('/location?reset=1').then(r=>r.json()).then(l=>{$('locNow').textContent=l.lat+', '+l.lon+' (default)'});return false">reset</a>
</p>
<label style="font-size:13px"><input id=autoLoc type=checkbox checked> Ikuti lokasi HP otomatis</label>
<p id=geoErr style="font-size:12px;color:#888"></p>
<p id=geoSrc style="font-size:12px;color:#888">Sumber: -</p>
<button class=alt id=geoBtn onclick="toggleLoc()">Mulai lokasi HP</button>
<button class=alt onclick="locateNow()">Kirim sekarang</button>
<h3>navigasi otomatis</h3>
<p style="font-size:12px;color:#888;margin:0 0 6px">
  Masukkan tujuan (nama tempat atau koordinat). Posisi boleh dari lokasi HP
  atau IP. Kalau server rute tidak bisa diakses, otomatis dipakai panah kompas.
</p>
<form onsubmit="event.preventDefault();
  fetch('/find?q='+encodeURIComponent(q.value)).then(r=>r.json()).then(d=>{
    if(d.ok){ la2.value=d.lat; lo2.value=d.lon; gmapsUpd(); $('routeErr').textContent='Ditemukan: '+d.name }
    else $('routeErr').textContent=d.msg || 'Tempat tidak ditemukan';
  })">
  <input id=q placeholder="cari tempat, misal: Monas Jakarta">
  <button>Cari tempat</button>
</form>
<form onsubmit="event.preventDefault();
  fetch('/goto?lat='+encodeURIComponent(la2.value)+'&lon='+encodeURIComponent(lo2.value))
  .then(r=>r.json()).then(d=>{ $('routeErr').textContent=d.msg; navUpd() })">
  <input id=la2 type=number step=0.0001 placeholder="latitude tujuan" oninput="gmapsUpd()">
  <input id=lo2 type=number step=0.0001 placeholder="longitude tujuan" oninput="gmapsUpd()">
  <button>Mulai navigasi</button>
</form>
<p><a id=gmaps target=_blank rel=noopener style="font-weight:700"
  href="https://www.google.com/maps">Buka rute di Google Maps (aplikasi HP)</a>
  &middot; <a href="/maps">peta di sini</a></p>
<button class=alt onclick="fetch('/goto?nogeo=1&lat='+encodeURIComponent(la2.value)+'&lon='+encodeURIComponent(lo2.value)).then(r=>r.json()).then(d=>{$('routeErr').textContent=d.msg;navUpd()})">Panah kompas (tanpa rute)</button>
<p id=routeInfo style="font-size:12px">-</p>
<p id=routeErr style="font-size:12px;color:#3ddc97"></p>
<button class=alt onclick="fetch('/goto?stop=1').then(r=>r.json()).then(d=>{$('routeErr').textContent=d.msg;navUpd()})">Hentikan navigasi</button>
<h3>rute manual (cadangan)</h3>
<form onsubmit="event.preventDefault();
  fetch('/nav?kind='+encodeURIComponent(k.value)+'&dist='+encodeURIComponent(d.value)+'&road='+encodeURIComponent(r.value))
  .then(()=>upd())">
  <select id=k>
    <option value=left>belok kiri</option>
    <option value=right>belok kanan</option>
    <option value=straight>lurus terus</option>
    <option value=slightleft>agak ke kiri</option>
    <option value=slightright>agak ke kanan</option>
    <option value=uturn>putar balik</option>
    <option value=roundabout>bundaran</option>
  </select>
  <input id=d type=number inputmode=numeric value=200 placeholder="jarak (meter)">
  <input id=r value="Jl. Sudirman" placeholder="nama jalan">
  <button>Kirim rute</button>
</form>
<p><a href="/maps">Peta lokasi live (Google Maps)</a> &middot; <a href="/api/status">/api/status</a></p>
<script>
const $=id=>document.getElementById(id);
function upd(){fetch('/api/status').then(r=>r.json()).then(s=>{
  $('now').textContent='- '+s.screen;
  $('moodNow').textContent='- '+s.mood;
  $('menuNow').textContent=s.menu ? '- '+s.menu : '- tutup';
  const lan=(s.ip && s.ip!=='0.0.0.0') ? s.ip : '';
  $('webIp').textContent = lan ? '- '+lan : '- hotspot 192.168.4.1';
  const a=$('lanLink');
  if(lan){ a.href='http://'+lan+'/'; a.textContent='http://'+lan+'/' }
  else { a.href='http://192.168.4.1/'; a.textContent='belum tersambung INDRA' }
  if($('notifNow')){
    $('notifNow').textContent = s.unread ? ('- '+s.unread+' belum dibaca')
      : (s.messages ? '- semua dibaca' : '-');
    $('lastNotif').textContent = s.last_text
      ? ('['+(s.last_src||'?')+'] '+(s.last_from||'?')+': '+s.last_text)
      : 'belum ada pesan';
  }
  spotUpd(s);
})}
function gmapsUpd(){
  const a=$('gmaps'); if(!a) return;
  const la=parseFloat(la2.value), lo=parseFloat(lo2.value);
  if(isFinite(la)&&isFinite(lo))
    a.href='https://www.google.com/maps/dir/?api=1&destination='+la+','+lo+'&travelmode=driving';
  else a.href='https://www.google.com/maps';
}
function menuCmd(q){fetch('/menu?'+q).then(r=>r.json()).then(()=>upd())}
function locUpd(){fetch('/api/status').then(r=>r.json()).then(s=>{
  $('locNow').textContent=Number(s.wx_lat).toFixed(4)+', '+Number(s.wx_lon).toFixed(4);
  $('geoSrc').textContent='Sumber: '+s.wx_src;
})}
function battUpd(){fetch('/battery').then(r=>r.json()).then(b=>{
  const net = b.net ? ' · '+b.net : '';
  $('battNow').textContent = b.level<0
    ? ('-' + net) : b.level+'% '+(b.charging?'(mengisi) ':'')+net;
})}
function tgUpd(){fetch('/telegram').then(r=>r.json()).then(t=>{
  $('tgNow').textContent = t.active ? 'aktif' : '-';
})}
function spotUpd(s){
  if(!$('spNow')) return;
  $('spNow').textContent = s.spotify_configured
    ? (s.spotify_playing ? 'play' : 'pause') : '-';
  $('spTrack').textContent = !s.spotify_configured ? 'belum diisi'
    : (s.spotify_title
        ? s.spotify_title+' - '+s.spotify_artist
        : (s.spotify_error && s.spotify_error!=='-' ? s.spotify_error : 'tidak ada lagu'));
  $('spLyric').textContent = s.spotify_lyric_now || '';
}
function clockUpd(){fetch('/api/status').then(r=>r.json()).then(s=>{
  const src=s.clock_src||'-';
  const label={ntp:'WiFi rumah',hp:'HP (hotspot)',pc:'kabel USB'}[src]||'belum ada';
  $('jamNow').textContent=(s.time||'-')+' WIB · '+label;
})}
function navUpd(){fetch('/api/status').then(r=>r.json()).then(s=>{
  const g=s.gps||{};
  const aktif = s.route_active || !!s.nav;
  $('routeInfo').textContent = aktif
    ? s.nav+' · sisa '+(s.nav_dist||0)+' m · '+(s.route_active?('total '+(s.route_total||0)+' m · '):'')+(g.fix?('lokasi '+(g.src||'HP')):'tanpa lokasi')
    : 'Rute tidak aktif · lokasi '+(g.fix?(g.src||'HP'):'belum ada');
  // Posisi HP dikirim ulang supaya jarak/panah terus jalan.
  if (aktif && $('autoLoc').checked && !g.fix) locateNow();
})}
let geoWatch=null, lastSend=0, lastLat=null, lastLon=null;
function geoStatus(txt,color){$('geoErr').style.color=color||'#888';$('geoErr').textContent=txt}
function kirimLokasi(lat,lon,sumber,dariHp){
  const now=Date.now();
  if(dariHp){
    if(now-lastSend<5000) return;                  // throttle: 1 kirim / 5 detik
    if(lastLat!==null){
      const dy=(lat-lastLat)*111000;
      const dx=(lon-lastLon)*111000*Math.cos(lat*Math.PI/180);
      if(dx*dx+dy*dy<25) return;                   // belum bergeser 5 meter
    }
  }
  lastSend=now; lastLat=lat; lastLon=lon;
  const url='/location?lat='+Number(lat).toFixed(5)+'&lon='+Number(lon).toFixed(5)
           +(dariHp?'&src=hp':'');
  fetch(url).then(r=>r.json()).then(l=>{
    $('locNow').textContent=Number(l.lat).toFixed(4)+', '+Number(l.lon).toFixed(4);
    $('geoSrc').textContent='Sumber: '+sumber;
    geoStatus('Tersimpan dari '+sumber,'#3ddc97');
  }).catch(()=>geoStatus('Gagal mengirim lokasi ke ESP32','#e57373'));
}
function lokasiDariIP(){
  geoStatus('Lokasi HP tidak tersedia, pakai lokasi IP...');
  fetch('https://ipwho.is/').then(r=>r.json()).then(d=>{
    if(d.success && isFinite(d.latitude) && isFinite(d.longitude))
      kirimLokasi(d.latitude,d.longitude,'IP ('+(d.city||'?')+')',false);
    else geoStatus('Lokasi IP gagal, isi manual saja','#e57373');
  }).catch(()=>geoStatus('Lokasi IP gagal (HP tanpa internet?)','#e57373'));
}
function startWatch(){
  if(!$('autoLoc').checked || geoWatch!==null) return;
  if(!navigator.geolocation){geoStatus('Browser tidak support geolocation','#e57373');lokasiDariIP();return}
  if(!window.isSecureContext){
    geoStatus('Butuh HTTPS! Buka lewat tunnel (lihat README)','#e57373');lokasiDariIP();return
  }
  geoStatus('Mencari lokasi HP...');
  geoWatch=navigator.geolocation.watchPosition(
    p=>{
      geoStatus('Lokasi HP aktif · akurasi ±'+Math.round(p.coords.accuracy||0)+' m','#3ddc97');
      kirimLokasi(p.coords.latitude,p.coords.longitude,'Lokasi HP',true);
    },
    e=>{geoStatus('Lokasi HP: '+(e.message||'gagal')+' → pakai IP','#e57373');lokasiDariIP()},
    {enableHighAccuracy:true,timeout:10000,maximumAge:3000}
  );
  $('geoBtn').textContent='Hentikan lokasi HP';
}
function stopWatch(){
  if(geoWatch!==null && navigator.geolocation) navigator.geolocation.clearWatch(geoWatch);
  geoWatch=null;
  $('geoBtn').textContent='Mulai lokasi HP';
  geoStatus('Pelacakan lokasi HP dimatikan');
}
function toggleLoc(){
  $('autoLoc').checked=!$('autoLoc').checked;
  localStorage.setItem('mochiAutoLoc',$('autoLoc').checked?'1':'0');
  if($('autoLoc').checked) startWatch(); else stopWatch();
}
function locateNow(){
  if(!$('autoLoc').checked) return;
  startWatch();
  if(Date.now()-lastSend>60000 && navigator.geolocation && window.isSecureContext){
    navigator.geolocation.getCurrentPosition(
      p=>kirimLokasi(p.coords.latitude,p.coords.longitude,'Lokasi HP',true),
      e=>lokasiDariIP(),
      {enableHighAccuracy:false,timeout:8000,maximumAge:5000}
    );
  }
}
$('autoLoc').onchange=()=>{
  localStorage.setItem('mochiAutoLoc',$('autoLoc').checked?'1':'0');
  if($('autoLoc').checked) startWatch(); else stopWatch();
};
$('next').onclick=()=>fetch('/next').then(upd);
$('refresh').onclick=()=>fetch('/refresh');
$('clear').onclick=()=>fetch('/clear').then(upd);
$('feed').onclick=()=>fetch('/feed').then(upd);
function syncClock(){return fetch('/time?epoch='+Math.floor(Date.now()/1000)).catch(()=>{})}
syncClock(); setInterval(syncClock, 60000);
document.addEventListener('visibilitychange',()=>{
  if(!document.hidden) syncClock().then(clockUpd);
});
window.addEventListener('online',()=>syncClock().then(clockUpd));
$('autoLoc').checked = localStorage.getItem('mochiAutoLoc') !== '0';
upd(); locUpd(); navUpd(); battUpd(); tgUpd(); clockUpd(); gmapsUpd();
if($('autoLoc').checked) startWatch();
setInterval(locUpd, 30000);
setInterval(navUpd, 3000);
setInterval(clockUpd, 10000);
</script>
)HTML";

// Halaman peta + navigasi. Peta memakai OpenStreetMap embed (tanpa API key,
// boleh di-iframe, tidak kena halaman consent Google yang bikin blank di
// Android). Tombol navigasi membuka aplikasi Google Maps di HP.
static const char MAP_HTML[] PROGMEM = R"HTML(
<!doctype html><meta name=viewport content="width=device-width,initial-scale=1">
<title>mochi peta</title>
<style>
body{font-family:system-ui,sans-serif;background:#121212;color:#eee;margin:0;padding:14px}
h3{margin:0 0 8px} h3 span{color:#3ddc97;font-weight:400;font-size:14px}
#info{font-size:13px;line-height:1.6;background:#1c1c1c;border:1px solid #333;
  border-radius:10px;padding:8px 10px;margin-bottom:10px}
#info b{color:#3ddc97}
iframe{width:100%;height:58vh;min-height:300px;border:0;border-radius:10px;background:#1c1c1c}
p{font-size:13px;margin:8px 0} a{color:#3ddc97}
input{font:inherit;padding:8px;border-radius:8px;border:1px solid #444;background:#1c1c1c;color:#eee;width:60%}
button,.btn{font:inherit;display:inline-block;text-decoration:none;padding:9px 12px;
  border-radius:8px;border:0;background:#3ddc97;color:#0b0b0b;font-weight:700}
.btn.alt{background:#263238;color:#3ddc97}
#err{color:#e57373}
</style>
<h3>Peta &amp; navigasi <span id=stat>-</span></h3>
<div id=info>Menunggu lokasi dari HP...</div>
<iframe id=map title="Peta lokasi" loading="lazy"></iframe>
<p>
  <a id=gnav class=btn target=_blank rel=noopener>Navigasi di Google Maps</a>
  <a id=gview class="btn alt" target=_blank rel=noopener>Lihat lokasi</a>
</p>
<form onsubmit="event.preventDefault();cariTujuan()">
  <input id=q placeholder="cari tujuan, misal: Monas Jakarta">
  <button>Cari tujuan</button>
</form>
<p id=dest>Tujuan: belum dipilih</p>
<p id=err></p>
<p style="color:#888;font-size:12px">
  Peta di atas OpenStreetMap. Tombol navigasi membuka aplikasi Google Maps
  dengan rute ke tujuan (butuh internet di HP). <a href="/">kembali ke kontrol</a>
</p>
<p><button class=alt onclick="resetTujuan()">Posisi saya</button>
  &middot; otomatis tiap 3 detik</p>
<script>
const $ = id => document.getElementById(id);
let curLL = '', curLat = null, curLon = null;
let destLL = '', destLat = null, destLon = null, destName = '';
function f(v,d){ return (typeof v === 'number' && isFinite(v)) ? v.toFixed(d) : '-'; }
function osmURL(lat,lon){
  const d=0.008;
  return 'https://www.openstreetmap.org/export/embed.html?bbox='
    + (lon-d).toFixed(6) + ',' + (lat-d).toFixed(6) + ','
    + (lon+d).toFixed(6) + ',' + (lat+d).toFixed(6)
    + '&layer=mapnik&marker=' + lat.toFixed(6) + ',' + lon.toFixed(6);
}
function gmapsUpd(){
  const dest = destLL || curLL;
  const origin = destLL && curLL ? ('&origin=' + curLL) : '';
  $('gnav').href = dest
    ? 'https://www.google.com/maps/dir/?api=1&destination=' + dest + origin + '&travelmode=driving'
    : 'https://www.google.com/maps';
  $('gview').href = dest
    ? 'https://www.google.com/maps/search/?api=1&query=' + dest
    : 'https://www.google.com/maps';
}
function drawMap(){
  const lat = destLat !== null ? destLat : curLat;
  const lon = destLon !== null ? destLon : curLon;
  if (lat === null || lon === null || !isFinite(lat) || !isFinite(lon)) return;
  const ll = lat.toFixed(6) + ',' + lon.toFixed(6);
  if ($('map').dataset.ll !== ll) {
    $('map').dataset.ll = ll;
    $('map').src = osmURL(lat, lon);
  }
}
function resetTujuan(){
  destLL=''; destLat=null; destLon=null; destName='';
  $('dest').textContent='Tujuan: belum dipilih';
  drawMap(); gmapsUpd();
  $('q').value='';
}
function cariTujuan(){
  const q = $('q').value.trim();
  if (!q) return;
  $('err').textContent = 'Mencari "'+q+'"...';
  fetch('/find?q=' + encodeURIComponent(q)).then(r=>r.json()).then(d=>{
    if (d.ok) {
      destLat = d.lat; destLon = d.lon;
      destLL = d.lat + ',' + d.lon;
      destName = d.name || q;
      $('dest').textContent = 'Tujuan: ' + destName;
      $('err').textContent = '';
      drawMap(); gmapsUpd();
    } else {
      $('err').textContent = d.msg || 'Tempat tidak ditemukan';
    }
  }).catch(()=>{ $('err').textContent = 'Gagal mencari (ESP32 tidak merespons)'; });
}
function upd(){
  fetch('/api/status').then(r => r.json()).then(s => {
    const g = s.gps || {};
    const fix = !!g.fix;
    if (fix) { curLat = g.lat; curLon = g.lon; curLL = g.lat + ',' + g.lon; }
    else if (typeof s.wx_lat === 'number') {
      curLat = s.wx_lat; curLon = s.wx_lon;
      curLL = s.wx_lat + ',' + s.wx_lon;
    }
    $('stat').textContent = '- ' + (fix ? ('lokasi '+(g.src||'HP')) : 'lokasi perkiraan (IP)');
    $('info').innerHTML =
      'Posisi: <b>' + (curLat!==null ? f(curLat,6) + ', ' + f(curLon,6) : 'belum tersedia') + '</b><br>' +
      'Sumber: <b>' + (g.src||s.wx_src||'-') + '</b> &middot; WiFi: <b>' + (s.rssi||0) + ' dBm</b><br>' +
      'Cari tujuan di bawah, lalu tekan tombol navigasi Google Maps.';
    if (!destLL && destLat === null) drawMap();
    gmapsUpd();
  }).catch(() => { $('stat').textContent = '- ESP32 offline'; });
}
upd(); setInterval(upd, 3000);
</script>
)HTML";

// ------------------------------------------------------------ navigasi otomatis
static String urlEncode(const String& s) {
  static const char* HEXCH = "0123456789ABCDEF";
  String out;
  for (unsigned i = 0; i < s.length(); ++i) {
    unsigned char c = (unsigned char)s[i];
    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
        (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~')
      out += (char)c;
    else if (c == ' ') out += '+';
    else { out += '%'; out += HEXCH[c >> 4]; out += HEXCH[c & 15]; }
  }
  return out;
}

// Cari nama tempat. Nominatim paling akurat untuk nama tempat/POI, tetapi
// TLS-nya kadang gagal di board ini. Open-Meteo geocoding dipakai sebagai
// cadangan lewat HTTP biasa (tanpa TLS) supaya pencarian tetap jalan.
// true -> lat/lon/name terisi. false -> msg siap ditampilkan di web.
static bool geocodePlace(const String& q, double& la, double& lo,
                         String& name, String& msg) {
  if (WiFi.status() != WL_CONNECTED) {
    msg = "WiFi mati - sambungkan ESP32 ke WiFi rumah";
    return false;
  }

  // 1 = sukses, 0 = tidak ada hasil, -1/-2 = gagal, >0 = kode HTTP
  auto fetchNominatim = [&](const String& query)->int {
    WiFiClientSecure tls;
    tls.setInsecure();
    HTTPClient http;
    http.setConnectTimeout(5000);
    http.setTimeout(9000);
    http.setUserAgent("mochi-dasai/1.0 (ESP32)");
    String url = "https://nominatim.openstreetmap.org/search?q=" +
                 urlEncode(query) + "&format=jsonv2&limit=1&accept-language=id";
    if (!http.begin(tls, url)) return -1;
    int code = http.GET();
    if (code != HTTP_CODE_OK) { http.end(); return code; }
    String payload = http.getString();
    http.end();
    JsonDocument doc;
    if (deserializeJson(doc, payload)) return -2;
    JsonArray arr = doc.as<JsonArray>();
    if (arr.size() == 0) return 0;
    la   = atof(arr[0]["lat"] | "0");
    lo   = atof(arr[0]["lon"] | "0");
    name = arr[0]["display_name"] | "";
    return 1;
  };

  // Cadangan tanpa TLS: geocoding Open-Meteo (host yang sama dengan cuaca).
  auto fetchOpenMeteo = [&](const String& query)->int {
    HTTPClient http;                       // klien HTTP internal (plain)
    http.setConnectTimeout(5000);
    http.setTimeout(8000);
    http.setUserAgent("mochi-dasai/1.0 (ESP32)");
    String url = "http://geocoding-api.open-meteo.com/v1/search?name=" +
                 urlEncode(query) + "&count=1&language=id&format=json&countryCode=ID";
    if (!http.begin(url)) return -1;
    int code = http.GET();
    if (code != HTTP_CODE_OK) { http.end(); return code; }
    String payload = http.getString();
    http.end();
    JsonDocument doc;
    if (deserializeJson(doc, payload)) return -2;
    JsonArray arr = doc["results"].as<JsonArray>();
    if (arr.size() == 0) return 0;
    la = arr[0]["latitude"] | 0.0;
    lo = arr[0]["longitude"] | 0.0;
    String nm = String((const char*)(arr[0]["name"] | ""));
    const char* a1 = arr[0]["admin1"] | "";
    const char* c  = arr[0]["country"] | "";
    if (a1 && *a1) { nm += ", "; nm += a1; }
    if (c  && *c ) { nm += ", "; nm += c;  }
    name = nm;
    return 1;
  };

  int r = fetchNominatim(q);
  if (r < 0) { delay(400); r = fetchNominatim(q); }   // TLS kadang putus sekali
  // Nama pendek/daerah sering miss -> ulangi dengan ", Indonesia".
  String lower = q; lower.toLowerCase();
  if (r == 0 && lower.indexOf("indonesia") < 0) {
    delay(1100);                       // Nominatim: maksimal 1 request/detik
    r = fetchNominatim(q + ", Indonesia");
  }
  if (r == 1) { msg = ""; return true; }

  int r2 = fetchOpenMeteo(q);
  Serial.printf("[geo] carik '%s': nominatim=%d openmeteo=%d\n",
                q.c_str(), r, r2);
  if (r2 == 1) { msg = ""; return true; }

  if (r == 0 && r2 == 0)
    msg = "Tempat tidak ditemukan - coba lebih spesifik, misal \"Monas Jakarta\"";
  else if (r < 0 && r2 < 0)
    msg = "Gagal hubungi server pencarian (WiFi ESP32)";
  else
    msg = "Server sibuk, coba lagi beberapa saat";
  return false;
}

static uint8_t mapManeuver(const char* type, const char* modifier) {
  if (!type) type = "";
  String m = modifier ? modifier : "";
  m.toLowerCase();
  if (strcmp(type, "arrive") == 0) return NAV_ARRIVE;
  if (m.indexOf("uturn") >= 0) return NAV_UTURN;
  if (strcmp(type, "roundabout") == 0 || strcmp(type, "rotary") == 0 ||
      m.indexOf("roundabout") >= 0) return NAV_ROUNDABOUT;
  if (m.indexOf("slight") >= 0)
    return m.indexOf("left") >= 0 ? NAV_SLIGHT_LEFT : NAV_SLIGHT_RIGHT;
  if (m.indexOf("sharp") >= 0)
    return m.indexOf("left") >= 0 ? NAV_LEFT : NAV_RIGHT;
  if (m.indexOf("left") >= 0) return NAV_LEFT;
  if (m.indexOf("right") >= 0) return NAV_RIGHT;
  return NAV_STRAIGHT;
}

// Posisi aktual: lokasi HP/web/serial -> geolokasi IP -> HOME.
// Dipakai titik awal rute DAN progres navigasi, tanpa modul GPS.
static bool currentPos(double& lat, double& lon) {
  if (wxLocSet)        { lat = wxLat;   lon = wxLon;   return true; }
  if (!isnan(wxIpLat)) { lat = wxIpLat; lon = wxIpLon; return true; }
  lat = HOME_LAT; lon = HOME_LON;
  return true;
}

// Jarak 2 titik dalam meter (haversine), menggantikan TinyGPSPlus.
static double distMeters(double la1, double lo1, double la2, double lo2) {
  const double R = 6371000.0;
  const double k = 0.017453292519943295;
  double p1 = la1 * k, p2 = la2 * k;
  double dp = (la2 - la1) * k, dl = (lo2 - lo1) * k;
  double a = sin(dp / 2) * sin(dp / 2) +
             cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  return 2.0 * R * asin(sqrt(a));
}
static double routeStartLat() { double la, lo; currentPos(la, lo); return la; }
static double routeStartLon() { double la, lo; currentPos(la, lo); return lo; }

static void applyRouteStep() {
  if (!routeActive || routeCount == 0) return;
  if (routeIdx >= routeCount) {
    nav.kind = NAV_ARRIVE;
    nav.dist = 0;
    snprintf(nav.road, sizeof(nav.road), "TIBA DI TUJUAN");
    nav.at = millis();
    nav.valid = true;
    routeActive = false;
    Serial.println("[nav] tiba di tujuan");
    return;
  }
  const RouteStep& s = routeSteps[routeIdx];
  long rem = (long)s.atM - (long)routeTravelled;
  if (rem < 0) rem = 0;
  if (rem > 60000) rem = 60000;
  nav.kind = s.kind;
  nav.dist = (uint16_t)rem;
  snprintf(nav.road, sizeof(nav.road), "%s", s.road);
  nav.at = millis();
  nav.valid = true;
}

// Coba beberapa server OSRM publik. HTTP biasa dicoba lebih dulu karena TLS
// ke host ini sering gagal di board (handshake -1); HTTPS jadi cadangan.
static bool fetchRoute(const char* host, bool secure, double slon, double slat,
                       double destLon, double destLat, String& payload) {
  WiFiClientSecure tls;
  tls.setInsecure();
  HTTPClient http;
  http.setConnectTimeout(6000);
  http.setTimeout(12000);
  http.setUserAgent("mochi-dasai/1.0");
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  char url[240];
  snprintf(url, sizeof(url),
           "%s://%s/route/v1/driving/%.6f,%.6f;%.6f,%.6f"
           "?steps=true&overview=false&geometries=geojson",
           secure ? "https" : "http", host, slon, slat, destLon, destLat);
  // HTTP biasa pakai klien internal: lebih andal daripada WiFiClient yang
  // dioper manual (dulu gagal tanpa pesan sama sekali).
  bool begun = secure ? http.begin(tls, url) : http.begin(url);
  if (!begun) {
    Serial.printf("[nav] %s://%s -> begin gagal\n",
                  secure ? "https" : "http", host);
    return false;
  }

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[nav] %s://%s -> HTTP %d\n",
                  secure ? "https" : "http", host, code);
    http.end();
    return false;
  }
  payload = http.getString();
  Serial.printf("[nav] %s://%s -> 200 (%u byte)\n",
                secure ? "https" : "http", host, (unsigned)payload.length());
  http.end();
  return payload.length() > 0;
}

// Arah kompas (derajat, 0=Utara) dari posisi sekarang ke tujuan.
static double bearingDeg(double la1, double lo1, double la2, double lo2) {
  const float kRad = 0.0174532925f;
  double p1 = la1 * kRad, p2 = la2 * kRad;
  double dl = (lo2 - lo1) * kRad;
  double y = sin(dl) * cos(p2);
  double x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
  double d = atan2(y, x) / kRad;
  if (d < 0) d += 360.0;
  return d;
}

// Cadangan tanpa OSRM: panah kompas langsung ke tujuan. Tetap jalan walau
// server rute tidak bisa diakses, asal posisi didapat dari HP/web/IP.
static bool startBearingMode(char* msg, size_t msgLen) {
  if (isnan(navDestLat) || isnan(navDestLon)) {
    snprintf(msg, msgLen, "Tujuan belum diisi");
    return false;
  }
  double la, lo;
  currentPos(la, lo);
  double dist = distMeters(la, lo, navDestLat, navDestLon);
  double brg  = bearingDeg(la, lo, navDestLat, navDestLon);
  uint8_t dir = (uint8_t)(fmod(brg + 22.5, 360.0) / 45.0) % 8;

  routeActive = false;
  routeCount  = 0;
  nav.kind    = (uint8_t)(NAV_N + dir);
  nav.dist    = (uint16_t)(dist > 60000 ? 60000 : dist);
  snprintf(nav.road, sizeof(nav.road), "ARAH %03d", (int)brg);
  nav.at      = millis();
  nav.valid   = true;
  screen      = SCR_NAV;

  snprintf(msg, msgLen, "Panah ke tujuan: %.0f m, arah %03d", dist, (int)brg);
  Serial.printf("[nav] %s\n", msg);
  return true;
}

// Ambil rute dari posisi sekarang ke tujuan, lalu simpan petunjuk belokannya.
static bool startRoute(double destLat, double destLon, char* msg, size_t msgLen) {
  if (WiFi.status() != WL_CONNECTED) {
    snprintf(msg, msgLen, "WiFi belum tersambung");
    return false;
  }
  double slat = routeStartLat(), slon = routeStartLon();

  struct RouteHost { const char* host; bool secure; };
  static const RouteHost kRouteHosts[] = {
    {"routing.openstreetmap.de/routed-car", false},
    {"router.project-osrm.org",             false},
    {"routing.openstreetmap.de/routed-car", true },
    {"router.project-osrm.org",             true }
  };
  String payload;
  bool got = false;
  for (unsigned i = 0; i < sizeof(kRouteHosts) / sizeof(kRouteHosts[0]); ++i) {
    if (fetchRoute(kRouteHosts[i].host, kRouteHosts[i].secure,
                   slon, slat, destLon, destLat, payload)) {
      got = true;
      break;
    }
  }
  if (!got) {
    snprintf(msg, msgLen, "Server rute tidak bisa diakses");
    return false;
  }

  // Filter supaya ArduinoJson tidak menyimpan intersections & geometry.
  JsonDocument filter;
  filter["code"] = true;
  filter["routes"][0]["legs"][0]["steps"][0]["maneuver"]["type"] = true;
  filter["routes"][0]["legs"][0]["steps"][0]["maneuver"]["modifier"] = true;
  filter["routes"][0]["legs"][0]["steps"][0]["name"] = true;
  filter["routes"][0]["legs"][0]["steps"][0]["distance"] = true;

  JsonDocument doc;
  DeserializationError err = deserializeJson(
      doc, payload, DeserializationOption::Filter(filter));
  if (err) {
    snprintf(msg, msgLen, "JSON rute error");
    return false;
  }
  JsonArray steps = doc["routes"][0]["legs"][0]["steps"];
  if (steps.size() < 2) {
    snprintf(msg, msgLen, "Rute tidak ditemukan");
    return false;
  }

  routeCount = 0;
  uint32_t cum = 0;
  for (size_t i = 0; i + 1 < steps.size() && routeCount < 24; ++i) {
    JsonObject st = steps[i];
    cum += (uint32_t)(st["distance"] | 0.0);
    JsonObject mv = steps[i + 1]["maneuver"];
    const char* type = mv["type"] | "";
    const char* mod  = mv["modifier"] | "";
    const char* name = st["name"] | "";
    if (!name || !*name) name = steps[i + 1]["name"] | "";

    RouteStep& r = routeSteps[routeCount++];
    r.kind = mapManeuver(type, mod);
    r.atM  = cum;
    snprintf(r.road, sizeof(r.road), "%s", name ? name : "");
  }
  if (routeCount == 0) {
    snprintf(msg, msgLen, "Rute kosong");
    return false;
  }

  routeIdx = 0;
  routeTravelled = 0;
  routeTotal = cum;
  routeLastLat = slat;
  routeLastLon = slon;
  routeActive = true;
  screen = SCR_NAV;
  applyRouteStep();

  snprintf(msg, msgLen, "Rute aktif: %d belokan, %u m",
           (int)routeCount, (unsigned)routeTotal);
  Serial.printf("[nav] %s (dari %.5f,%.5f)\n", msg, slat, slon);
  return true;
}

// Maju ke petunjuk berikutnya mengikuti jarak yang benar-benar ditempuh.
// Posisi boleh dari HP/web atau IP -- navigasi jalan tanpa modul GPS.
static void navTask() {
  // Mode kompas: arah & jarak ikut posisi terbaru walau tanpa rute OSRM.
  if (!routeActive && nav.valid && nav.kind >= NAV_N && nav.kind <= NAV_NW) {
    if (isnan(navDestLat) || isnan(navDestLon)) return;
    static uint32_t lastCmp = 0;
    if (millis() - lastCmp > 1000) {
      lastCmp = millis();
      double la, lo;
      currentPos(la, lo);
      double dist = distMeters(la, lo, navDestLat, navDestLon);
      double brg  = bearingDeg(la, lo, navDestLat, navDestLon);
      uint8_t dir = (uint8_t)(fmod(brg + 22.5, 360.0) / 45.0) % 8;
      nav.kind = (uint8_t)(NAV_N + dir);
      nav.dist = (uint16_t)(dist > 60000 ? 60000 : dist);
      snprintf(nav.road, sizeof(nav.road), "ARAH %03d", (int)brg);
      nav.at = millis();                    // heartbeat supaya tidak kedaluwarsa
    }
    return;
  }
  if (!routeActive || routeCount == 0) return;
  double lat, lon;
  currentPos(lat, lon);
  double d = distMeters(routeLastLat, routeLastLon, lat, lon);
  if (d >= 0 && d < 500.0) {
    routeTravelled += (uint32_t)d;
    routeLastLat = lat;
    routeLastLon = lon;
  } else if (d >= 500.0) {
    routeLastLat = lat;                 // lonjakan sinyal: reset acuan
    routeLastLon = lon;
  }

  static uint8_t  shownIdx = 255;
  static uint32_t lastUpd  = 0;
  while (routeIdx < routeCount && routeTravelled >= routeSteps[routeIdx].atM)
    ++routeIdx;

  if (routeIdx != shownIdx || millis() - lastUpd > 1000) {
    shownIdx = routeIdx;
    lastUpd  = millis();
    applyRouteStep();
  }
}

// ------------------------------------------------------------ Chronos BLE
#if HAS_CHRONOS
static ChronosESP32 watch(CHRONOS_NAME);
static bool chronosReady = false;
static bool chronosConnected = false;
static uint32_t chronosLastSeen = 0;
static char chronosAddr[20] = "";

static uint8_t chronosGuessKind(const char* s) {
  if (!s || !*s) return NAV_STRAIGHT;
  String t = String(s); t.toLowerCase();
  if (t.indexOf("uturn") >= 0 || t.indexOf("u-turn") >= 0 || t.indexOf("putar balik") >= 0) return NAV_UTURN;
  if (t.indexOf("roundabout") >= 0 || t.indexOf("bundaran") >= 0 || t.indexOf("rotary") >= 0) return NAV_ROUNDABOUT;
  if (t.indexOf("arriv") >= 0 || t.indexOf("destination") >= 0 || t.indexOf("tiba") >= 0) return NAV_ARRIVE;
  if (t.indexOf("slight right") >= 0 || t.indexOf("keep right") >= 0) return NAV_SLIGHT_RIGHT;
  if (t.indexOf("slight left") >= 0 || t.indexOf("keep left") >= 0) return NAV_SLIGHT_LEFT;
  if (t.indexOf("sharp right") >= 0 || t.indexOf("turn right") >= 0 || t.indexOf("right") >= 0 || t.indexOf("kanan") >= 0) return NAV_RIGHT;
  if (t.indexOf("sharp left") >= 0 || t.indexOf("turn left") >= 0 || t.indexOf("left") >= 0 || t.indexOf("kiri") >= 0) return NAV_LEFT;
  return NAV_STRAIGHT;
}

static void chronosApplyNav() {
  Navigation n = watch.getNavigation();
  if (!n.active) {
    chronosNavTitle[0] = 0; chronosNavEta[0] = 0; chronosNavSpeed[0] = 0;
    if (!routeActive && nav.valid) {
      nav.valid = false;
    }
    return;
  }
  nav.valid = true;
  nav.at = millis();
  nav.kind = chronosGuessKind(n.directions.length() ? n.directions.c_str() : n.title.c_str());
  float dist = 0;
  char unit[8] = {0};
  if (sscanf(n.distance.c_str(), "%f %7s", &dist, unit) >= 1) {
    String u = String(unit); u.toLowerCase();
    if (u.startsWith("km")) nav.dist = (uint16_t)constrain((int)(dist * 1000.0f), 0, 65535);
    else nav.dist = (uint16_t)constrain((int)dist, 0, 65535);
  }
  const char* road = n.title.length() ? n.title.c_str()
                   : (n.directions.length() ? n.directions.c_str() : "");
  sanitize(nav.road, sizeof(nav.road), road);
  sanitize(chronosNavTitle, sizeof(chronosNavTitle), n.title.c_str());
  sanitize(chronosNavEta, sizeof(chronosNavEta), n.eta.c_str());
  sanitize(chronosNavSpeed, sizeof(chronosNavSpeed), n.speed.c_str());
  if (screen != SCR_EAT && screen != SCR_MOOD && screen != SCR_MENU) screen = SCR_NAV;
}

static void onChronosConnection(bool state) {
  chronosConnected = state;
  if (state) {
    chronosLastSeen = millis();
    String addr = watch.getAddress();
    sanitize(chronosAddr, sizeof(chronosAddr), addr.c_str());
    Serial.printf("[ble] Chronos tersambung (%s)\n", chronosAddr);
  } else {
    Serial.println("[ble] Chronos terputus");
  }
}

static void onChronosNotification(Notification n) {
  chronosLastSeen = millis();
  const char* app = n.app.length() ? n.app.c_str() : "Chronos";
  const char* from = n.title.length() ? n.title.c_str() : app;
  const char* msg = n.message.length() ? n.message.c_str() : "(kosong)";
  addNotification(app, from, msg);
  Serial.printf("[ble] notif %s | %s | %s\n", app, from, msg);
}

static void onChronosRinger(String caller, bool state) {
  chronosLastSeen = millis();
  if (state) {
    char from[48]; sanitize(from, sizeof(from), caller.c_str());
    addNotification("Telpon", from[0] ? from : "Masuk", "Panggilan masuk");
  } else {
    addNotification("Telpon", "Panggilan", "Berakhir / ditolak");
  }
}

static void onChronosConfig(Config config, uint32_t a, uint32_t b) {
  chronosLastSeen = millis();
  switch (config) {
    case CF_TIME:
      if (localNow(nullptr)) {
        clockSrc = CLOCK_PHONE;
        Serial.printf("[ble] jam dari Chronos: %s\n", watch.getTimeDate().c_str());
      }
      break;
    case CF_PBAT: {
      int lvl = (int)constrain((int)b, 0, 100);
      setPhoneBattery(lvl, (a == 1) || watch.isPhoneCharging());
      break;
    }
    case CF_WEATHER:
      if (a == 2 && watch.getWeatherCount() > 0) {
        Weather w = watch.getWeatherAt(0);
        wx.temp = (float)w.temp;
        // Peta ikon Chronos -> kode WMO agar wxText() tetap benar.
        switch (w.icon) {
          case 0: wx.code = 2;  break;  // partly cloudy
          case 1: wx.code = 0;  break;  // sunny
          case 2: wx.code = 71; break;  // snow
          case 3: wx.code = 61; break;  // rain
          case 4: wx.code = 3;  break;  // cloudy
          case 5: wx.code = 95; break;  // tornado/extreme
          case 6: wx.code = 45; break;  // wind -> kabut/angin
          case 7: wx.code = 45; break;  // haze/fog
          default: wx.code = 0; break;
        }
        wx.rh = 0; // struct Chronos Weather tidak kirim humidity
        wx.valid = true;
        wx.updated = millis();
        Serial.printf("[ble] cuaca dari Chronos: %dC icon=%d\n", w.temp, w.icon);
      }
      break;
    case CF_NAV_DATA:
    case CF_NAV_ICON:
      chronosApplyNav();
      break;
    case CF_FIND:
      // Tombol "Find device" di Chronos dipakai untuk buka/tutup menu OLED.
      if (screen == SCR_MENU) goFace();
      else openMenu();
      Serial.println("[ble] Chronos: buka menu");
      break;
    case CF_CAMERA:
      Serial.printf("[ble] camera %s\n", b ? "ready" : "off");
      break;
    case CF_MUSIC:
      // a: 0=state, 1=judul, 2=artis, 3=info app. Semua perlu diterima.
      {
        MusicInfo mi = watch.getMusicInfo();
        bool changed = false;
        if (mi.title.length()) {
          sanitize(spTitle, sizeof(spTitle), mi.title.c_str());
          changed = true;
        }
        if (mi.artist.length()) sanitize(spArtist, sizeof(spArtist), mi.artist.c_str());
        spPlaying = (b == 1);
        spHaveTrack = spTitle[0] != 0;
        spFromUsb = true;        // tandai sumber eksternal (HP/Chronos)
        spUsbAt = millis();
        spUpdated = millis();
        spProgress = 0;
        spDuration = 0;
        if (changed && screen != SCR_EAT && screen != SCR_MOOD && screen != SCR_MENU) {
          screen = SCR_SPOTIFY;
        }
        Serial.printf("[ble] music %s: %s - %s\n", spPlaying ? "play" : "pause", spArtist, spTitle);
      }
      break;
    default:
      break;
  }
}

static void setupChronos() {
  if (!HAS_CHRONOS) return;
  watch.setConnectionCallback(onChronosConnection);
  watch.setNotificationCallback(onChronosNotification);
  watch.setRingerCallback(onChronosRinger);
  watch.setConfigurationCallback(onChronosConfig);
  watch.begin();
  watch.set24Hour(true);
  watch.setBattery(80, false);
  chronosReady = true;
  Serial.printf("[ble] Chronos siap, nama: %s\n", CHRONOS_NAME);
  Serial.println("[ble] Pair: Chronos app > Watch > Pair > pilih \"Mochi Dasai\"");
}

static void chronosTask() {
  if (!chronosReady) return;
  static uint32_t last = 0;
  uint32_t now = millis();
  if (now - last < 50) return;
  last = now;
  watch.loop();

  static uint32_t lastBatt = 0;
  if (now - lastBatt > 60000) {
    lastBatt = now;
    int lvl = (hwBatt >= 0) ? hwBatt : (phoneBatt >= 0 ? phoneBatt : 50);
    watch.setBattery((uint8_t)constrain(lvl, 0, 100), hwCharging);
  }
}
#endif

static void setupWeb() {
  web.on("/", HTTP_GET, []() { web.send_P(200, "text/html", PAGE_HTML); });
  web.on("/maps", HTTP_GET, []() { web.send_P(200, "text/html", MAP_HTML); });
  web.on("/map", HTTP_GET, []() { web.send_P(200, "text/html", MAP_HTML); });
  // GIF animasi mochi (sama dengan yang dipakai di OLED).
  web.on("/mochi.gif", HTTP_GET, []() {
    // Jangan cache: dulu max-age=86400 bikin HP tetap tampil GIF lama.
    web.sendHeader("Cache-Control", "no-cache, no-store, must-revalidate");
    web.sendHeader("Pragma", "no-cache");
    web.sendHeader("Expires", "0");
    web.send_P(200, "image/gif", (const char*)MOCHI_WEB_GIF, MOCHI_WEB_GIF_LEN);
  });

  // HP (iOS/Android) suka membuka halaman "login WiFi" sendiri. Semua
  // permintaan asing kita arahkan ke halaman kontrol supaya popup muncul.
  // Alamat tujuan memakai IP antarmuka yang dipakai request ini: hotspot
  // 192.168.4.1 untuk klien AP, atau IP LAN kalau dibuka dari router.
  web.onNotFound([]() {
    String host = web.client().localIP().toString();
    if (host == "0.0.0.0" || host.length() == 0) host = "192.168.4.1";
    web.sendHeader("Location", "http://" + host + "/", true);
    web.send(302, "text/plain", "");
  });

  // jam dikirim dari browser HP: /time?epoch=1700000000
  // berguna saat ESP32 tidak punya internet (mode hotspot saja)
  web.on("/time", HTTP_GET, []() {
    if (web.hasArg("epoch")) {
      unsigned long long e = strtoull(web.arg("epoch").c_str(), nullptr, 10);
      if (e > 1700000000ULL) {
        struct timeval tv;
        tv.tv_sec  = (time_t)e;
        tv.tv_usec = 0;
        settimeofday(&tv, nullptr);
        tzset();
        clockSrc = CLOCK_PHONE;
        Serial.printf("[jam] diset dari browser (HP): %llu\n", e);
      }
    }
    web.send(200, "text/plain", "ok");
  });

  // Lokasi cuaca: lokasi yang diset di sini (NVS) > HOME_LAT/LON.
  // Contoh: /location?lat=-6.2&lon=106.8   atau   /location?reset=1
  web.on("/location", HTTP_GET, []() {
    if (web.hasArg("reset")) {
      clearWxLocation();
      forceWeather = true;
      Serial.println("[cuaca] lokasi di-reset ke default");
    } else if (web.hasArg("lat") && web.hasArg("lon")) {
      float la = web.arg("lat").toFloat();
      float lo = web.arg("lon").toFloat();
      if (la >= -90.0f && la <= 90.0f && lo >= -180.0f && lo <= 180.0f) {
        bool fromPhone = web.arg("src") == "hp";
        // HP mengirim tiap beberapa detik: cukup update di RAM. Tulis NVS
        // maksimal 1x/menit supaya flash tidak cepat aus.
        static uint32_t lastPersist = 0;
        bool persist = !fromPhone || lastPersist == 0 ||
                       (int32_t)(millis() - lastPersist) >= 60000;
        saveWxLocation(la, lo, fromPhone, persist);
        if (persist) lastPersist = millis();
        // Jangan paksa fetch cuaca tiap kirim lokasi HP (HTTPS blocking).
        // weatherTask() akan ambil cuaca baru kalau posisi berubah jauh,
        // maksimal tiap 5 menit.
        if (!fromPhone) forceWeather = true;
        if (persist || !fromPhone)
          Serial.printf("[cuaca] lokasi diset: %.4f,%.4f (%s)\n", la, lo,
                        fromPhone ? "HP" : "web");
      }
    }
    char out[96];
    snprintf(out, sizeof(out), "{\"lat\":%.4f,\"lon\":%.4f,\"set\":%s}",
             wxLat, wxLon, wxLocSet ? "true" : "false");
    web.send(200, "application/json", out);
  });

  // Cari nama tempat -> koordinat (Nominatim, gratis, tanpa API key).
  web.on("/find", HTTP_GET, []() {
    if (!web.hasArg("q") || web.arg("q").length() == 0) {
      web.send(200, "application/json",
               "{\"ok\":false,\"msg\":\"Ketik nama tempat dulu\"}");
      return;
    }
    double la = 0, lo = 0;
    String name, msg;
    bool ok = geocodePlace(web.arg("q"), la, lo, name, msg);

    JsonDocument out;
    out["ok"] = ok;
    if (ok) {
      out["lat"]  = la;
      out["lon"]  = lo;
      out["name"] = name;
    } else {
      out["msg"] = msg;
    }
    String body;
    serializeJson(out, body);
    web.send(200, "application/json", body);
  });

  // Navigasi otomatis: /goto?lat=&lon=  atau  /goto?stop=1
  web.on("/goto", HTTP_GET, []() {
    if (web.hasArg("stop")) {
      routeActive = false;
      routeCount  = 0;
      nav.valid   = false;
      navDestLat  = NAN;
      navDestLon  = NAN;
      web.send(200, "application/json",
               "{\"ok\":true,\"msg\":\"Navigasi dihentikan\"}");
      return;
    }
    if (!web.hasArg("lat") || !web.hasArg("lon")) {
      web.send(200, "application/json",
               "{\"ok\":false,\"msg\":\"Isi lat & lon tujuan\"}");
      return;
    }
    double la = web.arg("lat").toDouble();
    double lo = web.arg("lon").toDouble();
    if (la < -90 || la > 90 || lo < -180 || lo > 180) {
      web.send(200, "application/json",
               "{\"ok\":false,\"msg\":\"Koordinat tidak valid\"}");
      return;
    }
    navDestLat = la;              // simpan tujuan untuk mode kompas cadangan
    navDestLon = lo;
    char msg[96];
    bool ok = false;
    if (!web.hasArg("nogeo") && WiFi.status() == WL_CONNECTED)
      ok = startRoute(la, lo, msg, sizeof(msg));
    if (!ok) {
      // Rute OSRM gagal / tanpa internet -> panah kompas langsung ke tujuan.
      ok = startBearingMode(msg, sizeof(msg));
    }

    JsonDocument out;
    out["ok"]    = ok;
    out["msg"]   = msg;
    out["steps"] = routeCount;
    out["total"] = routeTotal;
    String body;
    serializeJson(out, body);
    web.send(200, "application/json", body);
  });

  // notifikasi lewat GET: /notify?from=..&text=..
  web.on("/notify", HTTP_GET, []() {
    String from = web.arg("from");
    String text = web.arg("text");
    String src  = web.arg("src");     // mis. WA, TG, IG (dari APK Android)
    if (text.length() == 0) {
      web.send(400, "application/json", "{\"ok\":false,\"err\":\"text kosong\"}");
      return;
    }
    addNotification(src.length() ? src.c_str() : "WA", from.c_str(), text.c_str());
    web.send(200, "application/json", "{\"ok\":true}");
  });

  // notifikasi lewat POST: json {"src":"WA","from":"..","text":".."} atau form biasa
  web.on("/notify", HTTP_POST, []() {
    String from, text, src;
    if (web.hasArg("plain")) {
      String body = web.arg("plain");
      JsonDocument doc;
      if (body.length() && body[0] == '{' && !deserializeJson(doc, body)) {
        src  = String((const char*)(doc["src"] | ""));
        from = String((const char*)(doc["from"] | "WhatsApp"));
        text = String((const char*)(doc["text"] | ""));
      }
    }
    if (text.length() == 0) {
      src  = web.arg("src");
      from = web.arg("from");
      text = web.arg("text");
    }
    if (text.length() == 0) {
      web.send(400, "application/json", "{\"ok\":false,\"err\":\"text kosong\"}");
      return;
    }
    addNotification(src.length() ? src.c_str() : "WA", from.c_str(), text.c_str());
    web.send(200, "application/json", "{\"ok\":true}");
  });

  // ---- kontrol dari HP (pengganti tombol fisik) ----
  web.on("/next", HTTP_GET, []() {
    screen = (Screen)(((int)screen + 1) % (SCR_BATT + 1));
    Serial.printf("[web] layar -> %s\n", SCREEN_NAME[screen]);
    web.send(200, "application/json", "{\"ok\":true}");
  });

  // ---- menu OLED dari HP (sama seperti tombol tahan di mochi) ----
  // /menu?open=1      buka menu di item pertama
  // /menu?next=1      sorot item berikutnya
  // /menu?prev=1      sorot item sebelumnya
  // /menu?select=1    jalankan item yang sedang tersorot
  // /menu?pick=3      langsung buka + jalankan item (index atau nama)
  // /menu?close=1     tutup menu, kembali ke wajah
  web.on("/menu", HTTP_GET, []() {
    bool done = true;
    if (web.hasArg("open")) {
      openMenu();
    } else if (web.hasArg("prev")) {
      if (screen != SCR_MENU) openMenu();
      else menuIndex = (menuIndex - 1 + MENU_COUNT) % MENU_COUNT;
      lastInput = millis();
    } else if (web.hasArg("next")) {
      if (screen != SCR_MENU) openMenu();
      else menuIndex = (menuIndex + 1) % MENU_COUNT;
      lastInput = millis();
    } else if (web.hasArg("select")) {
      if (screen != SCR_MENU) openMenu();
      else onMenuSelect();
    } else if (web.hasArg("close")) {
      goFace();
    } else if (web.hasArg("pick")) {
      String s = web.arg("pick");
      s.trim();
      int idx = -1;
      if (s.length() && s[0] >= '0' && s[0] <= '9') {
        idx = s.toInt();
      } else {
        static const char* keys[MENU_COUNT] = {
          "jam", "cuaca", "navigasi", "notif", "spotify",
          "lirik", "ubah mood", "kasih makan", "tutup"
        };
        for (int i = 0; i < MENU_COUNT; ++i) {
          if (s.equalsIgnoreCase(keys[i]) || s.equalsIgnoreCase(MENU_LABEL[i])) {
            idx = i; break;
          }
        }
        if (idx < 0) {                       // alias singkat
          if      (s == "clock")        idx = MENU_CLOCK;
          else if (s == "weather")      idx = MENU_WEATHER;
          else if (s == "nav" || s == "gps")  idx = MENU_NAV;
          else if (s == "notification" || s == "notifikasi") idx = MENU_NOTIF;
          else if (s == "spotify" || s == "lagu" || s == "music") idx = MENU_SPOTIFY;
          else if (s == "lirik" || s == "lyrics" || s == "lyric") idx = MENU_LYRICS;
          else if (s == "mood")         idx = MENU_MOOD;
          else if (s == "feed")         idx = MENU_FEED;
          else if (s == "close")        idx = MENU_CLOSE;
        }
      }
      if (idx >= 0 && idx < MENU_COUNT) {
        screen = SCR_MENU;
        menuIndex = idx;
        onMenuSelect();                      // langsung jalan, seperti tahan di OLED
      } else {
        done = false;
      }
    } else {
      done = false;
    }

    if (!done) {
      web.send(400, "application/json", "{\"ok\":false,\"err\":\"perintah menu tidak dikenal\"}");
      return;
    }
    Serial.printf("[web] menu -> %s%s%s\n", SCREEN_NAME[screen],
                  screen == SCR_MENU ? " / " : "",
                  screen == SCR_MENU ? MENU_LABEL[menuIndex] : "");
    char out[96];
    snprintf(out, sizeof(out), "{\"ok\":true,\"screen\":\"%s\",\"menu_index\":%d}",
             SCREEN_NAME[screen], screen == SCR_MENU ? menuIndex : -1);
    web.send(200, "application/json", out);
  });

  // ---- navigasi belokan: /nav?kind=left&dist=200&road=Jl.%20Sudirman
  web.on("/nav", HTTP_GET, []() {
    String k = web.arg("kind");
    k.toLowerCase();

    uint8_t kind = NAV_STRAIGHT;
    if      (k == "left"        || k == "kiri")        kind = NAV_LEFT;
    else if (k == "right"       || k == "kanan")       kind = NAV_RIGHT;
    else if (k == "slightleft"  || k == "agakkiri")    kind = NAV_SLIGHT_LEFT;
    else if (k == "slightright" || k == "agakkanan")   kind = NAV_SLIGHT_RIGHT;
    else if (k == "uturn"       || k == "putarbalik")  kind = NAV_UTURN;
    else if (k == "roundabout"  || k == "bundaran")    kind = NAV_ROUNDABOUT;

    long d = web.hasArg("dist") ? web.arg("dist").toInt() : 200;
    if (d < 0) d = 0;
    if (d > 60000) d = 60000;

    routeActive = false;                 // rute manual menimpa rute otomatis
    nav.kind  = kind;
    nav.dist  = (uint16_t)d;
    nav.at    = millis();
    nav.valid = true;
    sanitize(nav.road, sizeof(nav.road),
             web.hasArg("road") ? web.arg("road").c_str() : "");

    screen = SCR_NAV;                     // langsung tampilkan di OLED
    Serial.printf("[nav] %s %um %s\n", navText(kind), (unsigned)nav.dist, nav.road);

    char out[80];
    snprintf(out, sizeof(out), "{\"ok\":true,\"kind\":\"%s\",\"dist\":%u}",
             navText(kind), (unsigned)nav.dist);
    web.send(200, "application/json", out);
  });

  // diagnosa wajah: /face?frame=45 -> diam di 1 frame; /face?auto=1 -> animasi lagi
  web.on("/face", HTTP_GET, []() {
    if (web.hasArg("auto")) {
      faceFrozen = -1;
    } else if (web.hasArg("frame")) {
      int n = web.arg("frame").toInt();
      if (n < 0) n = 0;
      int cnt = pgm_read_word(&MOOD_FRAME_COUNTS[MOOD_IDLE_SET]);
      if (n >= cnt) n = cnt - 1;
      faceFrozen = n;
      screen = SCR_FACE;
    }
    Serial.printf("[web] face frame=%d\n", (int)faceFrozen);
    web.send(200, "application/json", "{\"ok\":true}");
  });

  // monitoring HP dari APK Android / Shortcuts iPhone:
  //   /battery?level=85&charging=1&net=wifi
  web.on("/battery", HTTP_GET, []() {
    if (web.hasArg("level")) {
      int lvl = web.arg("level").toInt();
      String cs = web.arg("charging");
      cs.toLowerCase();
      bool chg = web.hasArg("charging") &&
                 (cs == "1" || cs == "true" || cs == "yes" || cs == "on");
      setPhoneBattery(lvl, chg);
    }
    if (web.hasArg("net")) setPhoneNet(web.arg("net").c_str());
    char out[112];
    snprintf(out, sizeof(out),
             "{\"ok\":true,\"level\":%d,\"charging\":%s,\"net\":\"%s\"}",
             (int)phoneBatt, phoneCharging ? "true" : "false", phoneNet);
    web.send(200, "application/json", out);
  });

  // token bot Telegram: /telegram?token=...  atau /telegram?clear=1
  // Token tidak dikirim kembali ke browser ( hanya panjangnya ).
  web.on("/telegram", HTTP_GET, []() {
    if (web.hasArg("clear")) {
      tgToken[0] = 0; tgGen++;
      prefs.remove("tgtok");
      Serial.println("[tg] token dihapus");
    } else if (web.hasArg("token")) {
      String t = web.arg("token");
      t.trim();
      if (t.length() >= 20) setTelegramToken(t.c_str());
    }
    char out[80];
    snprintf(out, sizeof(out),
             "{\"ok\":true,\"active\":%s,\"len\":%zu}",
             telegramEnabled() ? "true" : "false", strlen(tgToken));
    web.send(200, "application/json", out);
  });

  // Spotify: /spotify?cid=...&refresh=...  (secret opsional)  atau /spotify?clear=1
  // Kredensial tidak dikirim balik, hanya status + lagu yang sedang diputar.
  web.on("/spotify", HTTP_GET, []() {
    if (web.hasArg("clear")) {
      clearSpotifyCredentials();
    } else if (web.hasArg("cid") && web.hasArg("refresh")) {
      String cid = web.arg("cid"), sec = web.arg("secret"), ref = web.arg("refresh");
      cid.trim(); sec.trim(); ref.trim();
      if (cid.length() > 10 && ref.length() > 20)
        setSpotifyCredentials(cid, sec, ref);
    }
    JsonDocument doc;
    doc["ok"]         = true;
    doc["configured"] = spotifyConfigured();
    doc["playing"]    = spPlaying;
    doc["title"]      = spTitle;
    doc["artist"]     = spArtist;
    doc["progress_ms"]= spProgress;
    doc["duration_ms"]= spDuration;
    doc["error"]      = spError;
    doc["src"]        = spFromUsb ? "usb" : "wifi";
    String out;
    serializeJson(doc, out);
    web.send(200, "application/json", out);
  });

  // kontrol mood / kasih makan dari web: /mood?set=marah , /feed
  web.on("/mood", HTTP_GET, []() {
    String s = web.arg("set");
    s.toLowerCase();
    Mood m = mood;
    if (s == "idle") {                                 // kembali ke happy.gif
      setIdle();
      react = React::None;
      screen = SCR_FACE;
      web.send(200, "application/json", "{\"ok\":true,\"mood\":\"idle\"}");
      return;
    }
    if      (s == "senang" || s == "happy")            m = Mood::Happy;
    else if (s == "sedih"  || s == "sad")              m = Mood::Sad;
    else if (s == "marah"  || s == "angry")            m = Mood::Angry;
    else if (s == "ngantuk"|| s == "sleepy")           m = Mood::Sleepy;
    else if (s == "lapar"  || s == "hungry")           m = Mood::Hungry;
    setMood(m);
    react = React::None;
    screen = SCR_FACE;
    char out[64];
    snprintf(out, sizeof(out), "{\"ok\":true,\"mood\":\"%s\"}", moodName(mood));
    web.send(200, "application/json", out);
  });

  web.on("/feed", HTTP_GET, []() {
    screen = SCR_EAT;
    screenSince = millis();
    markFed();
    web.send(200, "application/json", "{\"ok\":true}");
  });

  web.on("/clear", HTTP_GET, []() {
    clearInbox();
    Serial.println("[web] notif dihapus");
    web.send(200, "application/json", "{\"ok\":true}");
  });

  web.on("/refresh", HTTP_GET, []() {
    forceWeather = true;
    configTzTime(TZ_STRING, "pool.ntp.org", "id.pool.ntp.org");
    Serial.println("[web] refresh cuaca + jam");
    web.send(200, "application/json", "{\"ok\":true}");
  });

  // Atur WiFi rumah dari HP/PC lewat browser, tanpa kabel USB.
  //   /wifi                        halaman form
  //   /wifi?save=1&ssid=..&pass=..  simpan ke NVS lalu sambung
  //   /wifi?reset=1                hapus, kembali ke config.h
  //   /wifi?scan=1                 daftar WiFi terdekat (JSON)
  web.on("/wifi", HTTP_GET, []() {
    if (web.hasArg("save")) {
      String s = web.arg("ssid"), p = web.arg("pass");
      s.trim();
      if (!s.length() || s.length() > 32) {
        web.send(400, "application/json",
                 "{\"ok\":false,\"pesan\":\"nama WiFi harus 1-32 karakter\"}");
        return;
      }
      if (p.length() > 63) p = p.substring(0, 63);
      snprintf(staSsid, sizeof(staSsid), "%s", s.c_str());
      snprintf(staPass, sizeof(staPass), "%s", p.c_str());
      prefs.putString("wssid", staSsid);
      prefs.putString("wpass", staPass);
      staPaused = false;
      Serial.printf("[wifi] kredensial baru disimpan: \"%s\"\n", staSsid);
      wifiApplyAt = millis() + 900;       // beri waktu respons HTTP keluar
      web.send(200, "application/json",
               "{\"ok\":true,\"pesan\":\"tersimpan, menyambung 1 detik lagi\"}");
      return;
    }
    if (web.hasArg("reset")) {
      prefs.remove("wssid");
      prefs.remove("wpass");
      snprintf(staSsid, sizeof(staSsid), "%s", WIFI_SSID);
      snprintf(staPass, sizeof(staPass), "%s", WIFI_PASS);
      Serial.println("[wifi] setelan WiFi kembali ke config.h");
      wifiApplyAt = millis() + 900;
      web.send(200, "application/json",
               "{\"ok\":true,\"pesan\":\"kembali ke setelan config.h\"}");
      return;
    }
    if (web.hasArg("scan")) {
      int n = WiFi.scanNetworks();
      JsonDocument doc;
      JsonArray arr = doc.to<JsonArray>();
      for (int i = 0; i < n && i < 15; ++i) {
        JsonObject o = arr.add<JsonObject>();
        o["ssid"]   = WiFi.SSID(i);
        o["rssi"]   = WiFi.RSSI(i);
        o["secure"] = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
      }
      WiFi.scanDelete();
      String out;
      serializeJson(doc, out);
      web.send(200, "application/json", out);
      return;
    }

    auto esc = [](const String& s) {
      String o;
      o.reserve(s.length() + 8);
      for (size_t i = 0; i < s.length(); ++i) {
        char c = s[i];
        if (c == '"')       o += "&quot;";
        else if (c == '<')  o += "&lt;";
        else if (c == '&')  o += "&amp;";
        else                o += c;
      }
      return o;
    };

    bool connected = WiFi.status() == WL_CONNECTED;
    String h;
    h.reserve(3000);
    h += "<!doctype html><meta name=viewport content=\"width=device-width,initial-scale=1\">"
         "<title>mochi - WiFi</title><style>"
         "body{font-family:system-ui,sans-serif;background:#121212;color:#eee;"
         "margin:0;padding:20px;max-width:420px}"
         "h3{margin:0 0 8px} h3 span{color:#3ddc97;font-weight:400;font-size:14px}"
         "p{font-size:13px;color:#aaa;line-height:1.5}"
         "input,button{font:inherit;width:100%;box-sizing:border-box;margin:6px 0;"
         "padding:10px;border-radius:10px;border:1px solid #333;background:#1c1c1c;color:#eee}"
         "button{background:#3ddc97;color:#0b0b0b;border:0;font-weight:700}"
         "button.alt{background:#1c1c1c;color:#eee;border:1px solid #3a3a3a;font-weight:600}"
         "a{color:#3ddc97} b{color:#3ddc97}"
         "</style>"
         "<h3>WiFi rumah <span>tanpa kabel</span></h3>"
         "<p>Status: <b>";
    h += connected ? "tersambung ke " : "belum tersambung";
    if (connected) h += esc(String(staSsid));
    h += "</b><br>Halaman ini jalan di ESP32. Sambung HP ke hotspot "
         "<b>mochi-dasai</b> lalu buka <b>192.168.4.1/wifi</b> kalau WiFi "
         "rumah belum tersambung.</p>"
         "<form id=f method=get action=/wifi>"
         "<input type=hidden name=save value=1>"
         "<input name=ssid list=daftar placeholder=\"nama WiFi\" maxlength=32 value=\"";
    h += esc(String(staSsid));
    h += "\" required>"
         "<input name=pass type=password placeholder=\"password (kosongkan jika tanpa password)\" maxlength=63>"
         "<datalist id=daftar></datalist><button>Simpan &amp; sambung</button></form>"
         "<button class=alt id=cari>Cari WiFi di sekitar</button>"
         "<button class=alt id=reset>Kembali ke setelan config.h</button>"
         "<p id=pesan></p><p><a href=\"/\">kembali ke kontrol</a></p>"
         "<script>"
         "const $ = id => document.getElementById(id);"
         "$('f').onsubmit = e => { e.preventDefault();"
         "  fetch('/wifi?' + new URLSearchParams(new FormData(e.target))).then(r=>r.json())"
         "  .then(j=>{ $('pesan').textContent = j.pesan || (j.ok?'tersimpan':'gagal'); });"
         "};"
         "$('cari').onclick = () => { $('pesan').textContent='Mencari...';"
         "  fetch('/wifi?scan=1').then(r=>r.json()).then(a=>{"
         "    const d=$('daftar'); d.innerHTML='';"
         "    a.sort((x,y)=>y.rssi-x.rssi).forEach(o=>{"
         "      const el=document.createElement('option'); el.value=o.ssid;"
         "      el.textContent=o.ssid+' ('+o.rssi+' dBm'+(o.secure?', terkunci':'')+')';"
         "      d.appendChild(el);"
         "    });"
         "    $('pesan').textContent = a.length + ' WiFi ditemukan';"
         "  });"
         "};"
         "$('reset').onclick = () => {"
         "  fetch('/wifi?reset=1').then(r=>r.json())"
         "  .then(j=>{ $('pesan').textContent=j.pesan||'selesai'; setTimeout(()=>location.reload(),2500); });"
         "};"
         "</script>";
    web.send(200, "text/html; charset=utf-8", h);
  });

  web.on("/api/status", HTTP_GET, []() {
    JsonDocument doc;
    doc["uptime_s"] = millis() / 1000;
    doc["boot_count"] = bootCount;
    doc["reset"]    = resetReasonName(esp_reset_reason());
    doc["reset_prev"] = lastResetCode < 16
                          ? resetReasonName((esp_reset_reason_t)lastResetCode) : "-";
    doc["wifi_status"] = (int)WiFi.status();
    doc["wifi_reason"] = lastWifiReason;
    doc["wifi_ch"]     = WiFi.channel();
    doc["wifi_scan_ch"]= wifiChannel;
    doc["sta_paused"]  = staPaused;
    doc["ap"]       = WiFi.softAPIP().toString();
    doc["ip"]       = WiFi.localIP().toString();
    doc["rssi"]     = WiFi.RSSI();
    doc["heap"]     = ESP.getFreeHeap();
    doc["screen"]   = SCREEN_NAME[screen];
    doc["mood"]     = moodName(mood);
    doc["menu"]       = screen == SCR_MENU ? MENU_LABEL[menuIndex] : "";
    doc["menu_index"] = screen == SCR_MENU ? menuIndex : -1;
    doc["clock_src"] = clockSrcName();   // ntp | hp | pc | -
    {
      struct tm ct;
      char tbuf[24];
      if (localNow(&ct)) {
        snprintf(tbuf, sizeof(tbuf), "%02d:%02d:%02d",
                 ct.tm_hour, ct.tm_min, ct.tm_sec);
        doc["time"]  = tbuf;
        doc["epoch"] = (uint32_t)time(nullptr);
      } else {
        doc["time"] = "-";
      }
      doc["tz"] = TZ_STRING;
    }
    doc["wx_lat"]    = wxLat;
    doc["wx_lon"]    = wxLon;
    doc["wx_loc_set"] = wxLocSet;
    doc["wx_phone"]   = wxLocPhone;
    doc["wx_src"]     = wxSource();        // hp | web | serial | ip | default
    if (!isnan(wxIpLat)) {
      doc["wx_ip_lat"] = wxIpLat;
      doc["wx_ip_lon"] = wxIpLon;
    }
    doc["last_fed"] = lastFed;
    doc["unread"]   = unreadCount;
    doc["messages"] = inboxCount;
    if (inboxCount) {                 // notif terbaru, tampil juga di web
      doc["last_src"]  = inbox[0].src;
      doc["last_from"] = inbox[0].from;
      doc["last_text"] = inbox[0].text;
    }
    doc["battery_level"]    = battLevel();
    doc["battery_charging"] = battCharging();
    doc["battery_source"]   = battSource();
    doc["battery_age_s"]    = (hwBatt >= 0 ? hwBattAt : phoneBattAt) ?
                                (millis() - (hwBatt >= 0 ? hwBattAt : phoneBattAt)) / 1000 : 0;
    doc["hp_net"]           = phoneNet;      // wifi | data | off
    doc["hp_net_age_s"]     = phoneNetAt ? (millis() - phoneNetAt) / 1000 : 0;
    doc["hp_unread"]        = unreadCount;

    doc["spotify_configured"] = spotifyConfigured();
    doc["spotify_playing"]    = spPlaying;
    doc["spotify_title"]      = spTitle;
    doc["spotify_artist"]     = spArtist;
    doc["spotify_progress_ms"]= spProgress;
    doc["spotify_duration_ms"]= spDuration;
    doc["spotify_error"]      = spError;
    doc["spotify_src"]        = spFromUsb ? "usb" : "wifi";
    doc["spotify_lyrics"]     = lrcState == 2 ? lrcCount : 0;
    doc["spotify_lyrics_sync"]= lrcState == 2 && lrcSynced;
    doc["spotify_lyrics_msg"] = lrcState == 3 ? lrcInfo : "";
    doc["spotify_lyric_now"]  = (lrcState == 2 && lrcCount)
                                  ? lrcLines[lrcIndexAt(spPositionMs())].text : "";

    doc["nav"]      = navActive() ? navText(nav.kind) : "";
    doc["nav_dist"] = navActive() ? nav.dist : 0;
    doc["route_active"] = routeActive;
    doc["route_total"]  = routeTotal;
#if HAS_CHRONOS
    doc["chronos"] = chronosReady;
    doc["chronos_connected"] = chronosConnected;
    doc["chronos_addr"] = chronosAddr;
    doc["chronos_nav_title"] = chronosNavTitle;
    doc["chronos_nav_eta"] = chronosNavEta;
    doc["chronos_nav_speed"] = chronosNavSpeed;
#endif

    // Kunci "gps" dipertahankan supaya halaman lama tetap jalan, tetapi
    // datanya sekarang berasal dari HP/web/IP (tidak ada modul GPS).
    JsonObject g = doc["gps"].to<JsonObject>();
    bool fix = havePhonePos();
    g["fix"]  = fix;
    g["src"]  = wxSource();
    if (fix) {
      g["lat"] = wxLat;
      g["lon"] = wxLon;
    }
    g["sats"]      = 0;   // tidak ada satelit; field lama kosong
    g["age_ms"]    = 0;
    g["hdop"]      = 0;
    g["alt_m"]     = 0;
    g["speed_kmh"] = 0;
    g["course"]    = 0;
    g["trip_km"]   = 0;

    JsonObject w = doc["weather"].to<JsonObject>();
    w["valid"] = wx.valid;
    if (wx.valid) {
      w["temp"] = wx.temp;
      w["rh"]   = wx.rh;
      w["code"] = wx.code;
      w["text"] = wxText(wx.code);
    }

    String out;
    serializeJson(doc, out);
    web.send(200, "application/json", out);
  });

  web.begin();
}

// ------------------------------------------------------------ setup / loop
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println();
  Serial.println("=== mochi dasai ===");

  // mood & waktu makan diambil dari NVS supaya tetap ingat setelah reboot
  nvsBegin();
  lastResetCode = (uint8_t)nvsGet("lastrst", 255);
  nvsSet("lastrst", (uint32_t)esp_reset_reason());
  bootCount = nvsGet("bootcnt", 0) + 1;
  nvsSet("bootcnt", bootCount);
  Serial.printf("[boot] #%lu reset=%s prev=%s heap=%u\n",
                (unsigned long)bootCount,
                resetReasonName(esp_reset_reason()),
                lastResetCode < 16 ? resetReasonName((esp_reset_reason_t)lastResetCode)
                                   : "-",
                (unsigned)ESP.getFreeHeap());
  muatWifiCreds();
  uint32_t storedMood = nvsGet("mood", 0);
  if (storedMood >= (uint32_t)Mood::Count) storedMood = 0;
  mood = (Mood)storedMood;
  lastFed = nvsGet("fed", 0);

  // Baterai terakhir tetap tampil setelah reboot (umur dianggap 0 =
  // "tersimpan" sampai Shortcuts mengirim data baru).
  {
    uint32_t b = nvsGet("batt", 255);
    if (b <= 100) {
      phoneBatt     = (int8_t)b;
      phoneCharging = nvsGet("battchg", 0) != 0;
      phoneBattAt   = 0;
    }
    String n = prefs.getString("phonnet", "");
    if (n.length()) snprintf(phoneNet, sizeof(phoneNet), "%s", n.c_str());
  }

  // Token Telegram dari web (kalau belum ada, pakai nilai di config.h).
  {
    String saved = prefs.getString("tgtok", "");
    if (saved.length() >= 20) {
      snprintf(tgToken, sizeof(tgToken), "%s", saved.c_str());
    }
    if (telegramEnabled()) Serial.println("[tg] aktif (token dari NVS/config)");
  }

  // Kredensial Spotify dari web (client ID/secret + refresh token).
  {
    spId[0] = spSecret[0] = spRefresh[0] = 0;
    prefs.getString("spid", spId, sizeof(spId));
    prefs.getString("spsec", spSecret, sizeof(spSecret));
    prefs.getString("sprt", spRefresh, sizeof(spRefresh));
    if (spotifyConfigured()) Serial.println("[sp] kredensial dari NVS");
  }

  // Lokasi cuaca yang pernah diset dari web (dipakai kalau HP belum kirim).
  wxLocSet = prefs.getBool("wxlocset", false);
  wxLocPhone = prefs.getBool("wxlocphone", false);
  if (wxLocSet) {
    wxLat = prefs.getFloat("wxlat", HOME_LAT);
    wxLon = prefs.getFloat("wxlon", HOME_LON);
  }
  faceHintUntil = millis() + 8000;
  lastInput = millis();
  Serial.printf("[mood] boot: %s (lastFed=%lu)\n",
                moodName(mood), (unsigned long)lastFed);
  Serial.printf("[cuaca] lokasi: %.4f,%.4f %s\n", wxLat, wxLon,
                !wxLocSet ? "(default)" : (wxLocPhone ? "(dari HP)" : "(dari web)"));

  if (HAS_BUTTON) {
    // Tombol ke GND aktif LOW; TTP223 aktif HIGH.
    pinMode(PIN_BTN, BTN_ACTIVE == LOW ? INPUT_PULLUP : INPUT_PULLDOWN);
    attachInterrupt(digitalPinToInterrupt(PIN_BTN), btnIsr, CHANGE);
  }
#if HAS_BAT_ADC
  analogReadResolution(12);
  pinMode(PIN_BAT_ADC, INPUT);
#endif
#if HAS_CHRG_PIN
  pinMode(PIN_CHRG, INPUT_PULLUP);   // CHRG TP4056 open-drain aktif LOW
#endif
  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(OLED_I2C_HZ);
  oled.setI2CAddress(OLED_ADDR << 1);
  oled.begin();
  oled.setBusClock(OLED_I2C_HZ);
  oled.setContrast(180);

  // Splash restart: animasi idle happy.gif (set ke-5). Full contrast.
  for (int i = 0; i < 24; ++i) {
    oled.clearBuffer();
    oled.drawXBMP(0, 0, MOOD_FRAME_W, MOOD_FRAME_H,
                  moodFrame(MOOD_IDLE_SET, (uint16_t)i));
    oled.sendBuffer();
    delay(60);
  }
  faceStartFrame = 0;                   // lanjut ke idle normal dari frame 0

  // ---- WiFi: sambung ke router DULU, hotspot dinyalakan setelah itu.
  // ESP32-C3 hanya punya satu radio. Kalau AP dinyalakan lebih dulu lalu STA
  // mencoba connect, radio berebut: beacon hotspot hilang-hidup dan handshake
  // WPA putus (reason=2 AUTH_EXPIRE).
  WiFi.persistent(false);              // jangan tulis kredensial ke NVS
  WiFi.setHostname(DEVICE_ID);
  esp_read_mac(staMacAsli, ESP_MAC_WIFI_STA);   // MAC pabrik, untuk perintah Y0

  bool staLink = false;
  if (!AP_ONLY && strlen(staSsid) > 0) {
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(false);
    WiFi.onEvent(onWifiEvent);
    findAp();
#if WIFI_STATIC_IP
    // IP tetap di WiFi rumah: http://192.168.1.50/ selalu sama.
    // Kalau SSID diganti lewat web, terapkanIp() memakai DHCP.
    terapkanIp();
#endif
    if (wifiHaveAp && wifiChannel > 0)
      WiFi.begin(staSsid, staPass, wifiChannel, wifiBssid);
    else
      WiFi.begin(staSsid, staPass);
    for (int i = 0; i < 80; ++i) {        // tunggu maksimal ~8 detik
      if (WiFi.status() == WL_CONNECTED) { staLink = true; break; }
      delay(100);
    }
    Serial.printf("[wifi] awal: %s\n",
                  staLink ? "tersambung" : "belum, hotspot tetap dinyalakan");
  }

  // ---- hotspot sendiri (selalu nyala, HP bisa langsung connect)
  // Kalau STA tersambung, hotspot ikut channel router (satu radio). Kalau
  // belum, pakai AP_CHANNEL: memaksa AP ke channel router dari awal terbukti
  // membuat auth STA gagal (reason=2/4), jadi AP dipakai sebagai jalur cadangan.
  uint8_t staCh = (uint8_t)WiFi.channel();   // baca sebelum ganti mode
  WiFi.mode(AP_ONLY ? WIFI_AP : WIFI_AP_STA);
  if (staLink && staCh) apCh = staCh;        // ikut channel router supaya beacon keluar

  // Turunkan daya pancar SEBELUM AP start. Di board Super Mini, 19 dBm bikin
  // arus puncak WiFi tinggi -> catu USB drop -> hotspot hilang sendiri.
  esp_err_t e1 = esp_wifi_set_max_tx_power((int8_t)AP_TX_POWER);
  Serial.printf("[ap] set tx (sebelum AP) = 0x%x %s\n", (int)e1, esp_err_to_name(e1));

  if (strlen(AP_PASS) >= 8) apOk = WiFi.softAP(AP_SSID, AP_PASS, apCh, false, 4);
  else                      apOk = WiFi.softAP(AP_SSID);

  // Set ulang setelah AP start (driver bisa menimpa saat start).
  esp_err_t e2 = esp_wifi_set_max_tx_power((int8_t)AP_TX_POWER);
  esp_wifi_set_ps(WIFI_PS_NONE);       // jangan sleep, beacon tetap teratur
  int8_t txNow = 0;
  esp_err_t e3 = esp_wifi_get_max_tx_power(&txNow);
  Serial.printf("[ap] set tx (sesudah AP) = 0x%x, get = 0x%x -> %d dBm\n",
                (int)e2, (int)e3, (int)(txNow / 4));

  Serial.printf("[ap] softAP=%d  \"%s\"  ch%d  ip=%s\n",
                (int)apOk, AP_SSID, apCh,
                WiFi.softAPIP().toString().c_str());
  if (!apOk) Serial.println("[ap] GAGAL bikin hotspot!");

  // DNS catch-all: domain apa pun dijawab IP hotspot. Ini yang membuat HP
  // menampilkan "Masuk ke jaringan" lalu membuka halaman mochi walau tidak
  // ada internet sama sekali (tanpa kuota / tanpa router).
  dnsOk = dns.start(53, "*", WiFi.softAPIP());
  Serial.printf("[dns] captive portal %s -> %s\n",
                dnsOk ? "aktif" : "gagal",
                WiFi.softAPIP().toString().c_str());

  // ukur kecepatan kirim 1 frame penuh ke OLED (penting buat fps)
  {
    uint32_t t0 = micros();
    for (int i = 0; i < 8; ++i) {
      oled.clearBuffer();
      oled.drawXBMP(0, 0, MOOD_FRAME_W, MOOD_FRAME_H,
                    moodFrame(MOOD_IDLE_SET, (uint16_t)i));
      oled.sendBuffer();
    }
    Serial.printf("[oled] 1 frame 128x64 = %lu ms -> maksimal %lu fps\n",
                  (unsigned long)((micros() - t0) / 8000),
                  (unsigned long)(8000000UL / ((micros() - t0) / 8 + 1)));
  }

  if (!AP_ONLY) {
    // setAutoReconnect/onEvent sudah dipasang saat STA disambungkan di setup().
  }

  // zona waktu dipakai juga saat jam dikirim dari browser (tanpa internet)
  setenv("TZ", TZ_STRING, 1);
  tzset();

  mqtt.setBufferSize(512);
  mqtt.setCallback(onMqttMessage);
  if (mqttEnabled()) mqtt.setServer(MQTT_HOST, MQTT_PORT);

  setupWeb();

#if HAS_CHRONOS
  setupChronos();
#endif

  // Task terpisah supaya TLS Telegram/Spotify tidak memblokir webserver/OLED.
  // Prioritas lebih rendah dari loopTask Arduino (1) di ESP32-C3 single-core,
  // supaya web.handleClient() di loop() tetap responsif saat TLS sibuk.
  netTaskStarted = (xTaskCreate(networkPollingTask, "net-poll", 16384,
                                nullptr, 0, nullptr) == pdPASS);
  Serial.printf("[net] polling task=%s\n", netTaskStarted ? "aktif" : "gagal");
}

void loop() {
  static uint32_t lastRender = 0;
  static bool     ipLogged   = false;

  navTask();
  updateHardwareBattery();
  updateButton();
  updateSerialInput();

  // Terapkan kredensial WiFi yang baru disimpan dari halaman /wifi.
  if (wifiApplyAt && (int32_t)(millis() - wifiApplyAt) >= 0) {
    wifiApplyAt = 0;
    WiFi.disconnect(false);
    delay(150);
    if (strlen(staSsid)) {
      terapkanIp();
      WiFi.begin(staSsid, staPass);
      Serial.println("[wifi] kredensial dari web diterapkan");
    }
  }

  wifiTask();
  mqttTask();
  if (!netTaskStarted) {                // fallback kalau task gagal dibuat
    static WiFiClientSecure tls;
    static bool tlsReady = false;
    if (!tlsReady) {
      tls.setInsecure();
      tls.setHandshakeTimeout(6000);
      tls.setTimeout(3000);
      tlsReady = true;
    }
    telegramTask(tls);
    spotifyTask(tls);
  }
  timeTask();
  updateHunger();
#if HAS_CHRONOS
  chronosTask();
#endif
  // geoIpTask/weatherTask sudah dipindah ke networkPollingTask supaya fetch
  // HTTPS tidak memblokir loop() dan halaman web tetap cepat.
  web.handleClient();
  if (dnsOk) dns.processNextRequest();

  static bool radioReady = false;
  if (!radioReady) {
    radioReady = true;
    WiFi.setSleep(false);                // hotspot lebih responsif
    if (MDNS.begin(DEVICE_ID)) {
      MDNS.addService("http", "tcp", 80);
      Serial.printf("[mdns] http://%s.local/\n", DEVICE_ID);
    } else {
      Serial.println("[mdns] tidak aktif (pakai IP saja)");
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    if (!ipLogged) {
      ipLogged = true;
      Serial.printf("[wifi] tersambung  http://%s/\n",
                    WiFi.localIP().toString().c_str());
    }
  }

  // laporan kesehatan tiap 5 detik -> kelihatan di Serial Monitor
  {
    static uint32_t lastStat = 0;
    if (millis() - lastStat > 5000) {
      lastStat = millis();
      Serial.printf("[stat] ap=%d ch%d sta=%d klien=%d heap=%u frame=%lums byte=%u layar=%s\n",
                    (int)apOk, WiFi.channel(), (int)WiFi.status(),
                    WiFi.softAPgetStationNum(),
                    (unsigned)ESP.getFreeHeap(), (unsigned long)frameMs,
                    (unsigned)frameBytes, SCREEN_NAME[screen]);
    }
  }

  // jaga-jaga: kalau hotspot mati sendiri, hidupkan ulang
  {
    static uint32_t lastApCheck = 0;
    if (millis() - lastApCheck > 20000) {
      lastApCheck = millis();
      // Jangan cek WiFi.channel(): di mode AP+STA itu channel STA dan bisa 0
      // saat belum tersambung -> hotspot malah di-restart terus (hilang).
      if (WiFi.softAPIP() == IPAddress(0, 0, 0, 0) || !apOk) {
        Serial.println("[ap] hotspot mati, hidupkan ulang...");
        WiFi.mode(AP_ONLY ? WIFI_AP : WIFI_AP_STA);
        apOk = (strlen(AP_PASS) >= 8)
                 ? WiFi.softAP(AP_SSID, AP_PASS, apCh, false, 4)
                 : WiFi.softAP(AP_SSID);
        // Daya sudah diatur saat boot. Jangan panggil esp_wifi_set_max_tx_power()
        // di sini: saat STA sedang connecting ESP-IDF menolak dan error.
        Serial.printf("[ap] ulang softAP=%d ch%d\n", (int)apOk, WiFi.channel());
        dnsOk = apOk && dns.start(53, "*", WiFi.softAPIP());
      }
    }
  }

  // auto-rotate hanya untuk 6 layar utama, tidak mengganggu menu/mood/makan.
  // Kalau ada pesan belum dibaca, tahan layar NOTIF supaya tidak keburu
  // berganti sendiri sebelum sempat dilihat.
  if (AUTO_ROTATE_MS > 0 &&
      screen < SCR_MENU && !(navActive() && screen == SCR_NAV) &&
      !(screen == SCR_MSG && unreadCount > 0)) {
    static uint32_t lastRotate = 0;
    uint32_t hold = (screen == SCR_FACE) ? (uint32_t)AUTO_ROTATE_MS * 2
                                         : (uint32_t)AUTO_ROTATE_MS;
    if (millis() - lastRotate >= hold) {
      lastRotate = millis();
      screen = (Screen)(((int)screen + 1) % (SCR_BATT + 1));
    }
  }

  // menu / pilih mood ditutup otomatis setelah 12 detik tanpa input
  if ((screen == SCR_MENU || screen == SCR_MOOD) &&
      millis() - lastInput > 12000) {
    goFace();
  }

  // selesai makan otomatis jadi senang lagi
  if (screen == SCR_EAT && millis() - screenSince > 4200) {
    setMood(Mood::Happy);
    react = React::Love;
    reactUntil = millis() + 1200;
    goFace();
  }

  uint32_t interval = (screen == SCR_FACE || screen == SCR_EAT)
                        ? (uint32_t)FACE_FRAME_MS : 100;
  if (millis() - lastRender >= interval) {
    lastRender = millis();
    render();
  }

  delay(1);
}



