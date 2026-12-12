package com.xx1ndr.mochi;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.DialogInterface;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.RectF;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.net.ConnectivityManager;
import android.net.DhcpInfo;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.Uri;
import android.net.wifi.WifiManager;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.text.InputType;
import android.text.TextUtils;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.CheckBox;
import android.widget.CompoundButton;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;

import org.json.JSONObject;

import java.io.BufferedReader;
import java.io.InputStreamReader;
import java.net.HttpURLConnection;
import java.net.URL;
import java.net.URLEncoder;
import java.text.SimpleDateFormat;
import java.util.ArrayList;
import java.util.Date;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Mochi Dasai - app native (tanpa WebView).
 * Bicara langsung ke API ESP32: /api/status, /next, /feed, /mood, /clear,
 * /menu, /find, /goto, /battery, /location, /notify.
 * Tab: Beranda, Notif, Navigasi, Monitor.
 *
 * Gaya Pixel OS / Material You: kartu membulat, navbar melayang, aksen dinamis.
 */
public class MainActivity extends Activity {
  private static final String PREFS = "mochi";
  private static final String KEY_URL = "base_url";
  private static final String KEY_RECENT = "recent_notifs";
  private static final String[] DEFAULTS = {
      "http://192.168.1.50/",
      "http://mochi-01.local/",
      "http://192.168.4.1/"
  };
  private static final int REQ_LOC = 10;

  // Palet gelap ala Pixel OS / Material You.
  private static final int BG      = 0xFF0E0F12;
  private static final int SURFACE = 0xFF17181C;
  private static final int SURFACE2= 0xFF202227;
  private static final int CHIP    = 0xFF26282E;
  private static final int ACCENT  = 0xFF3DDC97;
  private static final int TEXT    = 0xFFE6E8EC;
  private static final int MUTED   = 0xFF9AA0A6;

  private static final String[] TAB_LABEL = {"Beranda", "Notif", "Navigasi", "Monitor"};
  private static final String[] SCREEN_NAME = {"Wajah", "Jam", "Navigasi", "Cuaca",
      "Notif", "Spotify", "Lirik", "Sistem", "Monitor HP", "Menu", "Ubah mood", "Makan"};
  private static final String[] SCREEN_KEY = {"wajah", "jam", "navigasi", "cuaca",
      "notif", "spotify", "lirik", "sistem", "monitor hp", "menu", "ubah mood", "makan"};

  private int accent = ACCENT;
  private volatile String baseUrl = DEFAULTS[0];

  // Navigasi tab.
  private FrameLayout pages;
  private final LinearLayout[] pageViews = new LinearLayout[4];
  private final LinearLayout[] tabItems = new LinearLayout[4];
  private final TextView[] tabViews = new TextView[4];
  private final IconView[] tabIcons = new IconView[4];
  private int tab = 0;

  // Beranda.
  private TextView statusLine;
  private TextView clockTv, moodTv, screenTv, dateTv, weatherTv;
  private TextView battVal, battCap, netVal, netCap, notifVal, notifCap, spotifyVal, spotifyCap;

  // Notif.
  private TextView notifHead, notifLast;
  private LinearLayout notifList;

  // Navigasi.
  private EditText destInput;
  private TextView destResult, navStatus;
  private double foundLat = Double.NaN, foundLon = Double.NaN;
  private String foundName = "";

  // Monitor.
  private TextView monInfo;
  private CheckBox monToggle;

  // Jaringan / lokasi.
  private boolean pendingLocation = false;
  private boolean locationDone = false;

  private final Handler ui = new Handler(Looper.getMainLooper());
  private final Handler pollHandler = new Handler(Looper.getMainLooper());
  private final Handler battHandler = new Handler(Looper.getMainLooper());
  private int lastBattLevel = -1;
  private boolean lastBattChg = false;
  private String lastNet = "off";
  private boolean alive = false;
  private boolean statusInFlight = false;
  private long lastClockSyncTry = 0;

  private final Runnable pollTick = new Runnable() {
    @Override public void run() {
      if (!alive) return;
      refreshStatus();
      pollHandler.postDelayed(this, 5000);
    }
  };
  private final Runnable battTick = new Runnable() {
    @Override public void run() {
      reportBattery(false);
      battHandler.postDelayed(this, 10 * 60 * 1000);
    }
  };

  @Override
  protected void onCreate(Bundle saved) {
    super.onCreate(saved);
    accent = dynamicAccent();

    Window w = getWindow();
    w.setStatusBarColor(BG);
    w.setNavigationBarColor(BG);
    if (Build.VERSION.SDK_INT >= 29) w.setNavigationBarContrastEnforced(false);

    SharedPreferences sp = getSharedPreferences(PREFS, MODE_PRIVATE);
    String savedUrl = sp.getString(KEY_URL, null);
    if (savedUrl != null && savedUrl.trim().length() > 0) baseUrl = normalize(savedUrl);

    FrameLayout root = new FrameLayout(this);
    root.setBackgroundColor(BG);
    root.setClipChildren(false);

    LinearLayout main = new LinearLayout(this);
    main.setOrientation(LinearLayout.VERTICAL);
    root.addView(main, new FrameLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));

    // Header.
    LinearLayout header = new LinearLayout(this);
    header.setOrientation(LinearLayout.VERTICAL);
    header.setPadding(dp(22), dp(18), dp(22), dp(6));

    LinearLayout titleRow = new LinearLayout(this);
    titleRow.setOrientation(LinearLayout.HORIZONTAL);
    titleRow.setGravity(Gravity.BOTTOM);
    TextView title = text("Mochi", 30, TEXT);
    title.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
    title.setLetterSpacing(0.01f);
    titleRow.addView(title);
    TextView title2 = text(" Dasai", 30, accent);
    title2.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
    title2.setLetterSpacing(0.01f);
    titleRow.addView(title2);
    header.addView(titleRow);

    statusLine = text("â— menyambung ke " + baseUrl, 12, MUTED);
    statusLine.setSingleLine(true);
    statusLine.setEllipsize(TextUtils.TruncateAt.END);
    statusLine.setPadding(0, dp(3), 0, 0);
    header.addView(statusLine);
    main.addView(header, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

    pages = new FrameLayout(this);
    main.addView(pages, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));

    pageViews[0] = buildHomePage();
    pageViews[1] = buildNotifPage();
    pageViews[2] = buildNavPage();
    pageViews[3] = buildMonPage();
    for (LinearLayout p : pageViews) {
      p.setVisibility(View.GONE);
      pages.addView(p, new FrameLayout.LayoutParams(
          ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
    }

    // Bottom navigation melayang.
    buildFloatingNav(root);

    setContentView(root);
    selectTab(0);

    if (Build.VERSION.SDK_INT >= 23) ensureLocationPermission(false);
    startBattery();

    // Kalau dibuka dari tombol "Share" Google Maps / link geo:.
    handleSharedIntent(getIntent());
  }

  /** Navbar melayang: pil membulat + ikon vektor, menempel di bawah dengan margin. */
  private void buildFloatingNav(FrameLayout root) {
    final LinearLayout nav = new LinearLayout(this);
    nav.setOrientation(LinearLayout.HORIZONTAL);
    GradientDrawable navBg = rounded(SURFACE2, 30);
    navBg.setStroke(dp(1), withAlpha(0xFFFFFF, 0x16));
    nav.setBackground(navBg);
    nav.setPadding(dp(8), dp(8), dp(8), dp(8));
    nav.setElevation(dp(14));

    for (int i = 0; i < TAB_LABEL.length; ++i) {
      final int idx = i;
      LinearLayout item = new LinearLayout(this);
      item.setOrientation(LinearLayout.VERTICAL);
      item.setGravity(Gravity.CENTER);
      item.setPadding(dp(4), dp(9), dp(4), dp(7));
      item.setClickable(true);
      item.setFocusable(true);

      IconView ic = new IconView(this, i);
      item.addView(ic, new LinearLayout.LayoutParams(dp(22), dp(22)));

      TextView lbl = text(TAB_LABEL[i], 10, MUTED);
      lbl.setGravity(Gravity.CENTER);
      lbl.setPadding(0, dp(4), 0, 0);
      item.addView(lbl);

      item.setOnClickListener(new View.OnClickListener() {
        @Override public void onClick(View v) { selectTab(idx); }
      });

      tabItems[i] = item;
      tabIcons[i] = ic;
      tabViews[i] = lbl;
      nav.addView(item, new LinearLayout.LayoutParams(0,
          ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
    }

    FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    lp.gravity = Gravity.BOTTOM;
    lp.leftMargin = dp(14);
    lp.rightMargin = dp(14);
    lp.bottomMargin = dp(16);
    root.addView(nav, lp);
  }

  // ---------- halaman ----------

  private LinearLayout scrollPage() {
    ScrollView sc = new ScrollView(this);
    sc.setVerticalScrollBarEnabled(false);
    LinearLayout box = new LinearLayout(this);
    box.setOrientation(LinearLayout.VERTICAL);
    box.setPadding(dp(18), dp(6), dp(18), dp(112)); // ruang untuk navbar melayang
    sc.addView(box, new FrameLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
    LinearLayout holder = new LinearLayout(this);
    holder.setOrientation(LinearLayout.VERTICAL);
    holder.addView(sc, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
    holder.setTag(box);
    return holder;
  }

  private LinearLayout buildHomePage() {
    LinearLayout holder = scrollPage();
    LinearLayout box = (LinearLayout) holder.getTag();

    // Hero card: jam + mood + cuaca.
    LinearLayout hero = new LinearLayout(this);
    hero.setOrientation(LinearLayout.VERTICAL);
    hero.setBackground(heroBg());
    hero.setPadding(dp(22), dp(18), dp(22), dp(18));
    hero.setElevation(dp(2));

    hero.addView(text("SEKARANG", 11, withAlpha(accent, 0xCC)));

    clockTv = text("--:--", 50, TEXT);
    clockTv.setTypeface(Typeface.create("sans-serif-light", Typeface.NORMAL));
    clockTv.setPadding(0, dp(2), 0, 0);
    hero.addView(clockTv);

    dateTv = text("-", 12, MUTED);
    hero.addView(dateTv);

    LinearLayout pills = new LinearLayout(this);
    pills.setOrientation(LinearLayout.HORIZONTAL);
    pills.setPadding(0, dp(12), 0, 0);
    moodTv = pill("Suasana: -");
    screenTv = pill("Layar: -");
    LinearLayout.LayoutParams plp = new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    plp.setMarginEnd(dp(8));
    pills.addView(moodTv, plp);
    pills.addView(screenTv);
    hero.addView(pills);

    weatherTv = text("Cuaca: -", 14, TEXT);
    weatherTv.setPadding(dp(2), dp(12), 0, 0);
    hero.addView(weatherTv);
    box.addView(hero);

    // Ringkasan 2x2.
    box.addView(section("Ringkasan"));

    LinearLayout row1 = new LinearLayout(this);
    row1.setOrientation(LinearLayout.HORIZONTAL);
    LinearLayout tBatt = tile("Baterai HP");
    battVal = (TextView) tBatt.getTag();
    battCap = (TextView) tBatt.getChildAt(1);
    row1.addView(tBatt, weight());
    LinearLayout tNet = tile("Jaringan HP");
    netVal = (TextView) tNet.getTag();
    netCap = (TextView) tNet.getChildAt(1);
    row1.addView(tNet, weight());
    box.addView(row1);

    LinearLayout row2 = new LinearLayout(this);
    row2.setOrientation(LinearLayout.HORIZONTAL);
    row2.setPadding(0, dp(12), 0, 0);
    LinearLayout tNotif = tile("Notifikasi");
    notifVal = (TextView) tNotif.getTag();
    notifCap = (TextView) tNotif.getChildAt(1);
    row2.addView(tNotif, weight());
    LinearLayout tSp = tile("Spotify");
    spotifyVal = (TextView) tSp.getTag();
    spotifyCap = (TextView) tSp.getChildAt(1);
    row2.addView(tSp, weight());
    box.addView(row2);

    // Aksi cepat.
    box.addView(section("Aksi cepat"));

    HorizontalScrollView hs = new HorizontalScrollView(this);
    hs.setHorizontalScrollBarEnabled(false);
    hs.setClipToPadding(false);
    LinearLayout chips = new LinearLayout(this);
    chips.setOrientation(LinearLayout.HORIZONTAL);
    chips.addView(chip("Layar berikut", new View.OnClickListener() {
      @Override public void onClick(View v) { act("next"); }
    }));
    chips.addView(chip("Beri makan", new View.OnClickListener() {
      @Override public void onClick(View v) { act("feed"); }
    }));
    chips.addView(chip("Segarkan", new View.OnClickListener() {
      @Override public void onClick(View v) { refreshStatus(); }
    }));
    chips.addView(chip("Suasana", new View.OnClickListener() {
      @Override public void onClick(View v) { moodDialog(); }
    }));
    chips.addView(chip("Tampilan", new View.OnClickListener() {
      @Override public void onClick(View v) { screenDialog(); }
    }));
    hs.addView(chips);
    box.addView(hs);

    return holder;
  }

  private LinearLayout buildNotifPage() {
    LinearLayout holder = scrollPage();
    LinearLayout box = (LinearLayout) holder.getTag();

    box.addView(pageTitle("Notifikasi"));

    notifHead = text("memuat...", 13, MUTED);
    notifHead.setPadding(0, dp(4), 0, dp(12));
    box.addView(notifHead);

    notifLast = text("Belum ada notifikasi.", 14, TEXT);
    notifLast.setPadding(dp(16), dp(14), dp(16), dp(14));
    notifLast.setBackground(cardBg(18));
    box.addView(notifLast);

    LinearLayout tools = new LinearLayout(this);
    tools.setOrientation(LinearLayout.HORIZONTAL);
    tools.setPadding(0, dp(12), 0, dp(8));
    tools.addView(chip("Hapus di mochi", new View.OnClickListener() {
      @Override public void onClick(View v) { act("clear"); clearLocalNotifs(); }
    }));
    tools.addView(chip("Muat ulang", new View.OnClickListener() {
      @Override public void onClick(View v) { refreshStatus(); renderRecentNotifs(); }
    }));
    box.addView(tools);

    notifList = new LinearLayout(this);
    notifList.setOrientation(LinearLayout.VERTICAL);
    box.addView(notifList);

    return holder;
  }

  private LinearLayout buildNavPage() {
    LinearLayout holder = scrollPage();
    LinearLayout box = (LinearLayout) holder.getTag();

    box.addView(pageTitle("Navigasi"));

    TextView p = text("Cari tempat, lalu kirim rute ke layar mochi. Tombol Google Maps "
        + "memakai GPS HP untuk navigasi turn-by-turn. Tanpa internet, mochi "
        + "otomatis memakai panah kompas ke tujuan.", 13, MUTED);
    p.setPadding(0, dp(4), 0, dp(14));
    box.addView(p);

    destInput = new EditText(this);
    destInput.setHint("Nama tempat / alamat / link Maps");
    destInput.setHintTextColor(MUTED);
    destInput.setTextColor(TEXT);
    destInput.setSingleLine(true);
    destInput.setInputType(InputType.TYPE_CLASS_TEXT);
    GradientDrawable inBg = rounded(SURFACE, 16);
    inBg.setStroke(dp(1), withAlpha(0xFFFFFF, 0x16));
    destInput.setBackground(inBg);
    destInput.setPadding(dp(16), dp(13), dp(16), dp(13));
    box.addView(destInput, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

    LinearLayout rowA = new LinearLayout(this);
    rowA.setOrientation(LinearLayout.HORIZONTAL);
    rowA.setPadding(0, dp(12), 0, 0);
    rowA.addView(button("Cari", new View.OnClickListener() {
      @Override public void onClick(View v) { doFind(); }
    }), weight());
    rowA.addView(button("Kirim ke mochi", new View.OnClickListener() {
      @Override public void onClick(View v) { doGoto(); }
    }), weight());
    box.addView(rowA);

    destResult = text("Tujuan belum dipilih.", 13, MUTED);
    destResult.setPadding(0, dp(12), 0, dp(6));
    box.addView(destResult);

    navStatus = text("Rute: -", 13, TEXT);
    navStatus.setPadding(dp(16), dp(12), dp(16), dp(12));
    navStatus.setBackground(cardBg(16));
    box.addView(navStatus);

    TextView gmaps = button("Navigasi GPS Â· Google Maps", new View.OnClickListener() {
      @Override public void onClick(View v) { startGoogleNavigation(); }
    });
    LinearLayout.LayoutParams glp = new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    glp.topMargin = dp(12);
    box.addView(gmaps, glp);

    LinearLayout rowB = new LinearLayout(this);
    rowB.setOrientation(LinearLayout.HORIZONTAL);
    rowB.setPadding(0, dp(10), 0, 0);
    rowB.addView(button("Lihat peta", new View.OnClickListener() {
      @Override public void onClick(View v) { openMapsApp(); }
    }), weight());
    rowB.addView(button("Hentikan", new View.OnClickListener() {
      @Override public void onClick(View v) { act("goto?stop=1"); }
    }), weight());
    box.addView(rowB);

    return holder;
  }

  private LinearLayout buildMonPage() {
    LinearLayout holder = scrollPage();
    LinearLayout box = (LinearLayout) holder.getTag();

    box.addView(pageTitle("Monitor HP"));

    monInfo = text("Baterai: -\nWiFi: -\nJaringan: -\nInternet: -\nAkses notifikasi: -", 14, TEXT);
    monInfo.setLineSpacing(dp(4), 1f);
    monInfo.setPadding(dp(16), dp(16), dp(16), dp(16));
    monInfo.setBackground(cardBg(18));
    LinearLayout.LayoutParams mlp = new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    mlp.topMargin = dp(12);
    box.addView(monInfo, mlp);

    monToggle = new CheckBox(this);
    monToggle.setText("Teruskan notifikasi ke mochi");
    monToggle.setTextColor(TEXT);
    monToggle.setTextSize(14);
    monToggle.setPadding(0, dp(14), 0, 0);
    if (Build.VERSION.SDK_INT >= 21) {
      monToggle.setButtonTintList(ColorStateList.valueOf(accent));
    }
    monToggle.setChecked(getSharedPreferences(PREFS, MODE_PRIVATE)
        .getBoolean("notif_on", true));
    monToggle.setOnCheckedChangeListener(new CompoundButton.OnCheckedChangeListener() {
      @Override public void onCheckedChanged(CompoundButton b, boolean checked) {
        getSharedPreferences(PREFS, MODE_PRIVATE).edit()
            .putBoolean("notif_on", checked).apply();
      }
    });
    box.addView(monToggle);

    TextView hint = text("Notifikasi WhatsApp/Telegram/aplikasi lain diteruskan otomatis "
        + "setelah izin diberikan. Hanya notifikasi baru yang dikirim.", 12, MUTED);
    hint.setPadding(0, dp(8), 0, dp(14));
    box.addView(hint);

    LinearLayout row = new LinearLayout(this);
    row.setOrientation(LinearLayout.HORIZONTAL);
    row.addView(button("Akses notifikasi", new View.OnClickListener() {
      @Override public void onClick(View v) { openNotifAccess(); }
    }), weight());
    row.addView(button("Alamat mochi", new View.OnClickListener() {
      @Override public void onClick(View v) { showAddressDialog(); }
    }), weight());
    box.addView(row);

    LinearLayout row2 = new LinearLayout(this);
    row2.setOrientation(LinearLayout.HORIZONTAL);
    row2.setPadding(0, dp(10), 0, 0);
    row2.addView(button("Kirim lokasi", new View.OnClickListener() {
      @Override public void onClick(View v) { sendPhoneLocation(); }
    }), weight());
    row2.addView(button("Segarkan", new View.OnClickListener() {
      @Override public void onClick(View v) { refreshStatus(); }
    }), weight());
    box.addView(row2);

    TextView wifiBtn = button("Setelan WiFi / hotspot mochi", new View.OnClickListener() {
      @Override public void onClick(View v) { openWifiSettings(); }
    });
    LinearLayout.LayoutParams wlp = new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    wlp.topMargin = dp(10);
    box.addView(wifiBtn, wlp);

    TextView ver = text("Mochi Dasai Â· native Â· ESP32-C3", 11, MUTED);
    ver.setPadding(0, dp(20), 0, 0);
    box.addView(ver);

    return holder;
  }

  // ---------- komponen ----------

  private TextView text(String s, float size, int color) {
    TextView t = new TextView(this);
    t.setText(s);
    t.setTextSize(size);
    t.setTextColor(color);
    return t;
  }

  private TextView pageTitle(String s) {
    TextView t = text(s, 22, TEXT);
    t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
    return t;
  }

  private TextView section(String s) {
    TextView t = text(s, 13, MUTED);
    t.setPadding(0, dp(20), 0, dp(10));
    return t;
  }

  private TextView pill(String s) {
    TextView t = text(s, 12, withAlpha(accent, 0xFF));
    t.setBackground(rounded(withAlpha(accent, 0x1F), 14));
    t.setPadding(dp(12), dp(6), dp(12), dp(6));
    return t;
  }

  private GradientDrawable cardBg(int radiusDp) {
    GradientDrawable g = rounded(SURFACE, radiusDp);
    g.setStroke(dp(1), withAlpha(0xFFFFFF, 0x10));
    return g;
  }

  private GradientDrawable heroBg() {
    GradientDrawable g = new GradientDrawable(GradientDrawable.Orientation.TOP_BOTTOM,
        new int[]{mix(SURFACE, accent, 0.18f), SURFACE});
    g.setCornerRadius(dp(26));
    g.setStroke(dp(1), withAlpha(accent, 0x2A));
    return g;
  }

  private LinearLayout tile(String caption) {
    LinearLayout t = new LinearLayout(this);
    t.setOrientation(LinearLayout.VERTICAL);
    t.setBackground(cardBg(20));
    t.setPadding(dp(16), dp(14), dp(16), dp(14));

    TextView v = text("-", 21, TEXT);
    v.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
    t.addView(v);

    TextView c = text(caption, 11, MUTED);
    c.setPadding(0, dp(2), 0, 0);
    t.addView(c);

    t.setTag(v);
    return t;
  }

  private TextView chip(String label, View.OnClickListener l) {
    TextView t = text(label, 13, accent);
    t.setGravity(Gravity.CENTER);
    t.setPadding(dp(16), dp(9), dp(16), dp(9));
    t.setBackground(new RippleDrawable(
        ColorStateList.valueOf(0x33FFFFFF), rounded(CHIP, 20), null));
    t.setClickable(true);
    t.setFocusable(true);
    t.setOnClickListener(l);
    LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    lp.setMarginEnd(dp(8));
    t.setLayoutParams(lp);
    return t;
  }

  private TextView button(String label, View.OnClickListener l) {
    TextView t = text(label, 13, BG);
    t.setGravity(Gravity.CENTER);
    t.setPadding(dp(10), dp(13), dp(10), dp(13));
    t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
    t.setBackground(new RippleDrawable(
        ColorStateList.valueOf(0x33FFFFFF), rounded(accent, 16), null));
    t.setClickable(true);
    t.setFocusable(true);
    t.setOnClickListener(l);
    LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
        0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
    lp.setMarginEnd(dp(6));
    t.setLayoutParams(lp);
    return t;
  }

  private GradientDrawable rounded(int color, int radiusDp) {
    GradientDrawable g = new GradientDrawable();
    g.setColor(color);
    g.setCornerRadius(dp(radiusDp));
    return g;
  }

  private LinearLayout.LayoutParams weight() {
    LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
        0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
    lp.setMarginEnd(dp(12));
    return lp;
  }

  private int dp(int v) {
    return (int) (v * getResources().getDisplayMetrics().density + 0.5f);
  }

  private static int withAlpha(int color, int alpha) {
    return (alpha << 24) | (color & 0x00FFFFFF);
  }

  private static int mix(int a, int b, float t) {
    int ar = (a >> 16) & 0xFF, ag = (a >> 8) & 0xFF, ab = a & 0xFF;
    int br = (b >> 16) & 0xFF, bg = (b >> 8) & 0xFF, bb = b & 0xFF;
    int r = (int) (ar + (br - ar) * t);
    int g = (int) (ag + (bg - ag) * t);
    int bl = (int) (ab + (bb - ab) * t);
    return 0xFF000000 | (r << 16) | (g << 8) | bl;
  }

  private void selectTab(int idx) {
    if (idx < 0 || idx >= 4) idx = 0;
    tab = idx;
    for (int i = 0; i < 4; ++i) {
      pageViews[i].setVisibility(i == idx ? View.VISIBLE : View.GONE);
      boolean on = i == idx;
      if (tabItems[i] != null) {
        tabItems[i].setBackground(on
            ? rounded(withAlpha(accent, 0x26), 22) : null);
      }
      if (tabIcons[i] != null) tabIcons[i].setColor(on ? accent : MUTED);
      if (tabViews[i] != null) tabViews[i].setTextColor(on ? accent : MUTED);
    }
    if (idx == 1) renderRecentNotifs();
    if (idx == 3) updateMonitor();
  }

  // ---------- status ----------

  private void refreshStatus() {
    // Tanpa internet/board mati, fetchAny bisa butuh beberapa detik. Jangan
    // menumpuk thread poll tiap 5 detik saat request sebelumnya belum selesai.
    if (statusInFlight) return;
    statusInFlight = true;
    apiGet("api/status", new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) {
        statusInFlight = false;
        if (!ok || o == null) {
          statusLine.setText("â— tidak tersambung Â· " + baseUrl);
          return;
        }
        statusLine.setText("â— tersambung Â· " + baseUrl);
        applyStatus(o);
        syncClockIfNeeded(o);
      }
    });
  }

  private void applyStatus(JSONObject s) {
    String time = s.optString("time", "--:--:--");
    if (time.length() >= 5) time = time.substring(0, 5);
    clockTv.setText(time);

    long epoch = s.optLong("epoch", 0);
    if (epoch > 0) {
      dateTv.setText(new SimpleDateFormat("EEEE, d MMM yyyy", new Locale("id", "ID"))
          .format(new Date(epoch * 1000)));
    }

    String mood = s.optString("mood", "-");
    moodTv.setText("Suasana: " + (mood.length() > 0 ? mood : "-"));
    String scr = s.optString("screen", "-");
    screenTv.setText("Layar: " + (scr.length() > 0 ? scr : "-"));

    JSONObject wx = s.optJSONObject("weather");
    if (wx != null && wx.optBoolean("valid", false)) {
      weatherTv.setText(wx.optString("text", "-") + "  Â·  "
          + String.format(Locale.US, "%.0f", wx.optDouble("temp", 0)) + "Â°C  Â·  "
          + wx.optInt("rh", 0) + "%");
    } else {
      weatherTv.setText("Cuaca: belum ada data");
    }

    int batt = s.optInt("battery_level", -1);
    boolean chg = s.optBoolean("battery_charging", false);
    battVal.setText(batt < 0 ? "-" : (batt + "%"));
    battCap.setText(chg ? "mengisi" : s.optString("battery_source", "HP"));

    String net = s.optString("hp_net", "");
    if (net.length() == 0) net = "belum ada";
    netVal.setText(net);
    long netAge = s.optLong("hp_net_age_s", 0);
    netCap.setText(netAge > 0 ? (netAge + " dtk lalu") : "jaringan HP");

    int unread = s.optInt("unread", 0);
    notifVal.setText(String.valueOf(unread));
    notifCap.setText("belum dibaca");

    boolean spOn = s.optBoolean("spotify_playing", false);
    String spTitle = s.optString("spotify_title", "");
    spotifyVal.setText(!spTitle.equals("") ? spTitle : (spOn ? "playing" : "-"));
    spotifyCap.setText(spTitle.equals("") ? "Spotify" : s.optString("spotify_artist", ""));

    notifHead.setText(unread + " belum dibaca Â· " + s.optInt("messages", 0)
        + " pesan tersimpan");
    String lastFrom = s.optString("last_from", "");
    String lastText = s.optString("last_text", "");
    if (lastText.length() > 0) {
      notifLast.setText("[" + s.optString("last_src", "HP") + "] "
          + (lastFrom.length() > 0 ? lastFrom + ": " : "") + lastText);
    }

    boolean routeActive = s.optBoolean("route_active", false);
    if (routeActive) {
      navStatus.setText("Rute aktif Â· total " + fmtDist(s.optDouble("route_total", 0))
          + " Â· belok " + s.optDouble("nav_dist", 0) + " m");
    } else {
      navStatus.setText("Rute: tidak aktif");
    }

    updateMonitor();
  }

  /**
   * Kirim jam HP ke ESP32 kalau jam board masih kosong atau beda >2 menit.
   * Ini yang membuat jam tetap benar saat offline (tanpa NTP/browser).
   */
  private void syncClockIfNeeded(JSONObject s) {
    long now = System.currentTimeMillis() / 1000L;
    if (now < 1700000000L) return;
    long esp = s.optLong("epoch", 0);
    if (esp > 1700000000L && Math.abs(esp - now) < 120) return;
    long t = System.currentTimeMillis();
    if (t - lastClockSyncTry < 60000) return;
    lastClockSyncTry = t;
    apiGet("time?epoch=" + now, new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) { }
    });
  }

  private String fmtDist(double m) {
    if (m >= 1000) return String.format(Locale.US, "%.1f km", m / 1000.0);
    return String.format(Locale.US, "%.0f m", m);
  }

  private void updateMonitor() {
    if (monInfo == null) return;
    String net = currentNet();
    monInfo.setText("Baterai: " + (lastBattLevel < 0 ? "-"
        : (lastBattLevel + "%" + (lastBattChg ? " (mengisi)" : "")))
        + "\nWiFi: " + wifiSsid() + (isMochiHotspot() ? " (hotspot mochi)" : "")
        + "\nJaringan: " + net
        + "\nInternet: " + (hasInternet() ? "ada" : "tidak ada (offline)")
        + "\nAkses notifikasi: " + (notifAccessEnabled() ? "aktif" : "belum aktif"));
    if (monToggle != null)
      monToggle.setChecked(getSharedPreferences(PREFS, MODE_PRIVATE)
          .getBoolean("notif_on", true));
  }

  // ---------- aksi ----------

  private void act(String path) {
    apiGet(path, new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) {
        if (ok) {
          Toast.makeText(MainActivity.this, "ok", Toast.LENGTH_SHORT).show();
          refreshStatus();
        } else {
          Toast.makeText(MainActivity.this, "gagal: tidak tersambung",
              Toast.LENGTH_SHORT).show();
        }
      }
    });
  }

  private void moodDialog() {
    final String[] names = {"Senang", "Sedih", "Marah", "Ngantuk", "Lapar", "Netral (idle)"};
    final String[] keys  = {"senang", "sedih", "marah", "ngantuk", "lapar", "idle"};
    new AlertDialog.Builder(this)
        .setTitle("Ubah suasana mochi")
        .setItems(names, new DialogInterface.OnClickListener() {
          @Override public void onClick(DialogInterface d, int which) {
            act("mood?set=" + keys[which]);
          }
        })
        .show();
  }

  private void screenDialog() {
    new AlertDialog.Builder(this)
        .setTitle("Pilih layar OLED")
        .setItems(SCREEN_NAME, new DialogInterface.OnClickListener() {
          @Override public void onClick(DialogInterface d, int which) {
            setScreen(which);
          }
        })
        .show();
  }

  /**
   * Pindah layar OLED dengan andal.
   * /next hanya memutar layar 0..8, jadi Menu / Ubah mood / Makan dan Wajah
   * diarahkan ke endpoint khusus supaya tidak nyasar ke layar lain.
   */
  private void setScreen(int target) {
    if (target == 0) {            // Wajah
      quietScreen("menu?close=1", SCREEN_NAME[0]);
    } else if (target == 9) {     // Menu
      quietScreen("menu?open=1", SCREEN_NAME[9]);
    } else if (target == 10) {    // Ubah mood
      quietScreen("menu?pick=mood", SCREEN_NAME[10]);
    } else if (target == 11) {    // Makan
      quietScreen("feed", SCREEN_NAME[11]);
    } else {
      statusLine.setText("â— mengubah layar ke " + SCREEN_NAME[target] + "...");
      goToScreen(target, 0);
    }
  }

  private void quietScreen(String path, final String label) {
    apiGet(path, new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) {
        Toast.makeText(MainActivity.this,
            ok ? ("Layar: " + label) : "gagal mengubah layar",
            Toast.LENGTH_SHORT).show();
        refreshStatus();
      }
    });
  }

  private void goToScreen(final int target, final int guard) {
    if (guard > 16) {
      Toast.makeText(this, "Layar tidak berubah", Toast.LENGTH_SHORT).show();
      refreshStatus();
      return;
    }
    apiGet("api/status", new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) {
        if (!ok || o == null) {
          Toast.makeText(MainActivity.this, "gagal: tidak tersambung",
              Toast.LENGTH_SHORT).show();
          return;
        }
        String scr = o.optString("screen", "");
        if (scr.equals(SCREEN_KEY[target])) {
          Toast.makeText(MainActivity.this, "Layar: " + SCREEN_NAME[target],
              Toast.LENGTH_SHORT).show();
          refreshStatus();
          return;
        }
        apiGet("next", new ApiCb() {
          @Override public void done(boolean ok2, JSONObject o2, String r2) {
            goToScreen(target, guard + 1);
          }
        });
      }
    });
  }

  private void doFind() {
    String q = destInput.getText().toString().trim();
    if (q.length() == 0) {
      destResult.setText("Ketik nama tempat atau tempel link Google Maps.");
      return;
    }
    double[] ll = extractLatLng(q);
    if (ll != null) {
      foundLat = ll[0];
      foundLon = ll[1];
      foundName = "Lokasi Google Maps";
      destResult.setText("Koordinat dari link: "
          + String.format(Locale.US, "%.5f, %.5f", foundLat, foundLon)
          + "\nTekan \"Kirim ke mochi\" atau \"Navigasi GPS\".");
      return;
    }
    destResult.setText("mencari \"" + q + "\"...");
    apiGet("find?q=" + enc(q), new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) {
        if (!ok || o == null) {
          destResult.setText("gagal mencari Â· tidak tersambung");
          return;
        }
        if (o.optBoolean("ok", false)) {
          foundLat = o.optDouble("lat", Double.NaN);
          foundLon = o.optDouble("lon", Double.NaN);
          foundName = o.optString("name", destInput.getText().toString());
          destResult.setText("Ditemukan: " + foundName + "\n"
              + String.format(Locale.US, "%.5f, %.5f", foundLat, foundLon)
              + "\nTekan \"Kirim ke mochi\" atau \"Navigasi GPS\".");
        } else {
          foundLat = Double.NaN;
          destResult.setText("Tidak ketemu: " + o.optString("msg", "-"));
        }
      }
    });
  }

  /** Ambil lat,lon dari link Google Maps (mis. /@-7.6,111.3 atau !3d..!4d.. atau ?q=lat,lon). */
  private double[] extractLatLng(String s) {
    if (s == null) return null;
    String[] pats = {
        "@(-?\\d{1,3}\\.\\d+),(-?\\d{1,3}\\.\\d+)",
        "!3d(-?\\d{1,3}\\.\\d+)!4d(-?\\d{1,3}\\.\\d+)",
        "[?&](?:q|ll|query|destination|daddr|center|sll)=(-?\\d{1,3}\\.\\d+),(-?\\d{1,3}\\.\\d+)",
        "geo:(-?\\d{1,3}\\.\\d+),(-?\\d{1,3}\\.\\d+)",
        "(-?\\d{1,3}\\.\\d{3,}),\\s*(-?\\d{1,3}\\.\\d{3,})"
    };
    for (String p : pats) {
      Matcher m = Pattern.compile(p).matcher(s);
      if (m.find()) {
        try {
          double la = Double.parseDouble(m.group(1));
          double lo = Double.parseDouble(m.group(2));
          if (la >= -90 && la <= 90 && lo >= -180 && lo <= 180) return new double[]{la, lo};
        } catch (Exception ignored) {
        }
      }
    }
    return null;
  }

  // ---------- share lokasi dari Google Maps ----------

  /**
   * Menerima lokasi dari Google Maps lewat tombol "Share" (ACTION_SEND) atau
   * link geo:, lalu otomatis mengirim rutenya ke mochi. Jadi tidak perlu
   * mencari tempat lagi di dalam app.
   */
  private void handleSharedIntent(Intent it) {
    if (it == null) return;
    String action = it.getAction();
    String shared = null;
    if (Intent.ACTION_SEND.equals(action)) {
      CharSequence cs = it.getCharSequenceExtra(Intent.EXTRA_TEXT);
      if (cs != null) shared = cs.toString();
      if (shared == null) {
        CharSequence sub = it.getCharSequenceExtra(Intent.EXTRA_SUBJECT);
        if (sub != null) shared = sub.toString();
      }
    } else if (Intent.ACTION_VIEW.equals(action) && it.getData() != null) {
      shared = it.getData().toString();
    }
    if (shared == null) return;
    final String text = shared.trim();
    if (text.length() == 0 || !looksLikeMaps(text)) return;

    selectTab(2);
    destResult.setText("Menerima lokasi dari Google Maps...");

    // 1) kalau koordinat sudah ada di teks/link.
    double[] ll = extractLatLng(text);
    if (ll != null) {
      acceptSharedLocation(ll[0], ll[1]);
      return;
    }

    // 2) resolve link pendek (maps.app.goo.gl) atau cari nama lewat ESP32.
    new Thread(new Runnable() {
      @Override public void run() {
        double[] found = null;
        String url = firstUrl(text);
        if (url != null) {
          String full = resolveRedirects(url);
          if (full != null) found = extractLatLng(full);
        }
        if (found == null) {
          String name = placeName(text);
          if (name.length() > 0) found = findOnMochi(name);
        }
        final double[] f = found;
        ui.post(new Runnable() {
          @Override public void run() {
            if (f != null) {
              acceptSharedLocation(f[0], f[1]);
            } else {
              destResult.setText("Lokasi tidak terbaca. Buka Google Maps, pilih "
                  + "tempat, Share -> Mochi Dasai (link yang lebih lengkap).");
            }
          }
        });
      }
    }).start();
  }

  private void acceptSharedLocation(double lat, double lon) {
    foundLat = lat;
    foundLon = lon;
    foundName = "Google Maps";
    String coords = String.format(Locale.US, "%.5f, %.5f", lat, lon);
    if (destInput != null) destInput.setText(coords);
    destResult.setText("Dari Google Maps: " + coords + "\nMengirim rute ke mochi...");
    Toast.makeText(this, "Lokasi dari Google Maps diterima", Toast.LENGTH_SHORT).show();
    doGoto();
  }

  private static boolean looksLikeMaps(String s) {
    String l = s.toLowerCase(Locale.US);
    return l.contains("maps.app.goo.gl") || l.contains("goo.gl/maps")
        || l.contains("google.com/maps") || l.contains("maps.google.")
        || l.contains("geo:") || l.contains("!3d") || l.contains("@-")
        || l.contains("latitude") || extractLatLngStatic(s) != null;
  }

  private static double[] extractLatLngStatic(String s) {
    if (s == null) return null;
    Matcher m = Pattern.compile("(-?\\d{1,3}\\.\\d{4,}),\\s*(-?\\d{1,3}\\.\\d{4,})").matcher(s);
    if (m.find()) {
      try {
        double la = Double.parseDouble(m.group(1));
        double lo = Double.parseDouble(m.group(2));
        if (la >= -90 && la <= 90 && lo >= -180 && lo <= 180) return new double[]{la, lo};
      } catch (Exception ignored) {
      }
    }
    return null;
  }

  private static String firstUrl(String s) {
    Matcher m = Pattern.compile("https?://\\S+").matcher(s);
    return m.find() ? m.group() : null;
  }

  /** Baris pertama yang bukan URL/koordinat, dipakai untuk mencari di ESP32. */
  private static String placeName(String s) {
    String[] lines = s.split("\\r?\\n");
    for (String line : lines) {
      String t = line.trim();
      if (t.length() == 0) continue;
      if (t.startsWith("http")) continue;
      if (extractLatLngStatic(t) != null) continue;
      return t;
    }
    return "";
  }

  /** Ikuti redirect link pendek Google Maps, lalu ambil URL/koordinat final. */
  private String resolveRedirects(String url) {
    HttpURLConnection c = null;
    try {
      c = (HttpURLConnection) new URL(url).openConnection();
      c.setInstanceFollowRedirects(true);
      c.setConnectTimeout(7000);
      c.setReadTimeout(7000);
      c.setRequestProperty("User-Agent", "Mozilla/5.0 (Linux; Android) MochiDasai");
      c.getResponseCode();
      String fin = c.getURL().toString();
      if (extractLatLng(fin) != null) return fin;
      // sebagian link butuh baca body untuk menemukan URL/koordinat penuh
      BufferedReader r = new BufferedReader(new InputStreamReader(c.getInputStream(), "UTF-8"));
      StringBuilder b = new StringBuilder();
      String line;
      int n = 0;
      while ((line = r.readLine()) != null && n < 600) { b.append(line).append('\n'); ++n; }
      r.close();
      String body = b.toString();
      if (extractLatLng(body) != null) return body;
      String u2 = firstUrl(body);
      if (u2 != null && !u2.equals(url)) return u2;
      return fin;
    } catch (Exception e) {
      return null;
    } finally {
      if (c != null) c.disconnect();
    }
  }

  /** Cari koordinat lewat geocoder ESP32 (/find), dengan fallback hotspot. */
  private double[] findOnMochi(String q) {
    Fetch f = fetchAny("find?q=" + enc(q), 6000, 8000);
    if (f.ok && f.json != null && f.json.optBoolean("ok", false)) {
      double la = f.json.optDouble("lat", Double.NaN);
      double lo = f.json.optDouble("lon", Double.NaN);
      if (!Double.isNaN(la) && !Double.isNaN(lo)) return new double[]{la, lo};
    }
    return null;
  }

  /**
   * Buka navigasi GPS turn-by-turn Google Maps ke tujuan (atau ke lokasi HP).
   * Koma pada koordinat TIDAK boleh di-URL-encode (%2C), karena Google Maps
   * memakai format "q=lat,lng". Spasi diganti '+' sesuai dokumentasi.
   */
  private void startGoogleNavigation() {
    String typed = destInput.getText().toString().trim();
    if (!hasInternet()) {
      Toast.makeText(this, "Tanpa internet: peta offline Google Maps harus sudah diunduh",
          Toast.LENGTH_LONG).show();
    }

    // Kalau yang ditempel link Maps tapi belum tekan "Cari", ekstrak koordinat.
    if ((Double.isNaN(foundLat) || Double.isNaN(foundLon)) && typed.length() > 0) {
      double[] ll = extractLatLng(typed);
      if (ll != null) {
        foundLat = ll[0];
        foundLon = ll[1];
        foundName = "Lokasi Google Maps";
      }
    }

    String q;
    if (!Double.isNaN(foundLat) && !Double.isNaN(foundLon)) {
      q = foundLat + "," + foundLon;
    } else if (typed.length() > 0) {
      q = typed;
    } else {
      Location l = lastLocation();
      if (l == null) {
        Toast.makeText(this, "Ketik tujuan atau tempel link Google Maps dulu",
            Toast.LENGTH_LONG).show();
        return;
      }
      q = l.getLatitude() + "," + l.getLongitude();
    }

    String qq = mapsQ(q);
    // 1) Intent navigasi resmi Google Maps (turn-by-turn).
    if (tryStart("google.navigation:q=" + qq + "&mode=d",
        "com.google.android.apps.maps")) return;
    // 2) Tanpa package (mis. Maps Go / nama paket beda).
    if (tryStart("google.navigation:q=" + qq + "&mode=d", null)) return;
    // 3) Google Maps directions (app atau browser).
    if (tryStart("https://www.google.com/maps/dir/?api=1&destination="
        + qq + "&travelmode=driving", null)) return;
    // 4) Fallback terakhir: geo:.
    if (tryStart("geo:0,0?q=" + qq, null)) return;

    Toast.makeText(this, "Google Maps tidak tersedia di HP ini",
        Toast.LENGTH_LONG).show();
  }

  /** Coba buka URI, kembalikan true kalau ada aplikasi yang menerimanya. */
  private boolean tryStart(String uri, String pkg) {
    try {
      Intent i = new Intent(Intent.ACTION_VIEW, Uri.parse(uri));
      if (pkg != null) i.setPackage(pkg);
      startActivity(i);
      return true;
    } catch (Exception e) {
      return false;
    }
  }

  /**
   * Encode untuk parameter q Google Maps: koma dibiarkan, spasi jadi '+'.
   * (URLEncoder.encode mengubah koma jadi %2C sehingga rute gagal dibaca.)
   */
  private static String mapsQ(String s) {
    if (s == null) return "";
    String e;
    try {
      e = Uri.encode(s, ",-_.~");
    } catch (Exception ex) {
      e = Uri.encode(s);
    }
    return e.replace("%20", "+");
  }

  private void doGoto() {
    if (Double.isNaN(foundLat) || Double.isNaN(foundLon)) {
      Toast.makeText(this, "Cari tempat dulu", Toast.LENGTH_SHORT).show();
      return;
    }
    final boolean offline = !hasInternet();
    navStatus.setText(offline ? "mode offline: panah kompas..." : "menghitung rute...");
    String path = "goto?lat=" + foundLat + "&lon=" + foundLon
        + (offline ? "&nogeo=1" : "");
    apiGet(path, new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) {
        if (!ok || o == null) {
          navStatus.setText("gagal Â· tidak tersambung");
          return;
        }
        navStatus.setText(o.optBoolean("ok", false)
            ? ("Rute dikirim: " + o.optString("msg", ""))
            : ("Gagal: " + o.optString("msg", "-")));
        refreshStatus();
      }
    });
  }

  private void openMapsApp() {
    String uri;
    if (!Double.isNaN(foundLat) && !Double.isNaN(foundLon)) {
      String ll = foundLat + "," + foundLon;
      String label = Uri.encode(foundName.length() > 0 ? foundName : "Tujuan");
      uri = "geo:" + ll + "?q=" + ll + "(" + label + ")";
    } else {
      Location l = lastLocation();
      if (l != null) {
        String ll = l.getLatitude() + "," + l.getLongitude();
        uri = "geo:" + ll + "?q=" + ll;
      } else {
        uri = "geo:0,0?q=" + mapsQ(destInput.getText().toString().trim());
      }
    }
    if (!tryStart(uri, null)) {
      Toast.makeText(this, "Google Maps tidak tersedia", Toast.LENGTH_SHORT).show();
    }
  }

  // ---------- HTTP ----------

  private interface ApiCb {
    void done(boolean ok, JSONObject o, String raw);
  }

  private void apiGet(final String path, final ApiCb cb) {
    new Thread(new Runnable() {
      @Override public void run() {
        Fetch f = fetchAny(path, 4000, 5000);
        final boolean fok = f.ok;
        final JSONObject fobj = f.json;
        final String fraw = f.raw;
        ui.post(new Runnable() {
          @Override public void run() { cb.done(fok, fobj, fraw); }
        });
      }
    }).start();
  }

  private static final class Fetch {
    boolean ok;
    String raw;
    JSONObject json;
  }

  /**
   * Coba semua alamat yang mungkin, mulai dari yang terakhir berhasil.
   * Kalau hotspot mochi terdeteksi dari SSID, 192.168.4.1 dicoba lebih dulu
   * supaya mode tanpa internet tetap instan (tidak menunggu IP rumah timeout).
   */
  private Fetch fetchAny(String path, int connectMs, int readMs) {
    String primary = normalizeBase(baseUrl);
    String[] order = candidateBases(primary);
    for (int i = 0; i < order.length; ++i) {
      String base = order[i];
      int cm = (i == 0) ? connectMs : Math.min(connectMs, 2200);
      int rm = (i == 0) ? readMs : Math.min(readMs, 3200);
      Fetch f = fetchJson(base + path, cm, rm);
      if (f.ok) {
        if (!base.equals(primary)) {
          baseUrl = base;
          getSharedPreferences(PREFS, MODE_PRIVATE).edit()
              .putString(KEY_URL, base).apply();
        }
        return f;
      }
    }
    return new Fetch();
  }

  private String[] candidateBases(String primary) {
    ArrayList<String> out = new ArrayList<String>();
    boolean hotspot = isMochiHotspot();
    if (hotspot) addBase(out, DEFAULTS[2]);
    addBase(out, primary);
    if (!hotspot) addBase(out, DEFAULTS[0]);
    addBase(out, DEFAULTS[2]);
    addBase(out, DEFAULTS[1]);
    return out.toArray(new String[0]);
  }

  private static void addBase(ArrayList<String> out, String b) {
    if (b == null || b.length() == 0) return;
    String n = b.endsWith("/") ? b : b + "/";
    if (!out.contains(n)) out.add(n);
  }

  /** SSID hotspot mochi (butuh izin lokasi di Android 8+; kalau tidak ada, "-"). */
  @SuppressWarnings("deprecation")
  private String wifiSsid() {
    try {
      WifiManager wm = (WifiManager) getApplicationContext().getSystemService(WIFI_SERVICE);
      if (wm == null) return "-";
      String ssid = wm.getConnectionInfo().getSSID();
      if (ssid == null) return "-";
      ssid = ssid.replace("\"", "").trim();
      if (ssid.length() == 0 || ssid.equals("<unknown ssid>")) return "-";
      return ssid;
    } catch (Exception e) {
      return "-";
    }
  }

  private boolean isMochiHotspot() {
    if (wifiSsid().toLowerCase(Locale.US).startsWith("mochi")) return true;
    // Cadangan tanpa izin lokasi: gateway hotspot mochi selalu 192.168.4.1.
    try {
      WifiManager wm = (WifiManager) getApplicationContext().getSystemService(WIFI_SERVICE);
      DhcpInfo dh = wm == null ? null : wm.getDhcpInfo();
      if (dh != null && dh.gateway != 0 && intToIp(dh.gateway).equals("192.168.4.1")) {
        return true;
      }
    } catch (Exception ignored) {
    }
    return false;
  }

  private static String intToIp(int i) {
    return (i & 0xFF) + "." + ((i >> 8) & 0xFF) + "." + ((i >> 16) & 0xFF)
        + "." + ((i >> 24) & 0xFF);
  }

  /** Ada internet sungguhan? Hotspot mochi tanpa kuota akan false. */
  private boolean hasInternet() {
    if (Build.VERSION.SDK_INT < 23) return true;
    try {
      ConnectivityManager cm = (ConnectivityManager) getSystemService(CONNECTIVITY_SERVICE);
      if (cm == null) return false;
      Network n = cm.getActiveNetwork();
      if (n == null) return false;
      NetworkCapabilities nc = cm.getNetworkCapabilities(n);
      return nc != null
          && nc.hasCapability(NetworkCapabilities.NET_CAPABILITY_INTERNET)
          && nc.hasCapability(NetworkCapabilities.NET_CAPABILITY_VALIDATED);
    } catch (Exception e) {
      return false;
    }
  }

  private Fetch fetchJson(String url, int connectMs, int readMs) {
    Fetch f = new Fetch();
    HttpURLConnection c = null;
    try {
      c = openHttp(url);
      c.setConnectTimeout(connectMs);
      c.setReadTimeout(readMs);
      c.setRequestMethod("GET");
      int code = c.getResponseCode();
      if (code >= 200 && code < 300) {
        BufferedReader r = new BufferedReader(new InputStreamReader(c.getInputStream(), "UTF-8"));
        StringBuilder b = new StringBuilder();
        String line;
        while ((line = r.readLine()) != null) b.append(line);
        r.close();
        f.raw = b.toString();
        if (f.raw.length() > 0 && f.raw.charAt(0) == '{') f.json = new JSONObject(f.raw);
        f.ok = true;
      }
    } catch (Exception ignored) {
    } finally {
      if (c != null) c.disconnect();
    }
    return f;
  }

  /**
   * Buka koneksi ke mochi. Alamat lokal (hotspot/IP rumah/.local) dipaksa lewat
   * jaringan WiFi, supaya tetap tembus saat HP sedang memakai data seluler —
   * WiFi mochi tanpa internet sering dianggap "offline" oleh Android sehingga
   * request bisa salah diarahkan ke data seluler.
   */
  private HttpURLConnection openHttp(String url) throws Exception {
    URL u = new URL(url);
    if (isLocalHost(u.getHost())) {
      Network wifi = wifiNetwork();
      if (wifi != null) return (HttpURLConnection) wifi.openConnection(u);
    }
    return (HttpURLConnection) u.openConnection();
  }

  private Network wifiNetwork() {
    if (Build.VERSION.SDK_INT < 23) return null;
    try {
      ConnectivityManager cm = (ConnectivityManager) getSystemService(CONNECTIVITY_SERVICE);
      if (cm == null) return null;
      for (Network n : cm.getAllNetworks()) {
        NetworkCapabilities nc = cm.getNetworkCapabilities(n);
        if (nc != null && nc.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) return n;
      }
    } catch (Exception ignored) {
    }
    return null;
  }

  private static boolean isLocalHost(String host) {
    if (host == null) return false;
    String h = host.toLowerCase(Locale.US);
    if (h.equals("localhost") || h.endsWith(".local")) return true;
    if (h.startsWith("192.168.") || h.startsWith("10.")) return true;
    if (h.startsWith("169.254.")) return true;
    if (h.startsWith("172.")) {
      int dot = h.indexOf('.', 4);
      if (dot > 4) {
        try {
          int n = Integer.parseInt(h.substring(4, dot));
          if (n >= 16 && n <= 31) return true;
        } catch (Exception ignored) {
        }
      }
    }
    return false;
  }

  // ---------- baterai / jaringan ----------

  private void startBattery() {
    battHandler.removeCallbacks(battTick);
    reportBattery(false);
    battHandler.postDelayed(battTick, 10 * 60 * 1000);
  }

  private void reportBattery(boolean force) {
    Intent i;
    try {
      i = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
    } catch (Exception e) { return; }
    if (i == null) return;

    int lvl = i.getIntExtra(BatteryManager.EXTRA_LEVEL, -1);
    int scale = i.getIntExtra(BatteryManager.EXTRA_SCALE, -1);
    if (lvl < 0) return;
    if (scale > 0) lvl = Math.round(lvl * 100f / scale);

    int st = i.getIntExtra(BatteryManager.EXTRA_STATUS, -1);
    boolean chg = st == BatteryManager.BATTERY_STATUS_CHARGING
        || st == BatteryManager.BATTERY_STATUS_FULL;
    String net = currentNet();

    if (!force && lastBattLevel >= 0 && Math.abs(lvl - lastBattLevel) < 5
        && chg == lastBattChg && net.equals(lastNet)) return;
    lastBattLevel = lvl;
    lastBattChg = chg;
    lastNet = net;

    final String path = "battery?level=" + lvl
        + "&charging=" + (chg ? "1" : "0") + "&net=" + net;
    ping(path);
  }

  private void ping(final String path) {
    new Thread(new Runnable() {
      @Override public void run() {
        fetchAny(path, 4000, 4000);
      }
    }).start();
  }

  private String currentNet() {
    try {
      ConnectivityManager cm = (ConnectivityManager) getSystemService(CONNECTIVITY_SERVICE);
      if (cm == null) return "off";
      Network n = cm.getActiveNetwork();
      if (n == null) return "off";
      NetworkCapabilities nc = cm.getNetworkCapabilities(n);
      if (nc == null) return "off";
      if (nc.hasTransport(NetworkCapabilities.TRANSPORT_WIFI)) return "wifi";
      if (nc.hasTransport(NetworkCapabilities.TRANSPORT_CELLULAR)) return "data";
      if (nc.hasTransport(NetworkCapabilities.TRANSPORT_ETHERNET)) return "eth";
      if (nc.hasTransport(NetworkCapabilities.TRANSPORT_VPN)) return "vpn";
      return "on";
    } catch (Exception e) { return "off"; }
  }

  // ---------- lokasi ----------

  private void ensureLocationPermission(boolean ask) {
    if (Build.VERSION.SDK_INT < 23) return;
    if (checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) == PackageManager.PERMISSION_GRANTED
        || checkSelfPermission(Manifest.permission.ACCESS_COARSE_LOCATION) == PackageManager.PERMISSION_GRANTED) {
      return;
    }
    if (ask) {
      pendingLocation = true;
      requestPermissions(new String[]{
          Manifest.permission.ACCESS_FINE_LOCATION,
          Manifest.permission.ACCESS_COARSE_LOCATION}, REQ_LOC);
    }
  }

  private Location lastLocation() {
    try {
      LocationManager lm = (LocationManager) getSystemService(Context.LOCATION_SERVICE);
      Location best = null;
      for (String p : lm.getProviders(true)) {
        Location l = lm.getLastKnownLocation(p);
        if (l != null && (best == null || l.getTime() > best.getTime())) best = l;
      }
      return best;
    } catch (Exception e) { return null; }
  }

  private void sendPhoneLocation() {
    if (Build.VERSION.SDK_INT >= 23) {
      if (checkSelfPermission(Manifest.permission.ACCESS_FINE_LOCATION) != PackageManager.PERMISSION_GRANTED
          && checkSelfPermission(Manifest.permission.ACCESS_COARSE_LOCATION) != PackageManager.PERMISSION_GRANTED) {
        pendingLocation = true;
        requestPermissions(new String[]{
            Manifest.permission.ACCESS_FINE_LOCATION,
            Manifest.permission.ACCESS_COARSE_LOCATION}, REQ_LOC);
        return;
      }
    }

    locationDone = false;
    statusLine.setText("â— mengambil lokasi HP...");
    LocationManager lm = (LocationManager) getSystemService(Context.LOCATION_SERVICE);
    Location best = lastLocation();

    if (best != null && System.currentTimeMillis() - best.getTime() < 5 * 60 * 1000) {
      postLocation(best);
      return;
    }

    final LocationListener listener = new LocationListener() {
      @Override public void onLocationChanged(Location l) {
        if (locationDone) return;
        locationDone = true;
        postLocation(l);
      }
      @Override public void onStatusChanged(String provider, int statusCode, Bundle extras) { }
      @Override public void onProviderEnabled(String provider) { }
      @Override public void onProviderDisabled(String provider) { }
    };

    boolean asked = false;
    try {
      if (lm.isProviderEnabled(LocationManager.GPS_PROVIDER)) {
        lm.requestSingleUpdate(LocationManager.GPS_PROVIDER, listener, Looper.getMainLooper());
        asked = true;
      }
      if (lm.isProviderEnabled(LocationManager.NETWORK_PROVIDER)) {
        lm.requestSingleUpdate(LocationManager.NETWORK_PROVIDER, listener, Looper.getMainLooper());
        asked = true;
      }
    } catch (SecurityException ignored) {
    }

    if (!asked) {
      if (best != null) postLocation(best);
      else {
        statusLine.setText("â— GPS mati Â· aktifkan Lokasi HP");
        Toast.makeText(this, "Aktifkan Lokasi/GPS di HP", Toast.LENGTH_LONG).show();
      }
    }
  }

  private void postLocation(final Location l) {
    final String path = "location?lat="
        + l.getLatitude() + "&lon=" + l.getLongitude() + "&src=hp";
    new Thread(new Runnable() {
      @Override public void run() {
        Fetch f = fetchAny(path, 6000, 6000);
        final int code = f.ok ? 200 : -1;
        final int fcode = code;
        ui.post(new Runnable() {
          @Override public void run() {
            if (fcode == 200) {
              statusLine.setText("â— lokasi HP terkirim: "
                  + String.format(Locale.US, "%.5f, %.5f", l.getLatitude(), l.getLongitude()));
              Toast.makeText(MainActivity.this, "Lokasi HP dikirim ke mochi",
                  Toast.LENGTH_SHORT).show();
            } else {
              statusLine.setText("â— gagal kirim lokasi");
            }
          }
        });
      }
    }).start();
  }

  // ---------- notifikasi ----------

  private boolean notifAccessEnabled() {
    try {
      String flat = Settings.Secure.getString(getContentResolver(),
          "enabled_notification_listeners");
      return flat != null && flat.contains(getPackageName());
    } catch (Exception e) { return false; }
  }

  private void openNotifAccess() {
    Toast.makeText(this, "Aktifkan \"Mochi Dasai\" di daftar akses notifikasi",
        Toast.LENGTH_LONG).show();
    try {
      startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS));
    } catch (Exception e) {
      Toast.makeText(this, "Buka Setelan > Notifikasi > Akses notifikasi",
          Toast.LENGTH_LONG).show();
    }
  }

  private void openWifiSettings() {
    Toast.makeText(this, "Pilih \"mochi-dasai\", lalu pilih Tetap sambung / Stay connected",
        Toast.LENGTH_LONG).show();
    try {
      if (Build.VERSION.SDK_INT >= 29) {
        startActivity(new Intent(Settings.Panel.ACTION_WIFI));
      } else {
        startActivity(new Intent(Settings.ACTION_WIFI_SETTINGS));
      }
    } catch (Exception e) {
      try {
        startActivity(new Intent(Settings.ACTION_WIFI_SETTINGS));
      } catch (Exception ignored) {
        Toast.makeText(this, "Buka Setelan > WiFi > mochi-dasai", Toast.LENGTH_LONG).show();
      }
    }
  }

  /** Notifikasi terakhir yang diteruskan service (disimpan lokal). */
  private void renderRecentNotifs() {
    if (notifList == null) return;
    notifList.removeAllViews();
    String data = getSharedPreferences(PREFS, MODE_PRIVATE).getString(KEY_RECENT, "");
    if (data == null || data.trim().length() == 0) {
      TextView e = text("Belum ada notifikasi diteruskan dari HP ini.", 13, MUTED);
      e.setPadding(0, dp(8), 0, 0);
      notifList.addView(e);
      return;
    }
    String[] rows = data.split("\n");
    int n = 0;
    for (int i = rows.length - 1; i >= 0 && n < 40; --i, ++n) {
      String[] f = rows[i].split("\u001F", -1);
      if (f.length < 3) continue;
      LinearLayout row = new LinearLayout(this);
      row.setOrientation(LinearLayout.VERTICAL);
      row.setBackground(cardBg(14));
      row.setPadding(dp(14), dp(10), dp(14), dp(10));

      TextView head = text(f[0] + " Â· " + f[1], 12, accent);
      head.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
      row.addView(head);

      TextView body = text(f[2], 13, TEXT);
      body.setPadding(0, dp(3), 0, 0);
      row.addView(body);

      LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
          ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
      lp.topMargin = dp(6);
      notifList.addView(row, lp);
    }
  }

  private void clearLocalNotifs() {
    getSharedPreferences(PREFS, MODE_PRIVATE).edit().remove(KEY_RECENT).apply();
    renderRecentNotifs();
  }

  // ---------- alamat ----------

  private void showAddressDialog() {
    final EditText et = new EditText(this);
    et.setInputType(InputType.TYPE_CLASS_TEXT | InputType.TYPE_TEXT_VARIATION_URI);
    et.setText(baseUrl);
    et.setSelectAllOnFocus(true);
    et.setPadding(dp(16), dp(8), dp(16), dp(8));

    new AlertDialog.Builder(this)
        .setTitle("Alamat mochi dasai")
        .setMessage("WiFi rumah: http://192.168.1.50/\n"
                  + "Hotspot mochi: http://192.168.4.1/\n"
                  + "Atau http://mochi-01.local/")
        .setView(et)
        .setPositiveButton("Simpan", new DialogInterface.OnClickListener() {
          @Override public void onClick(DialogInterface d, int w) {
            baseUrl = normalize(et.getText().toString());
            getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                .putString(KEY_URL, baseUrl).apply();
            statusLine.setText("â— menyambung ke " + baseUrl);
            refreshStatus();
          }
        })
        .setNeutralButton("Hotspot", new DialogInterface.OnClickListener() {
          @Override public void onClick(DialogInterface d, int w) {
            baseUrl = DEFAULTS[2];
            getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                .putString(KEY_URL, baseUrl).apply();
            statusLine.setText("â— menyambung ke " + baseUrl);
            refreshStatus();
          }
        })
        .setNegativeButton("Batal", null)
        .show();
  }

  private String normalize(String raw) {
    String u = raw == null ? "" : raw.trim();
    if (u.length() == 0) return DEFAULTS[0];
    if (!u.startsWith("http://") && !u.startsWith("https://")) u = "http://" + u;
    if (!u.endsWith("/")) u += "/";
    return u;
  }

  private String normalizeBase(String u) {
    return u.endsWith("/") ? u : u + "/";
  }

  private static String enc(String s) {
    try { return URLEncoder.encode(s, "UTF-8"); } catch (Exception e) { return ""; }
  }

  private int dynamicAccent() {
    if (Build.VERSION.SDK_INT >= 31) {
      try { return getColor(android.R.color.system_accent1_200); }
      catch (Exception ignored) { }
    }
    return ACCENT;
  }

  // ---------- ikon vektor navbar ----------

  /** Ikon garis sederhana untuk navbar (tanpa resource drawable). */
  private static final class IconView extends View {
    private static final int HOME = 0, BELL = 1, NAV = 2, PHONE = 3;
    private final int type;
    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final Path path = new Path();
    private int color = 0xFF9AA0A6;

    IconView(Context c, int type) {
      super(c);
      this.type = type;
      paint.setStyle(Paint.Style.STROKE);
      paint.setStrokeCap(Paint.Cap.ROUND);
      paint.setStrokeJoin(Paint.Join.ROUND);
      paint.setStrokeWidth(2f);
    }

    void setColor(int c) {
      color = c;
      invalidate();
    }

    @Override protected void onDraw(Canvas canvas) {
      float w = getWidth(), h = getHeight();
      if (w <= 0 || h <= 0) return;
      canvas.save();
      canvas.scale(w / 24f, h / 24f);
      paint.setColor(color);
      path.reset();
      switch (type) {
        case HOME:
          path.moveTo(4, 11); path.lineTo(12, 4); path.lineTo(20, 11);
          path.moveTo(6, 9.5f); path.lineTo(6, 20); path.lineTo(18, 20); path.lineTo(18, 9.5f);
          path.moveTo(10, 20); path.lineTo(10, 15); path.lineTo(14, 15); path.lineTo(14, 20);
          canvas.drawPath(path, paint);
          break;
        case BELL:
          path.moveTo(5, 17); path.lineTo(19, 17);
          path.moveTo(7, 17); path.lineTo(7, 11);
          path.cubicTo(7, 7.7f, 9.2f, 6, 12, 6);
          path.cubicTo(14.8f, 6, 17, 7.7f, 17, 11);
          path.lineTo(17, 17);
          path.moveTo(12, 4); path.lineTo(12, 6);
          canvas.drawPath(path, paint);
          path.reset();
          path.moveTo(10.5f, 19.4f);
          path.quadTo(12, 21, 13.5f, 19.4f);
          canvas.drawPath(path, paint);
          break;
        case NAV:
          path.moveTo(4, 11); path.lineTo(20, 4); path.lineTo(14, 20);
          path.lineTo(11.5f, 13.5f); path.close();
          canvas.drawPath(path, paint);
          break;
        case PHONE:
        default:
          canvas.drawRoundRect(new RectF(7, 3, 17, 21), 2, 2, paint);
          path.moveTo(10.5f, 17.5f); path.lineTo(13.5f, 17.5f);
          canvas.drawPath(path, paint);
          break;
      }
      canvas.restore();
    }
  }

  // ---------- lifecycle ----------

  @Override
  public void onRequestPermissionsResult(int req, String[] perms, int[] res) {
    super.onRequestPermissionsResult(req, perms, res);
    if (req != REQ_LOC) return;
    boolean ok = false;
    for (int r : res) if (r == PackageManager.PERMISSION_GRANTED) ok = true;
    if (pendingLocation && ok) {
      pendingLocation = false;
      sendPhoneLocation();
    } else if (pendingLocation) {
      pendingLocation = false;
      Toast.makeText(this, "Izin lokasi ditolak", Toast.LENGTH_LONG).show();
    }
  }

  @Override
  public void onBackPressed() {
    if (tab != 0) selectTab(0);
    else super.onBackPressed();
  }

  /** Share lokasi dari Google Maps saat app sudah terbuka (activity di depan). */
  @Override
  protected void onNewIntent(Intent intent) {
    super.onNewIntent(intent);
    setIntent(intent);
    handleSharedIntent(intent);
  }

  @Override
  protected void onResume() {
    super.onResume();
    alive = true;
    startBattery();
    refreshStatus();
    pollHandler.removeCallbacks(pollTick);
    pollHandler.postDelayed(pollTick, 5000);
  }

  @Override
  protected void onPause() {
    alive = false;
    pollHandler.removeCallbacks(pollTick);
    battHandler.removeCallbacks(battTick);
    super.onPause();
  }
}
