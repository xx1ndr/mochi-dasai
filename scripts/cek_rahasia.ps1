# Cek file yang di-stage sebelum commit: tolak token / secret / client id.
# Dipanggil otomatis oleh .git/hooks/pre-commit (lihat README bagian Keamanan).
# Jalankan manual: powershell -File scripts/cek_rahasia.ps1

$ErrorActionPreference = 'Stop'
Set-Location (git rev-parse --show-toplevel)

$files = git diff --cached --name-only --diff-filter=ACM
if (-not $files) { exit 0 }

# File yang memang tidak boleh pernah masuk repo.
$blockedNames = @(
  'include/config_local.h'
)

$patterns = @(
  @{ name = 'Telegram bot token';  re = 'bot[0-9]{6,}:[A-Za-z0-9_-]{30,}' },
  @{ name = 'Spotify client id/secret (32 hex)'; re = '\b[0-9a-fA-F]{32}\b' },
  @{ name = 'refresh token panjang'; re = 'refresh_token\s*[=:]\s*[A-Za-z0-9_.-]{40,}' },
  @{ name = 'private key';         re = 'BEGIN [A-Z ]*PRIVATE KEY' },
  @{ name = 'password WiFi asli';  re = 'WIFI_PASS\s+"(?!\s*"|<|PASSWORD|xxx|isi_|kamu|\.\.\.)[^"]{6,}"' }
)

$bad = @()

foreach ($f in $files) {
  if ($blockedNames -contains $f) {
    $bad += "$f  -> file kredensial tidak boleh di-commit"
    continue
  }
  if ($f -match 'package-lock\.json$' -or $f -match '\.(png|jpg|gif|bin|elf|hex)$') { continue }

  $content = git show ":$f" 2>$null
  if (-not $content) { continue }
  foreach ($p in $patterns) {
    if ($content -match $p.re) {
      $bad += "$f  -> terdeteksi $($p.name)"
    }
  }
}

if ($bad.Count -gt 0) {
  Write-Host ''
  Write-Host 'COMMIT DIBATALKAN: ada kemungkinan rahasia di file berikut.' -ForegroundColor Red
  $bad | ForEach-Object { Write-Host "  $_" -ForegroundColor Yellow }
  Write-Host ''
  Write-Host 'Simpan nilai itu di include/config_local.h atau bridge/spotify_token.txt' -ForegroundColor Gray
  Write-Host '(keduanya gitignored), atau hapus dari file lalu stage ulang.' -ForegroundColor Gray
  Write-Host 'Kalau ini false positive: git commit --no-verify' -ForegroundColor Gray
  Write-Host ''
  exit 1
}

exit 0
