package com.xx1ndr.mochi;

import android.app.Notification;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.os.Bundle;
import android.service.notification.NotificationListenerService;
import android.service.notification.StatusBarNotification;

import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URL;

/**
 * Meneruskan notifikasi Android ke mochi lewat /notify.
 * Aktif hanya setelah pengguna memberi izin "Akses notifikasi".
 */
public class MochiNotifService extends NotificationListenerService {
  private static final String PREFS = "mochi";
  private static final String KEY_URL = "base_url";
  private static final String DEFAULT_URL = "http://192.168.1.50/";
  private static final long DEDUPE_MS = 3000;

  private String lastKey = "";
  private long lastAt = 0;

  @Override
  public void onNotificationPosted(StatusBarNotification sbn) {
    if (sbn == null) return;

    String pkg = sbn.getPackageName();
    if (pkg == null || pkg.equals(getPackageName())) return;
    if (pkg.equals("android") || pkg.equals("com.android.systemui")) return;

    SharedPreferences sp = getSharedPreferences(PREFS, MODE_PRIVATE);
    if (!sp.getBoolean("notif_on", true)) return;

    Notification n = sbn.getNotification();
    if (n == null) return;
    // lewati notifikasi layanan latar/ringkasan grup (isinya duplikat)
    if ((n.flags & Notification.FLAG_ONGOING_EVENT) != 0) return;
    if ((n.flags & Notification.FLAG_GROUP_SUMMARY) != 0) return;

    Bundle ex = n.extras;
    CharSequence title = ex.getCharSequence(Notification.EXTRA_TITLE);
    CharSequence text = ex.getCharSequence(Notification.EXTRA_TEXT);
    if (text == null || text.length() == 0)
      text = ex.getCharSequence(Notification.EXTRA_BIG_TEXT);
    if (text == null || text.length() == 0)
      text = ex.getCharSequence(Notification.EXTRA_SUMMARY_TEXT);
    if (text == null || text.length() == 0) return;

    String from = (title != null && title.length() > 0)
        ? title.toString() : appName(pkg);
    String body = text.toString().replace('\n', ' ').replace('\r', ' ').trim();
    if (body.length() > 120) body = body.substring(0, 117) + "...";
    if (body.length() == 0) return;

    long now = System.currentTimeMillis();
    String key = pkg + "|" + from + "|" + body;
    if (key.equals(lastKey) && now - lastAt < DEDUPE_MS) return;
    lastKey = key;
    lastAt = now;

    saveRecent(sp, appTag(pkg), from, body);
    send(baseUrl(sp) + "notify", appTag(pkg), from, body);
  }

  /** Simpan 40 notifikasi terakhir (dipakai tab Notif di app). */
  private void saveRecent(SharedPreferences sp, String src, String from, String text) {
    try {
      String clean = (from + "\u001F" + text).replace('\n', ' ').replace('\u001F', ' ');
      String key = src + "\u001F" + clean;
      String old = sp.getString("recent_notifs", "");
      String[] rows = (old == null || old.length() == 0) ? new String[0] : old.split("\n");
      StringBuilder b = new StringBuilder();
      int keep = 0;
      // buang duplikat paling baru lalu sisipkan yang baru di akhir
      for (int i = 0; i < rows.length; ++i) {
        if (rows[i].equals(key)) continue;
        b.append(rows[i]).append('\n');
        keep++;
      }
      b.append(key);
      // batasi ~40 baris
      String[] all = b.toString().split("\n");
      if (all.length > 40) {
        StringBuilder t = new StringBuilder();
        for (int i = all.length - 40; i < all.length; ++i) t.append(all[i]).append('\n');
        sp.edit().putString("recent_notifs", t.toString().trim()).apply();
      } else {
        sp.edit().putString("recent_notifs", b.toString()).apply();
      }
    } catch (Exception ignored) {
    }
  }

  private String baseUrl(SharedPreferences sp) {
    String u = sp.getString(KEY_URL, DEFAULT_URL);
    if (u == null || u.length() == 0) u = DEFAULT_URL;
    if (!u.endsWith("/")) u += "/";
    return u;
  }

  /** POST JSON: {"src","from","text"} — lebih aman dari URL panjang/emoji. */
  private void send(final String url, final String src,
                    final String from, final String text) {
    final String json = "{\"src\":\"" + esc(src) + "\",\"from\":\"" + esc(from)
        + "\",\"text\":\"" + esc(text) + "\"}";
    new Thread(new Runnable() {
      @Override public void run() {
        HttpURLConnection c = null;
        try {
          byte[] data = json.getBytes("UTF-8");
          c = (HttpURLConnection) new URL(url).openConnection();
          c.setConnectTimeout(5000);
          c.setReadTimeout(5000);
          c.setRequestMethod("POST");
          c.setDoOutput(true);
          c.setRequestProperty("Content-Type", "application/json; charset=utf-8");
          c.setFixedLengthStreamingMode(data.length);
          OutputStream os = c.getOutputStream();
          os.write(data);
          os.close();
          c.getResponseCode();
        } catch (Exception ignored) {
        } finally {
          if (c != null) c.disconnect();
        }
      }
    }).start();
  }

  private static String esc(String s) {
    if (s == null) return "";
    StringBuilder b = new StringBuilder(s.length() + 8);
    for (int i = 0; i < s.length(); ++i) {
      char ch = s.charAt(i);
      switch (ch) {
        case '"':  b.append("\\\""); break;
        case '\\': b.append("\\\\"); break;
        case '\n': b.append("\\n");  break;
        case '\r': b.append("\\r");  break;
        case '\t': b.append("\\t");  break;
        default:
          if (ch < 0x20) b.append(' ');
          else b.append(ch);
      }
    }
    return b.toString();
  }

  private String appName(String pkg) {
    try {
      PackageManager pm = getPackageManager();
      return pm.getApplicationLabel(pm.getApplicationInfo(pkg, 0)).toString();
    } catch (Exception e) {
      return pkg;
    }
  }

  /** Label pendek supaya muat di OLED (src[4]). */
  private static String appTag(String pkg) {
    String p = pkg.toLowerCase();
    if (p.contains("whatsapp")) return "WA";
    if (p.contains("telegram")) return "TG";
    if (p.contains("instagram")) return "IG";
    if (p.contains("discord")) return "DC";
    if (p.contains("gmail") || p.contains("gm.android")) return "GM";
    if (p.contains("messaging") || p.contains("mms") || p.contains("sms")) return "SMS";
    if (p.contains("facebook")) return "FB";
    if (p.contains("slack")) return "SL";
    if (p.endsWith(".line") || p.contains("line.android")) return "LN";
    return "HP";
  }
}
