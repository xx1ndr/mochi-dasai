# Pasang pre-commit hook di repo ini (sekali saja per clone).
#   powershell -ExecutionPolicy Bypass -File scripts/pasang_hook.ps1

$root = git rev-parse --show-toplevel
$hookDir = Join-Path $root '.git/hooks'
New-Item -ItemType Directory -Force -Path $hookDir | Out-Null

$hook = @'
#!/bin/sh
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "$(git rev-parse --show-toplevel)/scripts/cek_rahasia.ps1" || exit 1
'@

$path = Join-Path $hookDir 'pre-commit'
Set-Content -Path $path -Value $hook -Encoding ASCII -NoNewline
Add-Content -Path $path -Value "`n" -NoNewline
Write-Host "Hook terpasang: $path"
Write-Host "Setiap commit akan dicek dulu oleh scripts/cek_rahasia.ps1"
