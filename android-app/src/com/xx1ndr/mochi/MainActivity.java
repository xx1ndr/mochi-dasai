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
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.RippleDrawable;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.view.Window;
import android.widget.CheckBox;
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
import java.util.Date;
import java.util.Locale;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

/**
 * Mochi Dasai - app native (tanpa WebView).
 * Bicara langsung ke API ESP32: /api/status, /next, /feed, /mood, /clear,
 * /find, /goto, /battery, /location, /notify.
 * Tab: Beranda, Notif, Navigasi, Monitor.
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
  private static final int BG      = 0xFF101114;
  private static final int SURFACE = 0xFF17181B;
  private static final int CHIP    = 0xFF23252B;
  private static final int ACCENT  = 0xFF3DDC97;
  private static final int TEXT    = 0xFFE3E3E3;
  private static final int MUTED   = 0xFF9AA0A6;

  private int accent = ACCENT;
  private String baseUrl = DEFAULTS[0];

  // Navigasi tab.
  private FrameLayout pages;
  private final LinearLayout[] pageViews = new LinearLayout[4];
  private final TextView[] tabViews = new TextView[4];
  private int tab = 0;

  // Beranda.
  private TextView statusLine;
  private TextView clockTv, moodTv, weatherTv, dateTv;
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

  private final Runnable pollTick = new Runnable() {
    @Override public void run() {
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

    LinearLayout root = new LinearLayout(this);
    root.setOrientation(LinearLayout.VERTICAL);
    root.setBackgroundColor(BG);

    // Header.
    LinearLayout header = new LinearLayout(this);
    header.setOrientation(LinearLayout.VERTICAL);
    header.setPadding(dp(20), dp(14), dp(20), dp(4));

    TextView title = new TextView(this);
    title.setText("Mochi Dasai");
    title.setTextSize(26);
    title.setTextColor(TEXT);
    title.setLetterSpacing(0.01f);
    title.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
    header.addView(title);

    statusLine = new TextView(this);
    statusLine.setTextSize(12);
    statusLine.setTextColor(MUTED);
    statusLine.setSingleLine(true);
    statusLine.setEllipsize(android.text.TextUtils.TruncateAt.END);
    statusLine.setPadding(0, dp(2), 0, 0);
    statusLine.setText("menyambung ke " + baseUrl);
    header.addView(statusLine);
    root.addView(header, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

    pages = new FrameLayout(this);
    root.addView(pages, new LinearLayout.LayoutParams(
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

    // Bottom navigation.
    LinearLayout nav = new LinearLayout(this);
    nav.setOrientation(LinearLayout.HORIZONTAL);
    nav.setBackgroundColor(SURFACE);
    nav.setPadding(dp(8), dp(6), dp(8), dp(6));
    String[] labels = {"Beranda", "Notif", "Navigasi", "Monitor"};
    for (int i = 0; i < labels.length; ++i) {
      final int idx = i;
      TextView t = new TextView(this);
      t.setText(labels[i]);
      t.setTextSize(12);
      t.setGravity(Gravity.CENTER);
      t.setPadding(0, dp(9), 0, dp(9));
      t.setClickable(true);
      t.setFocusable(true);
      t.setOnClickListener(new View.OnClickListener() {
        @Override public void onClick(View v) { selectTab(idx); }
      });
      tabViews[i] = t;
      nav.addView(t, new LinearLayout.LayoutParams(0,
          ViewGroup.LayoutParams.WRAP_CONTENT, 1f));
    }
    root.addView(nav, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

    setContentView(root);
    selectTab(0);

    if (Build.VERSION.SDK_INT >= 23) ensureLocationPermission(false);
    startBattery();
  }

  // ---------- halaman ----------

  private LinearLayout scrollPage() {
    ScrollView sc = new ScrollView(this);
    LinearLayout box = new LinearLayout(this);
    box.setOrientation(LinearLayout.VERTICAL);
    box.setPadding(dp(20), dp(8), dp(20), dp(20));
    sc.addView(box);
    // dibungkus FrameLayout agar seragam dengan pageViews[]
    LinearLayout holder = new LinearLayout(this);
    holder.setOrientation(LinearLayout.VERTICAL);
    holder.addView(sc, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT));
    // simpan referensi box lewat tag
    holder.setTag(box);
    return holder;
  }

  private LinearLayout buildHomePage() {
    LinearLayout holder = scrollPage();
    LinearLayout box = (LinearLayout) holder.getTag();

    // Hero card: jam + mood + cuaca.
    LinearLayout hero = card(SURFACE, 24, 20);
    clockTv = new TextView(this);
    clockTv.setText("--:--");
    clockTv.setTextSize(46);
    clockTv.setTextColor(TEXT);
    clockTv.setTypeface(Typeface.create("sans-serif-light", Typeface.NORMAL));
    hero.addView(clockTv);

    dateTv = new TextView(this);
    dateTv.setTextSize(12);
    dateTv.setTextColor(MUTED);
    dateTv.setText("-");
    hero.addView(dateTv);

    moodTv = new TextView(this);
    moodTv.setTextSize(15);
    moodTv.setTextColor(TEXT);
    moodTv.setPadding(0, dp(10), 0, 0);
    moodTv.setText("Suasana: -");
    hero.addView(moodTv);

    weatherTv = new TextView(this);
    weatherTv.setTextSize(14);
    weatherTv.setTextColor(MUTED);
    weatherTv.setText("Cuaca: -");
    hero.addView(weatherTv);
    box.addView(hero);

    // Grid 2x2.
    LinearLayout row1 = new LinearLayout(this);
    row1.setOrientation(LinearLayout.HORIZONTAL);
    row1.setPadding(0, dp(12), 0, 0);
    LinearLayout tBatt = tile("Baterai HP");
    battVal = (TextView) tBatt.getTag();
    battCap = (TextView) tBatt.getChildAt(((LinearLayout) tBatt).getChildCount() - 1);
    row1.addView(tBatt, weight());
    LinearLayout tNet = tile("Jaringan HP");
    netVal = (TextView) tNet.getTag();
    netCap = (TextView) tNet.getChildAt(((LinearLayout) tNet).getChildCount() - 1);
    row1.addView(tNet, weight());
    box.addView(row1);

    LinearLayout row2 = new LinearLayout(this);
    row2.setOrientation(LinearLayout.HORIZONTAL);
    row2.setPadding(0, dp(12), 0, 0);
    LinearLayout tNotif = tile("Notifikasi");
    notifVal = (TextView) tNotif.getTag();
    notifCap = (TextView) tNotif.getChildAt(((LinearLayout) tNotif).getChildCount() - 1);
    row2.addView(tNotif, weight());
    LinearLayout tSp = tile("Spotify");
    spotifyVal = (TextView) tSp.getTag();
    spotifyCap = (TextView) tSp.getChildAt(((LinearLayout) tSp).getChildCount() - 1);
    row2.addView(tSp, weight());
    box.addView(row2);

    // Aksi cepat.
    TextView actLabel = new TextView(this);
    actLabel.setText("Aksi cepat");
    actLabel.setTextSize(13);
    actLabel.setTextColor(MUTED);
    actLabel.setPadding(0, dp(20), 0, dp(8));
    box.addView(actLabel);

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
      @Override public void onClick(View v) { act("refresh"); }
    }));
    chips.addView(chip("Suasana", new View.OnClickListener() {
      @Override public void onClick(View v) { moodDialog(); }
    }));
    chips.addView(chip("Tampilan", new View.OnClickListener() {
      @Override public void onClick(View v) { nextScreenDialog(); }
    }));
    hs.addView(chips);
    box.addView(hs);

    return holder;
  }

  private LinearLayout buildNotifPage() {
    LinearLayout holder = scrollPage();
    LinearLayout box = (LinearLayout) holder.getTag();

    TextView h = new TextView(this);
    h.setText("Notifikasi masuk");
    h.setTextSize(20);
    h.setTextColor(TEXT);
    box.addView(h);

    notifHead = new TextView(this);
    notifHead.setTextSize(13);
    notifHead.setTextColor(MUTED);
    notifHead.setPadding(0, dp(4), 0, dp(12));
    notifHead.setText("memuat...");
    box.addView(notifHead);

    notifLast = new TextView(this);
    notifLast.setTextSize(14);
    notifLast.setTextColor(TEXT);
    notifLast.setPadding(dp(16), dp(14), dp(16), dp(14));
    notifLast.setBackground(bg(CHIP, 18));
    notifLast.setText("Belum ada notifikasi.");
    box.addView(notifLast);

    LinearLayout tools = new LinearLayout(this);
    tools.setOrientation(LinearLayout.HORIZONTAL);
    tools.setPadding(0, dp(12), 0, dp(6));
    tools.addView(chip("Hapus di mochi", new View.OnClickListener() {
      @Override public void onClick(View v) { act("clear"); clearLocalNotifs(); }
    }));
    tools.addView(chip("Muat ulang", new View.OnClickListener() {
      @Override public void onClick(View v) { refreshStatus(); }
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

    TextView h = new TextView(this);
    h.setText("Navigasi ke mochi");
    h.setTextSize(20);
    h.setTextColor(TEXT);
    box.addView(h);

    TextView p = new TextView(this);
    p.setTextSize(13);
    p.setTextColor(MUTED);
    p.setText("Cari tempat, lalu kirim rute ke layar mochi. Tombol Google Maps memakai GPS HP.");
    p.setPadding(0, dp(4), 0, dp(12));
    box.addView(p);

    destInput = new EditText(this);
    destInput.setHint("Nama tempat / alamat");
    destInput.setHintTextColor(MUTED);
    destInput.setTextColor(TEXT);
    destInput.setSingleLine(true);
    destInput.setInputType(InputType.TYPE_CLASS_TEXT);
    destInput.setBackground(bg(CHIP, 16));
    destInput.setPadding(dp(16), dp(12), dp(16), dp(12));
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

    destResult = new TextView(this);
    destResult.setTextSize(13);
    destResult.setTextColor(MUTED);
    destResult.setPadding(0, dp(12), 0, dp(4));
    destResult.setText("Tujuan belum dipilih.");
    box.addView(destResult);

    navStatus = new TextView(this);
    navStatus.setTextSize(13);
    navStatus.setTextColor(TEXT);
    navStatus.setPadding(dp(16), dp(12), dp(16), dp(12));
    navStatus.setBackground(bg(CHIP, 16));
    navStatus.setText("Rute: -");
    box.addView(navStatus);

    // Navigasi turn-by-turn di HP lewat Google Maps (GPS HP).
    TextView gmaps = button("Navigasi GPS · Google Maps", new View.OnClickListener() {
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

    TextView h = new TextView(this);
    h.setText("Monitor HP");
    h.setTextSize(20);
    h.setTextColor(TEXT);
    box.addView(h);

    monInfo = new TextView(this);
    monInfo.setTextSize(14);
    monInfo.setTextColor(TEXT);
    monInfo.setLineSpacing(dp(3), 1f);
    monInfo.setPadding(dp(16), dp(14), dp(16), dp(14));
    monInfo.setBackground(bg(CHIP, 18));
    monInfo.setText("Baterai: -\nJaringan: -\nAkses notifikasi: -");
    LinearLayout.LayoutParams mlp = new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    mlp.topMargin = dp(12);
    box.addView(monInfo, mlp);

    monToggle = new CheckBox(this);
    monToggle.setText("Teruskan notifikasi ke mochi");
    monToggle.setTextColor(TEXT);
    monToggle.setTextSize(14);
    monToggle.setPadding(0, dp(12), 0, 0);
    monToggle.setChecked(getSharedPreferences(PREFS, MODE_PRIVATE)
        .getBoolean("notif_on", true));
    monToggle.setOnCheckedChangeListener(new android.widget.CompoundButton.OnCheckedChangeListener() {
      @Override public void onCheckedChanged(android.widget.CompoundButton b, boolean checked) {
        getSharedPreferences(PREFS, MODE_PRIVATE).edit()
            .putBoolean("notif_on", checked).apply();
      }
    });
    box.addView(monToggle);

    TextView hint = new TextView(this);
    hint.setTextSize(12);
    hint.setTextColor(MUTED);
    hint.setPadding(0, dp(6), 0, dp(12));
    hint.setText("Notifikasi WhatsApp/Telegram/aplikasi lain diteruskan otomatis setelah "
        + "izin diberikan. Hanya notifikasi baru yang dikirim.");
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

    TextView ver = new TextView(this);
    ver.setTextSize(11);
    ver.setTextColor(MUTED);
    ver.setPadding(0, dp(18), 0, 0);
    ver.setText("Mochi Dasai native · ESP32-C3");
    box.addView(ver);

    return holder;
  }

  // ---------- komponen ----------

  private LinearLayout card(int color, int radius, int pad) {
    LinearLayout c = new LinearLayout(this);
    c.setOrientation(LinearLayout.VERTICAL);
    c.setBackground(bg(color, radius));
    c.setPadding(dp(pad), dp(pad), dp(pad), dp(pad));
    return c;
  }

  private LinearLayout tile(String caption) {
    LinearLayout t = new LinearLayout(this);
    t.setOrientation(LinearLayout.VERTICAL);
    t.setBackground(bg(CHIP, 18));
    t.setPadding(dp(16), dp(14), dp(16), dp(14));

    TextView v = new TextView(this);
    v.setTextSize(22);
    v.setTextColor(TEXT);
    v.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
    v.setText("-");
    t.addView(v);

    TextView c = new TextView(this);
    c.setTextSize(11);
    c.setTextColor(MUTED);
    c.setText(caption);
    t.addView(c);

    t.setTag(v);
    return t;
  }

  private TextView chip(String label, View.OnClickListener l) {
    TextView t = new TextView(this);
    t.setText(label);
    t.setTextSize(13);
    t.setTextColor(accent);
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
    TextView t = new TextView(this);
    t.setText(label);
    t.setTextSize(13);
    t.setTextColor(BG);
    t.setGravity(Gravity.CENTER);
    t.setPadding(dp(10), dp(13), dp(10), dp(13));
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

  private GradientDrawable bg(int color, int radiusDp) {
    return rounded(color, radiusDp);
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

  private void selectTab(int idx) {
    tab = idx;
    for (int i = 0; i < 4; ++i) {
      pageViews[i].setVisibility(i == idx ? View.VISIBLE : View.GONE);
      boolean on = i == idx;
      tabViews[i].setTextColor(on ? BG : MUTED);
      tabViews[i].setBackground(on ? bg(accent, 20) : null);
    }
    if (idx == 1) renderRecentNotifs();
    if (idx == 3) updateMonitor();
  }

  // ---------- status ----------

  private void refreshStatus() {
    apiGet("api/status", new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) {
        if (!ok || o == null) {
          statusLine.setText("tidak tersambung · " + baseUrl);
          return;
        }
        statusLine.setText("tersambung · " + baseUrl);
        applyStatus(o);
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
    moodTv.setText("Suasana: " + (mood.length() > 0 ? mood : "-")
        + "  ·  layar: " + s.optString("screen", "-"));

    JSONObject wx = s.optJSONObject("weather");
    if (wx != null && wx.optBoolean("valid", false)) {
      weatherTv.setText(wx.optString("text", "-") + "  "
          + wx.optDouble("temp", 0) + "°C  ·  " + wx.optInt("rh", 0) + "%");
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

    notifHead.setText(unread + " belum dibaca · " + s.optInt("messages", 0)
        + " pesan tersimpan");
    String lastFrom = s.optString("last_from", "");
    String lastText = s.optString("last_text", "");
    if (lastText.length() > 0) {
      notifLast.setText("[" + s.optString("last_src", "HP") + "] "
          + (lastFrom.length() > 0 ? lastFrom + ": " : "") + lastText);
    }

    boolean routeActive = s.optBoolean("route_active", false);
    if (routeActive) {
      navStatus.setText("Rute aktif · total " + fmtDist(s.optDouble("route_total", 0))
          + " · belok " + s.optDouble("nav_dist", 0) + " m");
    } else {
      navStatus.setText("Rute: tidak aktif");
    }

    updateMonitor();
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
        + "\nJaringan: " + net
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

  private void nextScreenDialog() {
    final String[] names = {"Wajah", "Jam", "Navigasi", "Cuaca", "Notif", "Spotify",
        "Lirik", "Sistem", "Monitor HP", "Menu", "Ubah mood", "Makan"};
    // Kirim /next berkali-kali hingga sampai layar yang dipilih.
    new AlertDialog.Builder(this)
        .setTitle("Pilih layar OLED")
        .setItems(names, new DialogInterface.OnClickListener() {
          @Override public void onClick(DialogInterface d, int which) {
            goToScreen(which, 0);
          }
        })
        .show();
  }

  private void goToScreen(final int target, final int guard) {
    if (guard > 12) return;
    apiGet("api/status", new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) {
        if (!ok || o == null) return;
        String scr = o.optString("screen", "");
        String want = new String[]{"wajah", "jam", "navigasi", "cuaca", "notif",
            "spotify", "lirik", "sistem", "monitor hp", "menu", "ubah mood", "makan"}[target];
        if (scr.equals(want)) return;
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
    // Kalau yang ditempel link/belasan Google Maps, ambil koordinatnya langsung.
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
          destResult.setText("gagal mencari · tidak tersambung");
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
        "[?&]q=(-?\\d{1,3}\\.\\d+),(-?\\d{1,3}\\.\\d+)",
        "[?&]ll=(-?\\d{1,3}\\.\\d+),(-?\\d{1,3}\\.\\d+)",
        "!3d(-?\\d{1,3}\\.\\d+)!4d(-?\\d{1,3}\\.\\d+)"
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

  /** Buka navigasi GPS turn-by-turn Google Maps ke tujuan (atau ke lokasi HP). */
  private void startGoogleNavigation() {
    String q;
    if (!Double.isNaN(foundLat) && !Double.isNaN(foundLon)) {
      q = foundLat + "," + foundLon;
    } else {
      String typed = destInput.getText().toString().trim();
      if (typed.length() > 0) {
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
    }
    // 1) Intent navigasi resmi Google Maps (turn-by-turn).
    try {
      Intent i = new Intent(Intent.ACTION_VIEW,
          Uri.parse("google.navigation:q=" + enc(q) + "&mode=d"));
      i.setPackage("com.google.android.apps.maps");
      startActivity(i);
      return;
    } catch (Exception ignored) {
    }
    // 2) Fallback: buka aplikasi Maps umum.
    try {
      startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse("geo:0,0?q=" + enc(q))));
      return;
    } catch (Exception ignored) {
    }
    // 3) Fallback terakhir: Google Maps di browser.
    try {
      startActivity(new Intent(Intent.ACTION_VIEW,
          Uri.parse("https://www.google.com/maps/dir/?api=1&destination=" + enc(q))));
    } catch (Exception e) {
      Toast.makeText(this, "Google Maps tidak tersedia", Toast.LENGTH_SHORT).show();
    }
  }

  private void doGoto() {
    if (Double.isNaN(foundLat) || Double.isNaN(foundLon)) {
      Toast.makeText(this, "Cari tempat dulu", Toast.LENGTH_SHORT).show();
      return;
    }
    navStatus.setText("menghitung rute...");
    apiGet("goto?lat=" + foundLat + "&lon=" + foundLon, new ApiCb() {
      @Override public void done(boolean ok, JSONObject o, String raw) {
        if (!ok || o == null) {
          navStatus.setText("gagal · tidak tersambung");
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
    try {
      String uri;
      if (!Double.isNaN(foundLat) && !Double.isNaN(foundLon)) {
        uri = "geo:" + foundLat + "," + foundLon + "?q=" + foundLat + "," + foundLon
            + "(" + enc(foundName.length() > 0 ? foundName : "Tujuan") + ")";
      } else {
        Location l = lastLocation();
        if (l != null) uri = "geo:" + l.getLatitude() + "," + l.getLongitude()
            + "?q=" + l.getLatitude() + "," + l.getLongitude();
        else uri = "geo:0,0?q=" + enc(destInput.getText().toString().trim());
      }
      startActivity(new Intent(Intent.ACTION_VIEW, android.net.Uri.parse(uri)));
    } catch (Exception e) {
      Toast.makeText(this, "Google Maps tidak tersedia", Toast.LENGTH_SHORT).show();
    }
  }

  // ---------- HTTP ----------

  private interface ApiCb {
    void done(boolean ok, JSONObject o, String raw);
  }

  private void apiGet(final String path, final ApiCb cb) {
    final String url = normalizeBase(baseUrl) + path;
    new Thread(new Runnable() {
      @Override public void run() {
        boolean ok = false;
        JSONObject obj = null;
        String raw = null;
        HttpURLConnection c = null;
        try {
          c = (HttpURLConnection) new URL(url).openConnection();
          c.setConnectTimeout(5000);
          c.setReadTimeout(6000);
          c.setRequestMethod("GET");
          int code = c.getResponseCode();
          if (code >= 200 && code < 300) {
            BufferedReader r = new BufferedReader(new InputStreamReader(c.getInputStream(), "UTF-8"));
            StringBuilder b = new StringBuilder();
            String line;
            while ((line = r.readLine()) != null) b.append(line);
            r.close();
            raw = b.toString();
            if (raw.length() > 0 && raw.charAt(0) == '{') obj = new JSONObject(raw);
            ok = true;
          }
        } catch (Exception ignored) {
        } finally {
          if (c != null) c.disconnect();
        }
        final boolean fok = ok;
        final JSONObject fobj = obj;
        final String fraw = raw;
        ui.post(new Runnable() {
          @Override public void run() { cb.done(fok, fobj, fraw); }
        });
      }
    }).start();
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

    final String url = normalizeBase(baseUrl) + "battery?level=" + lvl
        + "&charging=" + (chg ? "1" : "0") + "&net=" + net;
    ping(url);
  }

  private void ping(final String url) {
    new Thread(new Runnable() {
      @Override public void run() {
        HttpURLConnection c = null;
        try {
          c = (HttpURLConnection) new URL(url).openConnection();
          c.setConnectTimeout(4000);
          c.setReadTimeout(4000);
          c.getResponseCode();
        } catch (Exception ignored) {
        } finally { if (c != null) c.disconnect(); }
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
    statusLine.setText("mengambil lokasi HP...");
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
        statusLine.setText("GPS mati · aktifkan Lokasi HP");
        Toast.makeText(this, "Aktifkan Lokasi/GPS di HP", Toast.LENGTH_LONG).show();
      }
    }
  }

  private void postLocation(final Location l) {
    final String url = normalizeBase(baseUrl) + "location?lat="
        + l.getLatitude() + "&lon=" + l.getLongitude() + "&src=hp";
    new Thread(new Runnable() {
      @Override public void run() {
        int code = -1;
        try {
          HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
          c.setConnectTimeout(6000);
          c.setReadTimeout(6000);
          code = c.getResponseCode();
          c.disconnect();
        } catch (Exception ignored) {
        }
        final int fcode = code;
        ui.post(new Runnable() {
          @Override public void run() {
            if (fcode == 200) {
              statusLine.setText("lokasi HP terkirim: "
                  + String.format(Locale.US, "%.5f, %.5f", l.getLatitude(), l.getLongitude()));
              Toast.makeText(MainActivity.this, "Lokasi HP dikirim ke mochi",
                  Toast.LENGTH_SHORT).show();
            } else {
              statusLine.setText("gagal kirim lokasi");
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

  /** Notifikasi terakhir yang diteruskan service (disimpan lokal). */
  private void renderRecentNotifs() {
    if (notifList == null) return;
    notifList.removeAllViews();
    String data = getSharedPreferences(PREFS, MODE_PRIVATE).getString(KEY_RECENT, "");
    if (data == null || data.trim().length() == 0) {
      TextView e = new TextView(this);
      e.setText("Belum ada notifikasi diteruskan dari HP ini.");
      e.setTextSize(13);
      e.setTextColor(MUTED);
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
      row.setBackground(bg(CHIP, 14));
      row.setPadding(dp(14), dp(10), dp(14), dp(10));

      TextView head = new TextView(this);
      head.setTextSize(12);
      head.setTextColor(accent);
      head.setText(f[0] + " · " + f[1]);
      row.addView(head);

      TextView body = new TextView(this);
      body.setTextSize(13);
      body.setTextColor(TEXT);
      body.setText(f[2]);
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
            statusLine.setText("menyambung ke " + baseUrl);
            refreshStatus();
          }
        })
        .setNeutralButton("Hotspot", new DialogInterface.OnClickListener() {
          @Override public void onClick(DialogInterface d, int w) {
            baseUrl = DEFAULTS[2];
            getSharedPreferences(PREFS, MODE_PRIVATE).edit()
                .putString(KEY_URL, baseUrl).apply();
            statusLine.setText("menyambung ke " + baseUrl);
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
