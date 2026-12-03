// Bridge WhatsApp -> mochi dasai, lewat KABEL USB (serial COM8).
// Memakai Baileys (protokol WA Web langsung, tanpa Chrome/Puppeteer).
//
// Cara pakai: npm start  lalu scan QR di WhatsApp > Perangkat tertaut.
// Format ke firmware: N<pengirim>|<pesan>\n

const fs = require('fs');
const pino = require('pino');
const QRCode = require('qrcode');
const { SerialPort } = require('serialport');
const {
  makeWASocket,
  useMultiFileAuthState,
  fetchLatestBaileysVersion,
  DisconnectReason,
} = require('@whiskeysockets/baileys');

const ESP_PORT      = process.env.ESP_PORT || 'COM8';
const BAUD          = 115200;
const IGNORE_GROUPS = process.env.IGNORE_GROUPS === '1';
const IGNORE_SELF   = process.env.IGNORE_SELF === '1';   // default: pesan sendiri diteruskan

const WX_LAT        = process.env.WX_LAT ? parseFloat(process.env.WX_LAT) : null;
const WX_LON        = process.env.WX_LON ? parseFloat(process.env.WX_LON) : null;
const DEFAULT_LAT   = -6.2000;
const DEFAULT_LON   = 106.8167;
const SYNC_INTERVAL = 10 * 60 * 1000;

// ---------------- status ----------------
function tulisStatus(teks) {
  try {
    fs.writeFileSync('./bridge_status.txt',
      `${new Date().toLocaleString('id-ID')} - ${teks}\n`);
  } catch (_) {}
}

// ---------------- serial ke ESP32 ----------------
let esp = null;

// Status terakhir dari ESP, dipakai halaman web lewat USB.
const status = {
  usb: false,
  screen: '?',
  heap: 0,
  sta: 0,
  ap: 0,
  klien: 0,
  mood: '-',
  spotify: { title: '', artist: '', playing: false, progress: 0,
             duration: 0, at: 0, error: '' },
};

// Ambil angka/nama dari baris log ESP. Tidak semua baris perlu dicatat.
function catatBarisEsp(baris) {
  let m;
  if ((m = baris.match(/layar=([a-z]+)/)))    status.screen = m[1];
  if ((m = baris.match(/heap=(\d+)/)))         status.heap = parseInt(m[1], 10);
  if ((m = baris.match(/sta=(-?\d+)/)))        status.sta = parseInt(m[1], 10);
  if ((m = baris.match(/klien=(\d+)/)))        status.klien = parseInt(m[1], 10);
  if ((m = baris.match(/\bap=(\d+)/)))         status.ap = parseInt(m[1], 10);
  if ((m = baris.match(/mood=([a-z]+)/)))      status.mood = m[1];
  if (baris.includes('[ui] makan'))            status.screen = 'makan';
}

function bukaSerial() {
  if (esp && esp.isOpen) return;
  try {
    esp = new SerialPort({
      path: ESP_PORT,
      baudRate: BAUD,
      autoOpen: true,
      dtr: false,
      rts: false,
    });
    esp.on('open', () => {
      status.usb = true;
      console.log(`[serial] terhubung ${ESP_PORT} @ ${BAUD}`);
      kirimJamCuaca();
    });
    // Drain log dari ESP supaya buffer tidak menumpuk; tampilkan seperlunya.
    let rxBuf = '';
    esp.on('data', (chunk) => {
      rxBuf += chunk.toString('utf8');
      let nl;
      while ((nl = rxBuf.indexOf('\n')) >= 0) {
        const baris = rxBuf.slice(0, nl).replace(/\r$/, '');
        rxBuf = rxBuf.slice(nl + 1);
        catatBarisEsp(baris);
        if (baris.includes('[sp]') || baris.includes('[ui]') ||
            baris.includes('gagal') || baris.includes('[wifi]')) {
          console.log(`[esp] ${baris}`);
        }
      }
      if (rxBuf.length > 4096) rxBuf = '';
    });
    esp.on('error', (e) => console.error(`[serial] ${e.message}`));
    esp.on('close', () => { status.usb = false; console.error('[serial] terputus'); });
  } catch (e) {
    console.error('[serial] gagal buka:', e.message);
  }
}

bukaSerial();
setInterval(() => { if (!esp || !esp.isOpen) bukaSerial(); }, 3000);

function tulisEsp(baris) {
  if (!esp || !esp.isOpen) return false;
  esp.write(baris, (err) => {
    if (err) console.error('[serial] gagal kirim:', err.message);
  });
  return true;
}

async function fetchJson(url, ms = 8000) {
  const ac = new AbortController();
  const timer = setTimeout(() => ac.abort(), ms);
  try {
    const res = await fetch(url, { signal: ac.signal });
    if (!res.ok) throw new Error(`HTTP ${res.status}`);
    return await res.json();
  } finally {
    clearTimeout(timer);
  }
}

let lastLat = null, lastLon = null;

async function lokasiCuaca() {
  if (WX_LAT !== null && WX_LON !== null &&
      Number.isFinite(WX_LAT) && Number.isFinite(WX_LON)) {
    return [WX_LAT, WX_LON];
  }
  if (lastLat !== null) return [lastLat, lastLon];
  try {
    const g = await fetchJson('https://ipwho.is/');
    if (g && g.success && Number.isFinite(g.latitude) && Number.isFinite(g.longitude)) {
      lastLat = g.latitude;
      lastLon = g.longitude;
      console.log(`[cuaca] lokasi IP: ${lastLat.toFixed(4)},${lastLon.toFixed(4)} (${g.city || '?'})`);
      return [lastLat, lastLon];
    }
  } catch (e) {
    console.error(`[cuaca] geolokasi gagal: ${e.message}`);
  }
  return [DEFAULT_LAT, DEFAULT_LON];
}

let syncing = false;

async function kirimJamCuaca() {
  if (syncing) return;
  syncing = true;
  try {
    if (!esp || !esp.isOpen) return;
    tulisEsp(`T${Math.floor(Date.now() / 1000)}\n`);
    const [lat, lon] = await lokasiCuaca();
    const url = `https://api.open-meteo.com/v1/forecast?latitude=${lat}&longitude=${lon}` +
      `&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,wind_speed_10m`;
    const j = await fetchJson(url);
    const c = j && j.current;
    if (!c || !Number.isFinite(c.temperature_2m)) {
      console.error('[cuaca] respons Open-Meteo tidak valid');
      return;
    }
    tulisEsp(`G${lat.toFixed(4)}|${lon.toFixed(4)}\n`);
    const temp  = Number(c.temperature_2m).toFixed(1);
    const rh    = Number(c.relative_humidity_2m || 0).toFixed(0);
    const feels = Number(c.apparent_temperature || c.temperature_2m).toFixed(1);
    const wind  = Number(c.wind_speed_10m || 0).toFixed(1);
    const code  = Number.isFinite(c.weather_code) ? c.weather_code : -1;
    tulisEsp(`W${temp}|${rh}|${feels}|${wind}|${code}\n`);
    console.log(`[cuaca] dikirim: ${temp}C RH${rh}% code=${code} (${lat.toFixed(2)},${lon.toFixed(2)})`);
  } catch (e) {
    console.error(`[cuaca] gagal ambil/kirim: ${e.message}`);
  } finally {
    syncing = false;
  }
}

setInterval(() => { if (esp && esp.isOpen) kirimJamCuaca(); }, SYNC_INTERVAL);

// ---------------- Spotify lewat kabel (tanpa WiFi ESP) ----------------
// Membaca bridge/spotify_token.txt (hasil spotify_auth.js), polling lagu tiap
// 10 detik, lalu mengirim satu baris JSON ke ESP: P{"p":1,"t":...}
// Token tidak pernah dicetak ke layar.
const SPOTIFY_TOKEN_FILE = require('path').join(__dirname, 'spotify_token.txt');
const SPOTIFY_POLL_MS = 10000;

let spAccess = '';
let spAccessUntil = 0;
let spRefreshTok = '';
let spClientId = '';
let spSecret = '';
let spBusy = false;
let spPertama = true;
let spIdleLogged = false;

function bacaKredensialSpotify() {
  try {
    const raw = fs.readFileSync(SPOTIFY_TOKEN_FILE, 'utf8');
    const kv = {};
    for (const line of raw.split(/\r?\n/)) {
      const m = line.match(/^\s*([A-Z_]+)\s*=\s*(.*?)\s*$/);
      if (m) kv[m[1]] = m[2];
    }
    spClientId = kv.CLIENT_ID || '';
    spRefreshTok = kv.REFRESH_TOKEN || '';
    spSecret = kv.CLIENT_SECRET || '';
    return !!(spClientId && spRefreshTok);
  } catch (_) {
    return false;
  }
}

async function refreshSpotify() {
  const body = new URLSearchParams({
    grant_type: 'refresh_token',
    refresh_token: spRefreshTok,
    client_id: spClientId,
  });
  const headers = { 'Content-Type': 'application/x-www-form-urlencoded' };
  if (spSecret) {
    headers.Authorization = 'Basic ' +
      Buffer.from(`${spClientId}:${spSecret}`).toString('base64');
  }
  const ac = new AbortController();
  const timer = setTimeout(() => ac.abort(), 8000);
  let res;
  try {
    res = await fetch('https://accounts.spotify.com/api/token', {
      method: 'POST', headers, body, signal: ac.signal,
    });
  } finally {
    clearTimeout(timer);
  }
  if (!res.ok) throw new Error(`token HTTP ${res.status}`);
  const j = await res.json();
  if (!j.access_token) throw new Error('token kosong');
  spAccess = j.access_token;
  spAccessUntil = Date.now() + Math.max(30, (j.expires_in || 3600) - 60) * 1000;
  if (j.refresh_token && j.refresh_token !== spRefreshTok) {
    spRefreshTok = j.refresh_token;
    try {
      const lines = [`CLIENT_ID=${spClientId}`];
      if (spSecret) lines.push(`CLIENT_SECRET=${spSecret}`);
      lines.push(`REFRESH_TOKEN=${spRefreshTok}`);
      fs.writeFileSync(SPOTIFY_TOKEN_FILE, lines.join('\n') + '\n', { mode: 0o600 });
    } catch (_) {}
  }
}

function kirimSpotify(obj) {
  const bersih = {
    p: !!obj.p,
    t: String(obj.t || '').slice(0, 60),
    a: String(obj.a || '').slice(0, 60),
    pr: Math.max(0, obj.pr | 0),
    du: Math.max(0, obj.du | 0),
  };
  if (obj.img && /^https:\/\//.test(obj.img))
    bersih.u = String(obj.img).slice(0, 140);
  if (obj.e) bersih.e = String(obj.e).slice(0, 30);
  return tulisEsp(`P${JSON.stringify(bersih)}\n`);
}

// fetch dengan batas waktu supaya polling tidak menggantung.
async function fetchSpotify(url, opts) {
  const ac = new AbortController();
  const timer = setTimeout(() => ac.abort(), 8000);
  try {
    return await fetch(url, { ...opts, signal: ac.signal });
  } finally {
    clearTimeout(timer);
  }
}

async function pollSpotify() {
  if (spBusy || !esp || !esp.isOpen) return;
  if (!spRefreshTok) {
    if (!bacaKredensialSpotify()) {
      if (spPertama) {
        spPertama = false;
        console.log('[spotify] bridge/spotify_token.txt belum ada - jalankan spotify_auth.js');
      }
      return;
    }
    console.log('[spotify] kredensial kabel ditemukan - mulai polling lagu');
  }
  spBusy = true;
  try {
    if (!spAccess || Date.now() >= spAccessUntil) await refreshSpotify();

    let res = await fetchSpotify(
      'https://api.spotify.com/v1/me/player/currently-playing',
      { headers: { Authorization: `Bearer ${spAccess}` } });

    if (res.status === 401) {
      await refreshSpotify();
      res = await fetchSpotify(
        'https://api.spotify.com/v1/me/player/currently-playing',
        { headers: { Authorization: `Bearer ${spAccess}` } });
    }

    if (res.status === 204) {          // tidak ada yang diputar
      if (!spIdleLogged) {
        spIdleLogged = true;
        console.log('[spotify] tidak ada lagu diputar (buka Spotify lalu play)');
      }
      status.spotify = { title: '', artist: '', playing: false, progress: 0,
                         duration: 0, at: Date.now(), error: '' };
      kirimSpotify({ p: false });
      return;
    }
    if (!res.ok) {
      console.error(`[spotify] HTTP ${res.status}`);
      status.spotify.error = `HTTP ${res.status}`;
      kirimSpotify({ p: false, e: `HTTP ${res.status}` });
      return;
    }

    const j = await res.json();
    const item = j && j.item;
    if (!item) {
      status.spotify = { title: '', artist: '', playing: false, progress: 0,
                         duration: 0, at: Date.now(), error: '' };
      kirimSpotify({ p: false });
      return;
    }
    const lagu = {
      p: !!j.is_playing,
      t: item.name || '',
      a: (item.artists && item.artists[0] && item.artists[0].name) || '',
      pr: j.progress_ms || 0,
      du: item.duration_ms || 0,
      img: (item.album && item.album.images && item.album.images[0])
             ? item.album.images[0].url : '',
    };
    spIdleLogged = false;
    status.spotify = {
      title: lagu.t, artist: lagu.a, playing: lagu.p,
      progress: lagu.pr, duration: lagu.du, at: Date.now(), error: '',
      img: lagu.img,
    };
    if (kirimSpotify(lagu)) {
      console.log(`[spotify] ${lagu.t} - ${lagu.a} (${lagu.p ? 'play' : 'pause'})`);
    }
  } catch (e) {
    console.error(`[spotify] ${e.message}`);
    status.spotify.error = e.message.slice(0, 30);
    kirimSpotify({ p: false, e: 'gagal' });
  } finally {
    spBusy = false;
  }
}

setInterval(pollSpotify, SPOTIFY_POLL_MS);
setTimeout(pollSpotify, 4000);        // langsung tampil tanpa menunggu 10 detik

function kirimKeEsp(from, text) {
  if (!esp || !esp.isOpen) {
    console.error('[serial] port belum terbuka, pesan dilewatkan');
    return;
  }
  const f = String(from).replace(/[\r\n|]/g, ' ').slice(0, 60);
  const t = String(text).replace(/[\r\n|]/g, ' ').slice(0, 120);
  esp.write(`N${f}|${t}\n`, (err) => {
    if (err) console.error('[serial] gagal kirim:', err.message);
    else console.log(`[wa] ${f}: ${t} -> ${ESP_PORT}`);
  });
}

function isiPesan(m) {
  const msg = m.message || {};
  return msg.conversation ||
    msg.extendedTextMessage?.text ||
    msg.imageMessage?.caption ||
    msg.videoMessage?.caption ||
    msg.buttonsMessage?.contentText ||
    msg.listMessage?.description ||
    (msg.protocolMessage ? '' : '');
}

async function prosesPesan(m) {
  const body = (isiPesan(m) || '').trim();
  const grup = /@g\.us$/.test(m.key.remoteJid || '');
  const dari = String(m.key.remoteJid || '').replace(/(@c\.us|@g\.us|@s\.whatsapp\.net)$/, '');
  console.log(`[wa] pesan masuk: ${dari} self=${!!m.key.fromMe} grup=${grup} "${body.slice(0, 60)}"`);

  // Baterai dari Shortcuts iPhone: "#batt 85 1". Diproses sebelum filter self.
  const batt = !grup && body.match(/^#batt(?:erai)?\s+(\d{1,3})\s*([01]?)$/i);
  if (batt) {
    const lvl = Math.max(0, Math.min(100, parseInt(batt[1], 10)));
    const chg = batt[2] === '1' ? 1 : 0;
    if (tulisEsp(`B${lvl}|${chg}\n`)) {
      console.log(`[baterai] WA -> ESP32: ${lvl}% ${chg ? '(mengisi)' : ''}`);
    }
    return;
  }

  if (IGNORE_GROUPS && grup) { console.log('[wa] diabaikan: pesan grup'); return; }
  if (IGNORE_SELF && m.key.fromMe) { console.log('[wa] diabaikan: pesan sendiri'); return; }

  const from = m.pushName || dari;
  const text = body.slice(0, 120) || '[media / stiker]';
  kirimKeEsp(from, text);
}

// ---------------- Baileys ----------------
async function mulai() {
  const { state, saveCreds } = await useMultiFileAuthState('./baileys_session');
  const { version } = await fetchLatestBaileysVersion();

  const sock = makeWASocket({
    version,
    auth: state,
    printQRInTerminal: false,
    browser: ['Mochi Dasai', 'Chrome', '1.0.0'],
    logger: pino({ level: 'silent' }),
  });

  sock.ev.on('creds.update', saveCreds);

  sock.ev.on('connection.update', async ({ connection, lastDisconnect, qr }) => {
    if (qr) {
      try { fs.writeFileSync('./qr.txt', qr); } catch (_) {}
      tulisStatus('PERLU QR - scan bridge/qr.txt di WhatsApp > Perangkat tertaut');
      console.log('\n[wa] Sesi perlu dihubungkan ulang. Scan QR di WhatsApp > Perangkat tertaut.');
      console.log('     QR juga tampil otomatis di halaman live bridge.\n');
      // QR juga disimpan sebagai PNG supaya gampang ditampilkan.
      try { await QRCode.toFile('./qr.png', qr, { width: 800, margin: 2 }); } catch (_) {}
    }

    if (connection === 'close') {
      const code = lastDisconnect?.error?.output?.statusCode;
      const loggedOut = code === DisconnectReason.loggedOut;
      console.log('[wa] terputus:', lastDisconnect?.error?.message || code);
      tulisStatus(loggedOut
        ? 'TERPUTUS - sesi logout, hapus baileys_session lalu jalankan ulang'
        : 'TERPUTUS - menyambung ulang...');
      if (!loggedOut) {
        setTimeout(mulai, 3000);
      }
    } else if (connection === 'open') {
      console.log(`[wa] siap. notifikasi dikirim lewat kabel ${ESP_PORT}`);
      tulisStatus(`SIAP - menunggu pesan WA, dikirim ke ${ESP_PORT}`);
    }
  });

  sock.ev.on('messages.upsert', async ({ messages, type }) => {
    if (type !== 'notify') return;
    for (const m of messages) {
      try { await prosesPesan(m); } catch (e) {
        console.error('[wa] gagal proses pesan:', e.message);
      }
    }
  });
}

tulisStatus('MENYIAPKAN - menghubungkan WhatsApp...');

// Web lokal lewat USB: http://localhost:8080 (juga bisa dari HP di WiFi yang sama).
const { mulaiWebUsb } = require('./web_usb');
mulaiWebUsb({
  status,
  kirimCmd: (baris) => tulisEsp(baris),
  kirimJamCuaca,
  port: parseInt(process.env.WEB_PORT || '8080', 10),
});

mulai().catch((e) => {
  console.error('[wa] gagal start:', e);
  tulisStatus('GAGAL START - lihat terminal bridge');
});
