// Ambil refresh token Spotify untukESP32 mochi dasai.
// Node bawaan saja, tidak perlu npm install.
//
//   $env:SPOTIFY_CLIENT_ID='...'
//   $env:SPOTIFY_CLIENT_SECRET='...'
//   & 'D:\nodejs\node.exe' spotify_auth.js
//
// Daftarkan redirect URI http://127.0.0.1:8888/callback di Spotify Dashboard.
// Hasilnya ditulis ke spotify_token.txt (gitignored) dan bisa ditempel di
// halaman web mochi -> bagian Spotify.

const http = require('http');
const https = require('https');
const crypto = require('crypto');
const fs = require('fs');
const path = require('path');
const { exec } = require('child_process');

const CLIENT_ID = process.env.SPOTIFY_CLIENT_ID || '';
const CLIENT_SECRET = process.env.SPOTIFY_CLIENT_SECRET || '';
const REDIRECT = 'http://127.0.0.1:8888/callback';
const SCOPE = 'user-read-currently-playing user-read-playback-state';

if (CLIENT_ID.length < 10 || CLIENT_SECRET.length < 10) {
  console.error('Set SPOTIFY_CLIENT_ID dan SPOTIFY_CLIENT_SECRET dulu (lihat header file ini).');
  process.exit(1);
}

const state = crypto.randomBytes(16).toString('hex');
const authUrl = 'https://accounts.spotify.com/authorize?' +
  new URLSearchParams({
    response_type: 'code',
    client_id: CLIENT_ID,
    scope: SCOPE,
    redirect_uri: REDIRECT,
    state
  }).toString();

const server = http.createServer((req, res) => {
  const u = new URL(req.url, REDIRECT);
  if (u.pathname !== '/callback') {
    res.writeHead(404); res.end('not found'); return;
  }
  const code = u.searchParams.get('code');
  const gotState = u.searchParams.get('state');
  if (!code || gotState !== state) {
    res.writeHead(400); res.end('state/code tidak cocok, coba ulangi'); return;
  }

  res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
  res.end('<h3>Selesai. Kembali ke terminal.</h3>');

  const body = new URLSearchParams({
    grant_type: 'authorization_code',
    code,
    redirect_uri: REDIRECT
  }).toString();
  const basic = Buffer.from(CLIENT_ID + ':' + CLIENT_SECRET).toString('base64');
  const req2 = https.request({
    hostname: 'accounts.spotify.com',
    path: '/api/token',
    method: 'POST',
    headers: {
      'Authorization': 'Basic ' + basic,
      'Content-Type': 'application/x-www-form-urlencoded',
      'Content-Length': Buffer.byteLength(body)
    }
  }, resp => {
    let raw = '';
    resp.on('data', c => raw += c);
    resp.on('end', () => {
      let data = {};
      try { data = JSON.parse(raw); } catch (_) {}
      if (!data.refresh_token) {
        console.error('Gagal tukar code:', data.error || data.error_description || raw);
        server.close(); process.exit(1);
      }
      const out = path.join(__dirname, 'spotify_token.txt');
      fs.writeFileSync(out,
        'CLIENT_ID=' + CLIENT_ID + '\n' +
        'CLIENT_SECRET=' + CLIENT_SECRET + '\n' +
        'REFRESH_TOKEN=' + data.refresh_token + '\n', { mode: 0o600 });
      console.log('\nSIAP. Tersimpan di bridge/spotify_token.txt');
      console.log('Buka halaman web mochi -> Spotify, tempel ketiga nilai itu.\n');
      server.close(); process.exit(0);
    });
  });
  req2.on('error', e => { console.error('Gagal:', e.message); server.close(); process.exit(1); });
  req2.write(body); req2.end();
});

server.listen(8888, '127.0.0.1', () => {
  console.log('Buka browser ini untuk izinkan akun Spotify:');
  console.log(authUrl + '\n');
  exec('cmd /c start "" "' + authUrl + '"');
});
