package com.xx1ndr.mochi;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.ColorStateList;
import android.graphics.Color;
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
import android.provider.Settings;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Bundle;
import android.os.Handler;
import android.os.Looper;
import android.text.InputType;
import android.view.Gravity;
import android.view.View;
import android.view.ViewGroup;
import android.webkit.GeolocationPermissions;
import android.webkit.PermissionRequest;
import android.webkit.WebChromeClient;
import android.webkit.WebResourceError;
import android.webkit.WebResourceRequest;
import android.webkit.WebResourceResponse;
import android.webkit.WebSettings;
import android.webkit.WebView;
import android.webkit.WebViewClient;
import android.widget.CheckBox;
import android.widget.EditText;
import android.widget.HorizontalScrollView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.TextView;
import android.widget.Toast;

import java.net.HttpURLConnection;
import java.net.URL;

public class MainActivity extends Activity {
  private static final String PREFS = "mochi";
  private static final String KEY_URL = "base_url";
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

  private WebView web;
  private ProgressBar bar;
  private TextView status;
  private int accent = ACCENT;
  private String baseUrl = DEFAULTS[0];
  private boolean usingDefault = true;
  private int defaultTry = 0;
  private boolean connected = false;
  private boolean pendingLocation = false;
  private boolean locationDone = false;

  private final Handler battHandler = new Handler(Looper.getMainLooper());
  private int lastBattLevel = -1;
  private boolean lastBattChg = false;
  private String lastNet = "off";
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
    getWindow().setStatusBarColor(BG);
    getWindow().setNavigationBarColor(BG);
    if (Build.VERSION.SDK_INT >= 29)
      getWindow().setNavigationBarContrastEnforced(false);

    LinearLayout root = new LinearLayout(this);
    root.setOrientation(LinearLayout.VERTICAL);
    root.setBackgroundColor(BG);

    // Header ala Pixel OS: judul besar, status kecil, lalu baris chip pil.
    LinearLayout header = new LinearLayout(this);
    header.setOrientation(LinearLayout.VERTICAL);
    header.setPadding(dp(20), dp(14), dp(20), dp(6));

    TextView title = new TextView(this);
    title.setText("Mochi Dasai");
    title.setTextSize(26);
    title.setTextColor(TEXT);
    title.setLetterSpacing(0.01f);
    title.setTypeface(Typeface.create("sans-serif", Typeface.NORMAL));
    header.addView(title);

    status = new TextView(this);
    status.setTextSize(12);
    status.setTextColor(MUTED);
    status.setSingleLine(true);
    status.setEllipsize(android.text.TextUtils.TruncateAt.END);
    status.setPadding(0, dp(2), 0, 0);
    status.setText("menyiapkan...");
    header.addView(status);

    HorizontalScrollView hs = new HorizontalScrollView(this);
    hs.setHorizontalScrollBarEnabled(false);
    hs.setClipToPadding(false);
    hs.setPadding(0, dp(12), 0, dp(2));
    LinearLayout chips = new LinearLayout(this);
    chips.setOrientation(LinearLayout.HORIZONTAL);
    chips.addView(chip("Alamat", new View.OnClickListener() {
      @Override public void onClick(View v) { showAddressDialog(); }
    }));
    chips.addView(chip("Peta", new View.OnClickListener() {
      @Override public void onClick(View v) { openMaps(); }
    }));
    chips.addView(chip("Lokasi", new View.OnClickListener() {
      @Override public void onClick(View v) { sendPhoneLocation(); }
    }));
    chips.addView(chip("Monitor", new View.OnClickListener() {
      @Override public void onClick(View v) { showMonitorDialog(); }
    }));
    chips.addView(chip("Muat", new View.OnClickListener() {
      @Override public void onClick(View v) { loadPage(baseUrl); }
    }));
    hs.addView(chips);
    header.addView(hs);
    root.addView(header, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

    bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
    bar.setIndeterminate(false);
    bar.setMax(100);
    bar.setVisibility(View.GONE);
    bar.setProgressTintList(ColorStateList.valueOf(accent));
    bar.setProgressBackgroundTintList(ColorStateList.valueOf(0x00000000));
    LinearLayout.LayoutParams barLp = new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, dp(2));
    barLp.setMarginStart(dp(20));
    barLp.setMarginEnd(dp(20));
    root.addView(bar, barLp);

    web = new WebView(this);
    web.setBackgroundColor(SURFACE);
    GradientDrawable card = new GradientDrawable();
    card.setColor(SURFACE);
    card.setCornerRadius(dp(20));
    web.setBackground(card);
    web.setClipToOutline(true);
    WebSettings s = web.getSettings();
    s.setJavaScriptEnabled(true);
    s.setDomStorageEnabled(true);
    s.setDatabaseEnabled(true);
    s.setGeolocationEnabled(true);
    s.setUseWideViewPort(true);
    s.setLoadWithOverviewMode(true);
    s.setBuiltInZoomControls(true);
    s.setDisplayZoomControls(false);
    s.setMediaPlaybackRequiresUserGesture(false);
    s.setMixedContentMode(WebSettings.MIXED_CONTENT_ALWAYS_ALLOW);
    s.setCacheMode(WebSettings.LOAD_DEFAULT);
    s.setSupportMultipleWindows(false);
    if (Build.VERSION.SDK_INT >= 26) s.setSafeBrowsingEnabled(false);

    web.setWebViewClient(new WebViewClient() {
      @Override
      public boolean shouldOverrideUrlLoading(WebView v, WebResourceRequest req) {
        return handleUri(req.getUrl());
      }

      @SuppressWarnings("deprecation")
      @Override
      public boolean shouldOverrideUrlLoading(WebView v, String url) {
        return handleUri(Uri.parse(url));
      }

      @Override
      public void onPageFinished(WebView v, String url) {
        if (url == null || url.startsWith("data:") || url.startsWith("about:")) return;
        connected = true;
        status.setText("tersambung: " + url);
        bar.setVisibility(View.GONE);
      }

      @Override
      public void onReceivedError(WebView v, WebResourceRequest req, WebResourceError err) {
        if (!req.isForMainFrame()) return;
        if (connected) {
          status.setText("halaman gagal dimuat (mochi masih tersambung)");
          bar.setVisibility(View.GONE);
        } else {
          tryNextDefault();
        }
      }

      @Override
      public void onReceivedHttpError(WebView v, WebResourceRequest req, WebResourceResponse res) {
        if (!req.isForMainFrame() || res.getStatusCode() < 500) return;
        if (connected) {
          status.setText("server mochi error " + res.getStatusCode());
          bar.setVisibility(View.GONE);
        } else {
          tryNextDefault();
        }
      }
    });

    web.setWebChromeClient(new WebChromeClient() {
      @Override
      public void onProgressChanged(WebView v, int p) {
        bar.setProgress(p);
        bar.setVisibility(p < 100 ? View.VISIBLE : View.GONE);
      }

      @Override
      public void onGeolocationPermissionsShowPrompt(String origin,
                                                     GeolocationPermissions.Callback cb) {
        cb.invoke(origin, true, false);
      }

      @Override
      public void onPermissionRequest(final PermissionRequest request) {
        runOnUiThread(new Runnable() {
          @Override public void run() { request.grant(request.getResources()); }
        });
      }
    });

    LinearLayout.LayoutParams webLp = new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f);
    webLp.setMargins(dp(10), dp(2), dp(10), dp(10));
    root.addView(web, webLp);
    setContentView(root);

    SharedPreferences sp = getSharedPreferences(PREFS, MODE_PRIVATE);
    String savedUrl = sp.getString(KEY_URL, null);
    if (savedUrl != null) {
      baseUrl = savedUrl;
      int idx = indexOfDefault(savedUrl);
      usingDefault = idx >= 0;
      defaultTry = idx >= 0 ? idx : 0;
    } else {
      defaultTry = 0;
      usingDefault = true;
      baseUrl = DEFAULTS[0];
    }
    if (Build.VERSION.SDK_INT >= 23) ensureLocationPermission(false);
    loadPage(baseUrl);
    startBattery();
  }

  private int dynamicAccent() {
    if (Build.VERSION.SDK_INT >= 31) {
      try {
        return getColor(android.R.color.system_accent1_200);
      } catch (Exception ignored) {
      }
    }
    return ACCENT;
  }

  private TextView chip(String label, View.OnClickListener l) {
    TextView t = new TextView(this);
    t.setText(label);
    t.setTextSize(13);
    t.setTextColor(accent);
    t.setGravity(Gravity.CENTER);
    t.setPadding(dp(16), dp(9), dp(16), dp(9));

    GradientDrawable bg = new GradientDrawable();
    bg.setColor(CHIP);
    bg.setCornerRadius(dp(20));
    t.setBackground(new RippleDrawable(
        ColorStateList.valueOf(0x33FFFFFF), bg, null));
    t.setClickable(true);
    t.setFocusable(true);
    t.setOnClickListener(l);

    LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
    lp.setMarginEnd(dp(8));
    t.setLayoutParams(lp);
    return t;
  }

  private int dp(int v) {
    return (int) (v * getResources().getDisplayMetrics().density + 0.5f);
  }

  private int indexOfDefault(String url) {
    String u = stripSlash(url);
    for (int i = 0; i < DEFAULTS.length; ++i) {
      if (stripSlash(DEFAULTS[i]).equals(u)) return i;
    }
    return -1;
  }

  private String stripSlash(String u) {
    if (u == null) return "";
    while (u.endsWith("/")) u = u.substring(0, u.length() - 1);
    return u;
  }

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
        .setPositiveButton("Simpan", new android.content.DialogInterface.OnClickListener() {
          @Override public void onClick(android.content.DialogInterface d, int w) {
            String u = normalize(et.getText().toString());
            baseUrl = u;
            usingDefault = indexOfDefault(u) >= 0;
            defaultTry = Math.max(0, indexOfDefault(u));
            getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString(KEY_URL, u).apply();
            loadPage(u);
          }
        })
        .setNeutralButton("Hotspot", new android.content.DialogInterface.OnClickListener() {
          @Override public void onClick(android.content.DialogInterface d, int w) {
            baseUrl = DEFAULTS[2];
            usingDefault = true;
            defaultTry = 2;
            getSharedPreferences(PREFS, MODE_PRIVATE).edit().putString(KEY_URL, baseUrl).apply();
            loadPage(baseUrl);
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

  private void loadPage(String url) {
    connected = false;
    web.loadUrl(url);
  }

  private void openMaps() {
    web.loadUrl(normalizeBase(baseUrl) + "maps");
  }

  private String normalizeBase(String u) {
    return u.endsWith("/") ? u : u + "/";
  }

  private void tryNextDefault() {
    if (usingDefault && defaultTry + 1 < DEFAULTS.length) {
      defaultTry++;
      String next = DEFAULTS[defaultTry];
      status.setText("belum tersambung, coba " + next);
      Toast.makeText(this, "Mencoba " + next, Toast.LENGTH_SHORT).show();
      loadPage(next);
      return;
    }
    status.setText("tidak tersambung ke mochi");
    bar.setVisibility(View.GONE);
    showOffline();
  }

  private void showOffline() {
    String html = "<!doctype html><meta name=viewport content='width=device-width,initial-scale=1'>"
        + "<body style='background:#101114;color:#e3e3e3;font-family:Roboto,sans-serif;"
        + "padding:24px;line-height:1.55'>"
        + "<div style='background:#17181b;border-radius:24px;padding:22px'>"
        + "<h2 style='color:#3ddc97;margin:0 0 10px;font-weight:500'>Tidak bisa terhubung</h2>"
        + "<p style='color:#9aa0a6;margin:0 0 16px'>Pastikan HP dan mochi ada di jaringan "
        + "yang sama.</p>"
        + "<div style='background:#23252b;border-radius:18px;padding:14px 16px;margin:0 0 10px'>"
        + "WiFi rumah <b>INDRA</b><br><span style='color:#3ddc97'>192.168.1.50</span></div>"
        + "<div style='background:#23252b;border-radius:18px;padding:14px 16px;margin:0 0 16px'>"
        + "Hotspot <b>mochi-dasai</b><br><span style='color:#3ddc97'>192.168.4.1</span></div>"
        + "<p style='margin:0'>Tekan chip <b>Alamat</b> di atas untuk mengganti alamat, "
        + "lalu <b>Muat</b>.</p>"
        + "<p style='color:#9aa0a6;font-size:13px;margin:14px 0 0'>Kalau baru menyalakan "
        + "mochi, tunggu 15&ndash;20 detik sampai WiFi tersambung.</p>"
        + "</div></body>";
    web.loadDataWithBaseURL(null, html, "text/html", "utf-8", null);
  }

  private boolean isLocalHost(String host) {
    if (host == null || host.length() == 0) return false;
    String h = host.toLowerCase();
    Uri base = Uri.parse(baseUrl);
    String baseHost = base.getHost() == null ? "" : base.getHost().toLowerCase();
    if (h.equals(baseHost)) return true;
    if (h.endsWith(".local")) return true;
    if (h.equals("localhost")) return true;
    if (h.startsWith("192.168.")) return true;
    if (h.startsWith("10.")) return true;
    if (h.startsWith("172.")) {
      String[] p = h.split("\\.");
      if (p.length == 4) {
        try {
          int n = Integer.parseInt(p[1]);
          if (n >= 16 && n <= 31) return true;
        } catch (NumberFormatException ignored) {
        }
      }
    }
    return false;
  }

  private boolean handleUri(Uri uri) {
    if (uri == null) return false;
    String scheme = uri.getScheme() == null ? "" : uri.getScheme().toLowerCase();
    String host = uri.getHost() == null ? "" : uri.getHost().toLowerCase();
    if ((scheme.equals("http") || scheme.equals("https")) && isLocalHost(host)) {
      return false;
    }
    if (scheme.equals("javascript") || scheme.equals("about") || scheme.equals("data")) return false;
    try {
      startActivity(new Intent(Intent.ACTION_VIEW, uri));
    } catch (Exception e) {
      Toast.makeText(this, "Tidak bisa membuka link", Toast.LENGTH_SHORT).show();
    }
    return true;
  }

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
    status.setText("mengambil lokasi HP...");
    LocationManager lm = (LocationManager) getSystemService(Context.LOCATION_SERVICE);
    Location best = null;
    try {
      for (String p : lm.getProviders(true)) {
        Location l = lm.getLastKnownLocation(p);
        if (l != null && (best == null || l.getTime() > best.getTime())) best = l;
      }
    } catch (SecurityException ignored) {
    }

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
      if (best != null) {
        postLocation(best);
      } else {
        status.setText("GPS mati · aktifkan Lokasi HP");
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
        String err = null;
        try {
          HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
          c.setConnectTimeout(6000);
          c.setReadTimeout(6000);
          c.setRequestMethod("GET");
          code = c.getResponseCode();
          c.disconnect();
        } catch (Exception e) {
          err = e.getMessage();
        }
        final int fcode = code;
        final String ferr = err;
        runOnUiThread(new Runnable() {
          @Override public void run() {
            if (fcode == 200) {
              status.setText("lokasi HP terkirim: "
                  + String.format("%.5f", l.getLatitude()) + ", "
                  + String.format("%.5f", l.getLongitude()));
              Toast.makeText(MainActivity.this,
                  "Lokasi HP dikirim ke mochi", Toast.LENGTH_SHORT).show();
            } else {
              status.setText("gagal kirim lokasi"
                  + (ferr != null ? (": " + ferr) : (" (HTTP " + fcode + ")")));
            }
          }
        });
      }
    }).start();
  }

  private void startBattery() {
    battHandler.removeCallbacks(battTick);
    reportBattery(false);
    battHandler.postDelayed(battTick, 10 * 60 * 1000);
  }

  private void reportBattery(boolean force) {
    Intent i;
    try {
      i = registerReceiver(null, new IntentFilter(Intent.ACTION_BATTERY_CHANGED));
    } catch (Exception e) {
      return;
    }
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
        && chg == lastBattChg && net.equals(lastNet)) {
      return;
    }
    lastBattLevel = lvl;
    lastBattChg = chg;
    lastNet = net;

    final String url = normalizeBase(baseUrl) + "battery?level=" + lvl
        + "&charging=" + (chg ? "1" : "0") + "&net=" + net;
    new Thread(new Runnable() {
      @Override public void run() {
        try {
          HttpURLConnection c = (HttpURLConnection) new URL(url).openConnection();
          c.setConnectTimeout(4000);
          c.setReadTimeout(4000);
          c.getResponseCode();
          c.disconnect();
        } catch (Exception ignored) {
        }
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
    } catch (Exception e) {
      return "off";
    }
  }

  private boolean notifAccessEnabled() {
    try {
      String flat = Settings.Secure.getString(getContentResolver(),
          "enabled_notification_listeners");
      return flat != null && flat.contains(getPackageName());
    } catch (Exception e) {
      return false;
    }
  }

  private void openNotifAccess() {
    Toast.makeText(this, "Aktifkan \"Mochi Dasai\" di daftar akses notifikasi",
        Toast.LENGTH_LONG).show();
    try {
      startActivity(new Intent(Settings.ACTION_NOTIFICATION_LISTENER_SETTINGS));
    } catch (Exception e) {
      try {
        startActivity(new Intent("android.settings.ACTION_NOTIFICATION_LISTENER_SETTINGS"));
      } catch (Exception e2) {
        Toast.makeText(this, "Buka Setelan > Notifikasi > Akses notifikasi",
            Toast.LENGTH_LONG).show();
      }
    }
  }

  private void showMonitorDialog() {
    int lvl = lastBattLevel;
    boolean chg = lastBattChg;
    String net = currentNet();
    boolean access = notifAccessEnabled();

    LinearLayout box = new LinearLayout(this);
    box.setOrientation(LinearLayout.VERTICAL);
    box.setPadding(dp(20), dp(8), dp(20), dp(4));

    TextView info = new TextView(this);
    info.setTextSize(14);
    info.setTextColor(TEXT);
    info.setLineSpacing(dp(2), 1f);
    info.setText("Baterai: "
        + (lvl < 0 ? "-" : (lvl + "%" + (chg ? " (mengisi)" : "")))
        + "\nJaringan: " + net
        + "\nAkses notifikasi: " + (access ? "aktif" : "belum aktif"));
    box.addView(info);

    final CheckBox cb = new CheckBox(this);
    cb.setText("Teruskan notifikasi ke mochi");
    cb.setTextColor(TEXT);
    cb.setTextSize(14);
    cb.setChecked(getSharedPreferences(PREFS, MODE_PRIVATE).getBoolean("notif_on", true));
    cb.setOnCheckedChangeListener(new android.widget.CompoundButton.OnCheckedChangeListener() {
      @Override public void onCheckedChanged(android.widget.CompoundButton b, boolean checked) {
        getSharedPreferences(PREFS, MODE_PRIVATE).edit()
            .putBoolean("notif_on", checked).apply();
      }
    });
    box.addView(cb);

    TextView hint = new TextView(this);
    hint.setTextSize(12);
    hint.setTextColor(0xFF888888);
    hint.setPadding(0, dp(6), 0, 0);
    hint.setText("Notifikasi WhatsApp/Telegram/aplikasi lain diteruskan otomatis "
        + "setelah izin diberikan. Hanya notifikasi baru yang dikirim.");
    box.addView(hint);

    new AlertDialog.Builder(this)
        .setTitle("Monitor HP")
        .setView(box)
        .setPositiveButton("Akses notifikasi",
            new android.content.DialogInterface.OnClickListener() {
              @Override public void onClick(android.content.DialogInterface d, int w) {
                openNotifAccess();
              }
            })
        .setNeutralButton("Muat ulang",
            new android.content.DialogInterface.OnClickListener() {
              @Override public void onClick(android.content.DialogInterface d, int w) {
                loadPage(baseUrl);
              }
            })
        .setNegativeButton("Tutup", null)
        .show();
  }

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
    if (web != null && web.canGoBack()) web.goBack();
    else super.onBackPressed();
  }

  @Override
  protected void onPause() {
    battHandler.removeCallbacks(battTick);
    if (web != null) web.onPause();
    super.onPause();
  }

  @Override
  protected void onResume() {
    super.onResume();
    if (web != null) web.onResume();
    startBattery();
  }

  @Override
  protected void onDestroy() {
    if (web != null) {
      web.loadUrl("about:blank");
      web.destroy();
      web = null;
    }
    super.onDestroy();
  }
}
