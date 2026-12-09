package com.xx1ndr.mochi;

import android.Manifest;
import android.app.Activity;
import android.app.AlertDialog;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.graphics.Color;
import android.location.Location;
import android.location.LocationListener;
import android.location.LocationManager;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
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
import android.widget.Button;
import android.widget.EditText;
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

  private static final int BG     = 0xFF121212;
  private static final int BAR    = 0xFF1C1C1C;
  private static final int ACCENT = 0xFF3DDC97;
  private static final int TEXT   = 0xFFEEEEEE;

  private WebView web;
  private ProgressBar bar;
  private TextView status;
  private String baseUrl = DEFAULTS[0];
  private boolean usingDefault = true;
  private int defaultTry = 0;
  private boolean connected = false;
  private boolean pendingLocation = false;
  private boolean locationDone = false;

  @Override
  protected void onCreate(Bundle saved) {
    super.onCreate(saved);

    getWindow().setStatusBarColor(BG);
    getWindow().setNavigationBarColor(BG);

    LinearLayout root = new LinearLayout(this);
    root.setOrientation(LinearLayout.VERTICAL);
    root.setBackgroundColor(BG);

    LinearLayout top = new LinearLayout(this);
    top.setOrientation(LinearLayout.HORIZONTAL);
    top.setBackgroundColor(BAR);
    top.setGravity(Gravity.CENTER_VERTICAL);
    top.setPadding(dp(4), dp(4), dp(4), dp(4));
    top.addView(barButton("Alamat", new View.OnClickListener() {
      @Override public void onClick(View v) { showAddressDialog(); }
    }), weighted());
    top.addView(barButton("Peta", new View.OnClickListener() {
      @Override public void onClick(View v) { openMaps(); }
    }), weighted());
    top.addView(barButton("Lokasi", new View.OnClickListener() {
      @Override public void onClick(View v) { sendPhoneLocation(); }
    }), weighted());
    top.addView(barButton("Muat", new View.OnClickListener() {
      @Override public void onClick(View v) { loadPage(baseUrl); }
    }), weighted());
    root.addView(top, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

    status = new TextView(this);
    status.setTextSize(11);
    status.setTextColor(ACCENT);
    status.setSingleLine(true);
    status.setPadding(dp(10), dp(2), dp(10), dp(2));
    status.setText("menyiapkan...");
    root.addView(status, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

    bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
    bar.setIndeterminate(false);
    bar.setMax(100);
    bar.setVisibility(View.GONE);
    root.addView(bar, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, dp(3)));

    web = new WebView(this);
    web.setBackgroundColor(BG);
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

    root.addView(web, new LinearLayout.LayoutParams(
        ViewGroup.LayoutParams.MATCH_PARENT, 0, 1f));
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
  }

  private LinearLayout.LayoutParams weighted() {
    return new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
  }

  private Button barButton(String label, View.OnClickListener l) {
    Button b = new Button(this);
    b.setText(label);
    b.setTextSize(12);
    b.setAllCaps(false);
    b.setTextColor(ACCENT);
    b.setBackgroundColor(BAR);
    b.setMinWidth(0);
    b.setMinimumWidth(0);
    b.setPadding(dp(2), dp(8), dp(2), dp(8));
    b.setOnClickListener(l);
    return b;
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
        + "<body style='background:#121212;color:#eee;font-family:sans-serif;padding:22px'>"
        + "<h2 style='color:#3ddc97;margin:0 0 12px'>Tidak bisa terhubung</h2>"
        + "<p>Pastikan HP dan mochi ada di jaringan yang sama:</p>"
        + "<ol style='line-height:1.7'>"
        + "<li>WiFi rumah <b>INDRA</b> &rarr; alamat <b>192.168.1.50</b></li>"
        + "<li>Hotspot <b>mochi-dasai</b> &rarr; alamat <b>192.168.4.1</b></li>"
        + "</ol>"
        + "<p>Tekan tombol <b>Alamat</b> di atas untuk mengganti alamat, "
        + "lalu <b>Muat</b>.</p>"
        + "<p style='color:#888;font-size:13px'>Kalau baru menyalakan mochi, tunggu "
        + "15&ndash;20 detik sampai WiFi tersambung.</p></body>";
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
    if (web != null) web.onPause();
    super.onPause();
  }

  @Override
  protected void onResume() {
    super.onResume();
    if (web != null) web.onResume();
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
