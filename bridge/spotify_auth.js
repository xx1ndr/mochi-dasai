// Hubungkan mochi dasai ke Spotify. Cukup satu perintah:
//
//   & 'D:\nodejs\node.exe' 'C:\mochi-dasai\bridge\spotify_auth.js' <client_id>
//
// Script ini membuka browser, minta izin sekali, lalu MENGISI SENDIRI
// client id + refresh token ke mochi (http://192.168.1.50/spotify).
// Tidak perlu copy/paste, tidak perlu client secret (pakai PKCE).
//
// Kalau dashboard app memakai client secret, boleh tambahkan:
//   $env:SPOTIFY_CLIENT_SECRET='...'
//
// Syarat di Spotify Dashboard -> app -> Edit settings -> Redirect URIs:
//   http://127.0.0.1:8888/callback

const http = require('http');
const https = require('https');
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const { exec } = require('child_process');

const PORT = 8888;
const REDIRECT = 'http://127.0.0.1:' + PORT + '/callback';
const SCOPE = 'user-read-currently-playing user-read-playback-state';
const DASHBOARD = 'https://developer.spotify.com/dashboard';

const ID_FILE = path.join(__dirname, 'spotify_client_id.txt');
const TOKEN_FILE = path.join(__dirname, 'spotify_token.txt');

function savedClientId() {
  try { return fs.readFileSync(ID_FILE, 'utf8').trim(); } catch (_) { return ''; }
}

const CLIENT_ID = (process.argv[2] || process.env.SPOTIFY_CLIENT_ID || savedClientId()).trim();
const CLIENT_SECRET = (process.env.SPOTIFY_CLIENT_SECRET || '').trim();

if (CLIENT_ID.length < 10) {
  console.error('Client ID belum ada.');
  console.error('Jalankan: node spotify_auth.js <client_id>');
  console.error('Ambil dari ' + DASHBOARD);
  process.exit(1);
}
fs.writeFileSync(ID_FILE, CLIENT_ID + '\n', { mode: 0o600 });

const verifier = crypto.randomBytes(48).toString('base64url');
const challenge = crypto.createHash('sha256').update(verifier).digest('base64url');
const state = crypto.randomBytes(16).toString('hex');

const authUrl = 'https://accounts.spotify.com/authorize?' + new URLSearchParams({
  response_type: 'code',
  client_id: CLIENT_ID,
  scope: SCOPE,
  redirect_uri: REDIRECT,
  state,
  code_challenge_method: 'S256',
  code_challenge: challenge
}).toString();

// Kirim kredensial ke ESP32. Coba IP rumah dulu, lalu hotspot.
function pushToMochi(refreshToken) {
  const hosts = (process.env.MOCHI_URL ? [process.env.MOCHI_URL] : [
    'http://192.168.1.50',
    'http://192.168.4.1'
  ]);
  const body = '?cid=' + encodeURIComponent(CLIENT_ID) +
               '&refresh=' + encodeURIComponent(refreshToken) +
               (CLIENT_SECRET ? '&secret=' + encodeURIComponent(CLIENT_SECRET) : '');

  return new Promise((resolve) => {
    let i = 0;
    const next = () => {
      if (i >= hosts.length) return resolve(null);
      const base = hosts[i++];
      const req = http.get(base + '/spotify' + body, { timeout: 6000 }, res => {
        let raw = '';
        res.on('data', c => raw += c);
        res.on('end', () => {
          let ok = false;
          try { ok = JSON.parse(raw).configured === true; } catch (_) {}
          if (ok) resolve(base); else next();
        });
      });
      req.on('timeout', () => { req.destroy(); next(); });
      req.on('error', next);
    };
    next();
  });
}

function fail(msg) {
  console.error('\nGagal: ' + msg);
  server.close();
  process.exit(1);
}

const server = http.createServer((req, res) => {
  const u = new URL(req.url, 'http://127.0.0.1:' + PORT);
  if (u.pathname !== '/callback') { res.writeHead(404); res.end('not found'); return; }

  const err = u.searchParams.get('error');
  if (err) {
    res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
    res.end('<h3>Spotify menolak: ' + err + '</h3>');
    if (err === 'redirect_uri_mismatch') {
      return fail('redirect URI belum terdaftar. Buka ' + DASHBOARD +
        ', pilih app, Edit settings, tambahkan persis: ' + REDIRECT);
    }
    return fail(err);
  }

  const code = u.searchParams.get('code');
  const gotState = u.searchParams.get('state');
  if (!code || gotState !== state) return fail('state/code tidak cocok, ulangi');

  res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
  res.end('<h3>Izin diterima. Kembali ke terminal.</h3>');

  const form = {
    grant_type: 'authorization_code',
    code,
    redirect_uri: REDIRECT,
    client_id: CLIENT_ID,
    code_verifier: verifier
  };
  const body = new URLSearchParams(form).toString();
  const headers = {
    'Content-Type': 'application/x-www-form-urlencoded',
    'Content-Length': Buffer.byteLength(body)
  };
  if (CLIENT_SECRET) {
    headers['Authorization'] = 'Basic ' +
      Buffer.from(CLIENT_ID + ':' + CLIENT_SECRET).toString('base64');
  }

  const req2 = https.request({
    hostname: 'accounts.spotify.com',
    path: '/api/token',
    method: 'POST',
    headers
  }, resp => {
    let raw = '';
    resp.on('data', c => raw += c);
    resp.on('end', async () => {
      let data = {};
      try { data = JSON.parse(raw); } catch (_) {}
      if (!data.refresh_token) {
        return fail(data.error_description || data.error || raw.slice(0, 200));
      }

      fs.writeFileSync(TOKEN_FILE,
        'CLIENT_ID=' + CLIENT_ID + '\n' +
        (CLIENT_SECRET ? 'CLIENT_SECRET=' + CLIENT_SECRET + '\n' : '') +
        'REFRESH_TOKEN=' + data.refresh_token + '\n', { mode: 0o600 });

      const host = await pushToMochi(data.refresh_token);
      if (host) {
        console.log('\nSIAP. Mochi sudah terhubung ke Spotify lewat ' + host);
        console.log('Lagu akan muncul di layar SPOTIFY dalam ~10 detik.');
      } else {
        console.log('\nRefresh token sudah dibuat, tapi mochi belum bisa dihubungi.');
        console.log('Nyalakan mochi / sambungkan ke WiFi INDRA, lalu jalankan lagi:');
        console.log('  node spotify_auth.js ' + CLIENT_ID);
      }
      server.close();
      process.exit(host ? 0 : 2);
    });
  });
  req2.on('error', e => fail(e.message));
  req2.write(body);
  req2.end();
});

server.on('error', e => {
  if (e.code === 'EADDRINUSE') fail('port ' + PORT + ' sedang dipakai. Tutup script lain dulu.');
  else fail(e.message);
});

server.listen(PORT, '127.0.0.1', () => {
  console.log('Membuka browser untuk izin Spotify...');
  console.log('Kalau tidak terbuka, buka manual:\n' + authUrl + '\n');
  const open = process.platform === 'win32'
    ? 'cmd /c start "" "' + authUrl + '"'
    : process.platform === 'darwin' ? 'open "' + authUrl + '"'
    : 'xdg-open "' + authUrl + '"';
  exec(open, () => {});
});

setTimeout(() => fail('tidak ada jawaban dari browser dalam 5 menit'), 5 * 60 * 1000);
