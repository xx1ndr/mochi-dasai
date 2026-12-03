// Web mochi lewat kabel USB.
// Halaman ini dijalankan PC (bukan ESP32), lalu setiap tombol diterjemahkan
// menjadi perintah serial ke firmware. Dipakai kalau WiFi board tidak jalan:
// buka http://localhost:8080 di PC, atau http://<IP-PC>:8080 dari HP yang
// tersambung WiFi yang sama.
//
// Tidak ada kredensial di sini. Semua perintah dibatasi daftar putih.

const http = require('http');
const os = require('os');

const NAMA_LAYAR = ['wajah', 'jam', 'navigasi', 'cuaca',
                    'notif', 'spotify', 'sistem', 'baterai'];
const NAMA_MOOD  = ['senang', 'sedih', 'marah', 'ngantuk', 'lapar'];

function ipLokal() {
  const hasil = [];
  for (const daftar of Object.values(os.networkInterfaces())) {
    for (const a of daftar || []) {
      if (a.family === 'IPv4' && !a.internal) hasil.push(a.address);
    }
  }
  return hasil;
}

function bersih(teks, maks) {
  return String(teks || '')
    .replace(/[\r\n]/g, ' ')
    .replace(/[^\x20-\x7E]/g, '')
    .trim()
    .slice(0, maks);
}

function buatSnapshot(status) {
  const sp = status.spotify || {};
  let pr = sp.progress || 0;
  if (sp.playing && sp.at) pr += Date.now() - sp.at;
  if (sp.duration && pr > sp.duration) pr = sp.duration;
  return {
    usb: !!status.usb,
    screen: status.screen || '?',
    heap: status.heap || 0,
    sta: status.sta || 0,
    ap: status.ap || 0,
    klien: status.klien || 0,
    mood: status.mood || '-',
    spotify: {
      title: sp.title || '',
      artist: sp.artist || '',
      playing: !!sp.playing,
      progress: Math.max(0, pr | 0),
      duration: sp.duration | 0,
      error: sp.error || '',
      img: /^https:\/\//.test(sp.img || '') ? sp.img : '',
    },
  };
}

const PAGE = String.raw`<!doctype html>
<meta charset=utf-8>
<meta name=viewport content="width=device-width,initial-scale=1">
<title>mochi dasai - USB</title>
<style>
*{box-sizing:border-box}
body{margin:0;padding:18px;font-family:system-ui,-apple-system,Segoe UI,sans-serif;
  background:#0f1115;color:#e8eaed;min-height:100vh}
.wrap{max-width:760px;margin:0 auto}
h1{font-size:20px;margin:0 0 2px;display:flex;align-items:center;gap:8px}
h1 small{font-weight:400;color:#8b93a1;font-size:12px}
.dot{width:9px;height:9px;border-radius:50%;background:#f85149;display:inline-block}
.dot.ok{background:#3fb950}
.card{background:#171a21;border:1px solid #262b36;border-radius:14px;
  padding:14px;margin-top:14px}
.chips{display:flex;flex-wrap:wrap;gap:8px;margin-top:12px}
.chip{background:#1e232d;border:1px solid #2b313d;border-radius:999px;
  padding:6px 11px;font-size:12px;color:#aab2c0}
.chip b{color:#e8eaed;font-weight:600}
h2{font-size:12px;letter-spacing:.08em;text-transform:uppercase;color:#8b93a1;
  margin:0 0 10px;font-weight:600}
.lagu{font-size:17px;font-weight:600;line-height:1.3;word-break:break-word}
.artis{color:#9aa3b2;font-size:13px;margin-top:3px}
.bar{height:6px;background:#262b36;border-radius:4px;overflow:hidden;margin:12px 0 6px}
.bar i{display:block;height:100%;width:0;background:#1db954;border-radius:4px;
  transition:width .3s linear}
.sp{display:flex;gap:14px;align-items:center}
.cover{width:76px;height:76px;border-radius:14px;flex:0 0 auto;
  background:linear-gradient(135deg,#1db954,#0b4f26);background-size:cover;
  background-position:center;display:flex;align-items:center;justify-content:center;
  font-size:30px;color:#d6ffe6}
.meta{min-width:0;flex:1}
.waktu{display:flex;justify-content:space-between;font-size:11px;color:#8b93a1}
.play{display:inline-flex;align-items:center;gap:6px;font-size:12px;color:#9aa3b2}
.play b{color:#1db954}
button,select,input{font:inherit;color:#e8eaed;background:#1e232d;
  border:1px solid #2b313d;border-radius:10px;padding:9px 12px}
button{cursor:pointer;transition:.15s;text-align:center}
button:hover{background:#252b37;border-color:#3a4252}
button:active{transform:scale(.97)}
button.on{border-color:#1db954;color:#7ee2a8}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(110px,1fr));
  gap:8px}
.row{display:flex;gap:8px;flex-wrap:wrap}
.row select{flex:1;min-width:130px}
input{min-width:0}
.form{display:grid;gap:8px;grid-template-columns:1fr 2fr auto}
@media(max-width:520px){.form{grid-template-columns:1fr}}
.merah{border-color:#5c2a2a;color:#ff9a9a}
.merah:hover{background:#2a1a1a}
#toast{position:fixed;left:50%;bottom:22px;transform:translateX(-50%) translateY(20px);
  background:#1db954;color:#06240f;font-weight:600;font-size:13px;padding:9px 16px;
  border-radius:999px;opacity:0;transition:.25s;pointer-events:none}
#toast.tampil{opacity:1;transform:translateX(-50%) translateY(0)}
#toast.salah{background:#f85149;color:#2b0808}
.catatan{color:#77808f;font-size:11px;line-height:1.6;margin-top:14px}
</style>
<div class=wrap>
  <h1><span id=dot class=dot></span> mochi dasai <small>web lewat kabel USB</small></h1>

  <div class=card>
    <div class=sp>
      <div class=cover id=cover>&#9835;</div>
      <div class=meta>
        <div class=play>Spotify <b id=spstatus>-</b></div>
        <div class=lagu id=judul>menunggu data...</div>
        <div class=artis id=artis>-</div>
      </div>
    </div>
    <div class=bar><i id=bar></i></div>
    <div class=waktu><span id=pos>0:00</span><span id=total>0:00</span></div>
  </div>

  <div class=card>
    <div class=chips>
      <span class=chip>Layar <b id=layar>-</b></span>
      <span class=chip>Heap <b id=heap>-</b></span>
      <span class=chip>WiFi <b id=wifi>-</b></span>
      <span class=chip>Mood <b id=mood>-</b></span>
    </div>
  </div>

  <div class=card>
    <h2>Layar</h2>
    <div class=row>
      <select id=pilih>
        <option value=0>wajah</option><option value=1>jam</option>
        <option value=2>navigasi</option><option value=3>cuaca</option>
        <option value=4>notif</option><option value=5>spotify</option>
        <option value=6>sistem</option><option value=7>baterai</option>
      </select>
      <button data-cmd="screen">Buka</button>
      <button data-cmd="next">Berikutnya</button>
    </div>
  </div>

  <div class=card>
    <h2>Mood</h2>
    <div class=grid>
      <button data-mood=0>Senang</button>
      <button data-mood=1>Sedih</button>
      <button data-mood=2>Marah</button>
      <button data-mood=3>Ngantuk</button>
      <button data-mood=4>Lapar</button>
    </div>
  </div>

  <div class=card>
    <h2>Aksi</h2>
    <div class=grid>
      <button data-cmd="feed">Kasih makan</button>
      <button data-cmd="clear">Hapus notif</button>
      <button data-cmd="refresh">Cuaca segar</button>
      <button data-cmd="pause">Jeda WiFi</button>
      <button class=merah data-cmd="restart">Restart ESP</button>
    </div>
  </div>

  <div class=card>
    <h2>Kirim notifikasi</h2>
    <div class=form>
      <input id=dari placeholder="pengirim" maxlength=20>
      <input id=pesan placeholder="pesan" maxlength=120>
      <button data-cmd="notify">Kirim</button>
    </div>
  </div>

  <div class=catatan>
    Halaman ini berjalan di PC. Perintah dikirim ke ESP32 lewat kabel COM8.
    Spotify diambil bridge dari akun yang sama dengan token
    <code>bridge/spotify_token.txt</code>. PC harus menyala.
  </div>
</div>
<div id=toast></div>
<script>
const $ = (id) => document.getElementById(id);
let toastTimer = 0;

function toast(teks, salah) {
  const t = $('toast');
  t.textContent = teks;
  t.className = 'tampil' + (salah ? ' salah' : '');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => { t.className = ''; }, 1800);
}

function durasi(ms) {
  const s = Math.max(0, Math.round(ms / 1000));
  return Math.floor(s / 60) + ':' + String(s % 60).padStart(2, '0');
}

function gambar(s) {
  $('dot').className = 'dot' + (s.usb ? ' ok' : '');
  const sp = s.spotify;
  const cover = $('cover');
  if (sp.img) {
    cover.style.backgroundImage = 'url("' + sp.img + '")';
    cover.textContent = '';
  } else {
    cover.style.backgroundImage = '';
    cover.textContent = '\u266B';
  }
  $('spstatus').textContent = sp.title
    ? (sp.playing ? 'sedang diputar' : 'dijeda')
    : (sp.error || 'tidak ada lagu');
  $('judul').textContent = sp.title || 'tidak ada lagu diputar';
  $('artis').textContent = sp.artist || '-';
  $('pos').textContent = durasi(sp.progress);
  $('total').textContent = durasi(sp.duration);
  $('bar').style.width = sp.duration
    ? Math.min(100, 100 * sp.progress / sp.duration) + '%' : '0%';
  $('layar').textContent = s.screen;
  $('heap').textContent = (s.heap / 1024).toFixed(0) + ' kB';
  $('wifi').textContent = s.sta === 3 ? 'tersambung' : 'tidak';
  $('mood').textContent = s.mood;
}

async function tarik() {
  try {
    const r = await fetch('/api/status', { cache: 'no-store' });
    gambar(await r.json());
  } catch (e) {
    $('dot').className = 'dot';
  }
}

async function cmd(q) {
  try {
    const r = await fetch('/cmd?' + q);
    const j = await r.json();
    toast(j.ok ? (j.pesan || 'dikirim') : (j.pesan || 'gagal'), !j.ok);
  } catch (e) {
    toast('bridge tidak menjawab', true);
  }
  tarik();
}

document.addEventListener('click', (e) => {
  const b = e.target.closest('button');
  if (!b) return;
  if (b.dataset.mood !== undefined) {
    cmd('c=mood&n=' + b.dataset.mood);
  } else if (b.dataset.cmd === 'screen') {
    cmd('c=screen&n=' + $('pilih').value);
  } else if (b.dataset.cmd === 'notify') {
    const dari = encodeURIComponent($('dari').value || 'web');
    const pesan = encodeURIComponent($('pesan').value || '');
    cmd('c=notify&from=' + dari + '&text=' + pesan);
  } else if (b.dataset.cmd) {
    cmd('c=' + b.dataset.cmd);
  }
});

tarik();
setInterval(tarik, 2000);
</script>`;

function mulaiWebUsb({ status, kirimCmd, kirimJamCuaca, port }) {
  const daftar = new Set(['next', 'screen', 'mood', 'feed', 'clear',
                          'refresh', 'pause', 'restart', 'notify']);

  function jawab(res, kode, body, tipe) {
    res.writeHead(kode, {
      'Content-Type': tipe || 'application/json',
      'Cache-Control': 'no-store',
    });
    res.end(body);
  }

  function jalankan(u) {
    const c = u.searchParams.get('c') || '';
    if (!daftar.has(c)) return { ok: false, pesan: 'perintah tidak dikenal' };
    if (!status.usb) return { ok: false, pesan: 'kabel/COM belum siap' };

    const n = parseInt(u.searchParams.get('n') || '0', 10);

    switch (c) {
      case 'next':
        kirimCmd('V\n');
        return { ok: true, pesan: 'layar berikutnya' };

      case 'screen':
        if (!(n >= 0 && n < NAMA_LAYAR.length))
          return { ok: false, pesan: 'layar tidak ada' };
        kirimCmd(`V${n}\n`);
        return { ok: true, pesan: 'buka ' + NAMA_LAYAR[n] };

      case 'mood':
        if (!(n >= 0 && n < NAMA_MOOD.length))
          return { ok: false, pesan: 'mood tidak ada' };
        kirimCmd(`M${n}\n`);
        status.mood = NAMA_MOOD[n];
        return { ok: true, pesan: 'mood ' + NAMA_MOOD[n] };

      case 'feed':
        kirimCmd('F\n');
        return { ok: true, pesan: 'kasih makan' };

      case 'clear':
        kirimCmd('C\n');
        return { ok: true, pesan: 'notif dihapus' };

      case 'refresh':
        kirimJamCuaca();
        return { ok: true, pesan: 'cuaca + jam diperbarui' };

      case 'pause':
        kirimCmd('Q\n');
        return { ok: true, pesan: 'jeda/aktifkan WiFi' };

      case 'restart':
        kirimCmd('R\n');
        return { ok: true, pesan: 'ESP restart' };

      case 'notify': {
        const dari = bersih(u.searchParams.get('from') || 'web', 20) || 'web';
        const teks = bersih(u.searchParams.get('text') || '', 120);
        if (!teks) return { ok: false, pesan: 'pesan masih kosong' };
        kirimCmd(`N${dari}|${teks}\n`);
        return { ok: true, pesan: 'notif dikirim' };
      }
    }
    return { ok: false, pesan: 'tidak ada aksi' };
  }

  const server = http.createServer((req, res) => {
    let u;
    try {
      u = new URL(req.url, 'http://localhost');
    } catch (_) {
      jawab(res, 400, '{"ok":false}');
      return;
    }

    if (u.pathname === '/' || u.pathname === '/index.html') {
      jawab(res, 200, PAGE, 'text/html; charset=utf-8');
    } else if (u.pathname === '/api/status') {
      jawab(res, 200, JSON.stringify(buatSnapshot(status)));
    } else if (u.pathname === '/cmd') {
      jawab(res, 200, JSON.stringify(jalankan(u)));
    } else {
      jawab(res, 404, '{"ok":false,"pesan":"tidak ada"}');
    }
  });

  server.on('error', (e) => {
    console.error(`[web] gagal buka port ${port}: ${e.message}`);
  });

  server.listen(port, '0.0.0.0', () => {
    console.log(`[web] http://localhost:${port}/`);
    for (const ip of ipLokal()) console.log(`[web] http://${ip}:${port}/  (dari HP)`);
  });

  return server;
}

module.exports = { mulaiWebUsb };
