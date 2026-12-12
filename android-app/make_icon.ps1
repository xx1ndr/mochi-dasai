# Membuat ulang ikon aplikasi Mochi Dasai tanpa tool desain.
# Menggambar langsung dengan System.Drawing (GDI+), lalu memperkecil ke semua
# ukuran mipmap. Jalankan: powershell -ExecutionPolicy Bypass -File make_icon.ps1
#
# Konsep: mochi krim gemuk dengan wajah dasai (mata besar + mulut ω) dan satu
# gigitan di kanan-atas. Gigitan dibuat sebagai lubang transparan supaya latar
# adaptive icon tetap terlihat rapi.
#
# Hasil:
#   res/mipmap-*/ic_launcher.png             ikon lama (API < 26), latar penuh
#   res/drawable/ic_launcher.png             cadangan 192 px
#   res/drawable/ic_launcher_foreground.png  lapisan depan adaptive icon (432)
#   res/drawable/ic_launcher_monochrome.png  ikon tema Material You (432)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$root = Split-Path -Parent $MyInvocation.MyCommand.Path
$design = 1024

# ---------- palet ----------
$ink        = [System.Drawing.Color]::FromArgb(255, 26, 36, 31)
$creamTop   = [System.Drawing.Color]::FromArgb(255, 255, 254, 249)
$creamMid   = [System.Drawing.Color]::FromArgb(255, 250, 244, 231)
$creamBot   = [System.Drawing.Color]::FromArgb(255, 229, 210, 181)
$blush      = [System.Drawing.Color]::FromArgb(112, 241, 148, 141)
$mintHi     = [System.Drawing.Color]::FromArgb(255, 96, 234, 178)
$mintLo     = [System.Drawing.Color]::FromArgb(255, 32, 170, 123)
$mintRim    = [System.Drawing.Color]::FromArgb(150, 61, 220, 151)
$bgTop      = [System.Drawing.Color]::FromArgb(255, 29, 74, 55)
$bgMid      = [System.Drawing.Color]::FromArgb(255, 15, 35, 27)
$bgBot      = [System.Drawing.Color]::FromArgb(255, 7, 13, 11)
$white      = [System.Drawing.Color]::White

function New-RoundedPath([float]$x, [float]$y, [float]$w, [float]$h, [float]$r) {
  $p = New-Object System.Drawing.Drawing2D.GraphicsPath
  $d = $r * 2
  $p.AddArc($x, $y, $d, $d, 180, 90)
  $p.AddArc($x + $w - $d, $y, $d, $d, 270, 90)
  $p.AddArc($x + $w - $d, $y + $h - $d, $d, $d, 0, 90)
  $p.AddArc($x, $y + $h - $d, $d, $d, 90, 90)
  $p.CloseFigure()
  return $p
}

function New-SoftBrush([System.Drawing.RectangleF]$rect, $c1, $c2, $c3, [float]$angle) {
  $br = New-Object System.Drawing.Drawing2D.LinearGradientBrush($rect, $c1, $c2, $angle)
  $blend = New-Object System.Drawing.Drawing2D.ColorBlend(3)
  $blend.Colors = @($c1, $c2, $c3)
  $blend.Positions = @(0.0, 0.55, 1.0)
  $br.InterpolationColors = $blend
  return $br
}

# Badan mochi: gundukan krim, lebar 600, tinggi 506, pusat (512,512).
function New-BlobPath {
  $p = New-Object System.Drawing.Drawing2D.GraphicsPath
  $p.AddBezier(212, 500, 212, 380, 300, 312, 402, 280)
  $p.AddBezier(402, 280, 462, 258, 562, 258, 622, 280)
  $p.AddBezier(622, 280, 724, 312, 812, 380, 812, 500)
  $p.AddBezier(812, 500, 815, 618, 744, 712, 638, 748)
  $p.AddBezier(638, 748, 588, 764, 436, 764, 386, 748)
  $p.AddBezier(386, 748, 280, 712, 209, 618, 212, 500)
  $p.CloseFigure()
  return $p
}

# Daun mint: duduk di bahu kiri mochi, ujung ke atas-kiri.
# Pangkal (438,344) di atas krim, ujung (332,240) sedikit keluar badan.
function New-LeafPath {
  $p = New-Object System.Drawing.Drawing2D.GraphicsPath
  $p.AddBezier(438, 344, 431, 281, 383, 248, 332, 240)
  $p.AddBezier(332, 240, 341, 290, 375, 339, 438, 344)
  $p.CloseFigure()
  return $p
}

function Add-Glow($g, $cx, $cy, $rx, $ry, $color) {
  $p = New-Object System.Drawing.Drawing2D.GraphicsPath
  $p.AddEllipse($cx - $rx, $cy - $ry, $rx * 2, $ry * 2)
  $br = New-Object System.Drawing.Drawing2D.PathGradientBrush($p)
  $br.CenterColor = $color
  $br.SurroundColors = [System.Drawing.Color[]]@([System.Drawing.Color]::Transparent)
  $br.CenterPoint = New-Object System.Drawing.PointF($cx, $cy)
  $g.FillPath($br, $p)
  $br.Dispose(); $p.Dispose()
}

# Lapisan badan (transparan): mochi + daun mint + wajah. Terpisah dari latar
# supaya ikon adaptive dan ikon lama memakai bentuk yang sama.
function New-BodyLayer([bool]$mono) {
  $bmp = New-Object System.Drawing.Bitmap($design, $design, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = 'AntiAlias'
  $g.PixelOffsetMode = 'HighQuality'
  $g.CompositingQuality = 'HighQuality'
  $g.Clear([System.Drawing.Color]::Transparent)

  $blob = New-BlobPath

  if ($mono) {
    $g.FillPath((New-Object System.Drawing.SolidBrush($white)), $blob)
  } else {
    $bodyBr = New-SoftBrush (New-Object System.Drawing.RectangleF(212, 258, 600, 506)) $creamTop $creamMid $creamBot 90
    $g.FillPath($bodyBr, $blob)
    $bodyBr.Dispose()

    $g.SetClip($blob)

    # bayangan hangat di perut bawah
    $sh = New-Object System.Drawing.Drawing2D.LinearGradientBrush(
        (New-Object System.Drawing.RectangleF(212, 552, 600, 212)),
        [System.Drawing.Color]::FromArgb(0, 198, 164, 120),
        [System.Drawing.Color]::FromArgb(84, 198, 164, 120), 90)
    $g.FillRectangle($sh, 212, 552, 600, 212)
    $sh.Dispose()

    # kilau atas
    $hi = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(118, 255, 255, 255))
    $g.FillEllipse($hi, 292, 306, 300, 86)
    $hi.Dispose()

    # rim light mint di sisi kanan-bawah
    $rim = New-Object System.Drawing.Pen($mintRim, 11)
    $rim.StartCap = 'Round'; $rim.EndCap = 'Round'
    $g.DrawBezier($rim, 806, 512, 806, 610, 736, 700, 634, 740)
    $rim.Dispose()

    # pipi blush
    $bl = New-Object System.Drawing.SolidBrush($blush)
    $g.FillEllipse($bl, 302, 552, 104, 50)
    $g.FillEllipse($bl, 618, 552, 104, 50)
    $bl.Dispose()

    $g.ResetClip()
  }

  # mata besar
  if ($mono) {
    $g.CompositingMode = [System.Drawing.Drawing2D.CompositingMode]::SourceCopy
    $hole = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::Transparent)
  } else {
    $hole = New-Object System.Drawing.SolidBrush($ink)
  }
  $g.FillEllipse($hole, 387, 414, 92, 118)
  $g.FillEllipse($hole, 545, 414, 92, 118)

  # mulut "ω"
  $penColor = $(if ($mono) { [System.Drawing.Color]::Transparent } else { $ink })
  $pen = New-Object System.Drawing.Pen($penColor, 15)
  $pen.StartCap = 'Round'; $pen.EndCap = 'Round'
  $g.CompositingMode = $(if ($mono) { [System.Drawing.Drawing2D.CompositingMode]::SourceCopy } else { [System.Drawing.Drawing2D.CompositingMode]::SourceOver })
  $g.DrawArc($pen, 460, 552, 52, 46, 0, 180)
  $g.DrawArc($pen, 508, 552, 52, 46, 0, 180)
  $pen.Dispose()
  $g.CompositingMode = [System.Drawing.Drawing2D.CompositingMode]::SourceOver

  # kilau kecil di mata
  if (-not $mono) {
    $sp = New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(235, 255, 255, 255))
    $g.FillEllipse($sp, 403, 431, 25, 25)
    $g.FillEllipse($sp, 561, 431, 25, 25)
    $sp.Dispose()
  }

  # daun mint menempel di bahu kiri (bayangannya dibatasi di badan)
  if (-not $mono) {
    $leaf = New-LeafPath

    $g.SetClip($blob)
    $leafShadow = New-Object System.Drawing.Drawing2D.GraphicsPath
    $leafShadow.AddBezier(452, 360, 445, 297, 397, 264, 346, 256)
    $leafShadow.AddBezier(346, 256, 355, 306, 389, 355, 452, 360)
    $leafShadow.CloseFigure()
    $g.FillPath((New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(55, 120, 96, 60))), $leafShadow)
    $leafShadow.Dispose()
    $g.ResetClip()

    $leafBr = New-SoftBrush (New-Object System.Drawing.RectangleF(318, 232, 130, 120)) $mintHi $mintLo $mintLo 60
    $g.FillPath($leafBr, $leaf)
    $leafBr.Dispose()

    $rib = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(110, 10, 58, 41), 6)
    $rib.StartCap = 'Round'; $rib.EndCap = 'Round'
    $g.DrawBezier($rib, 430, 338, 400, 306, 364, 268, 342, 248)
    $rib.Dispose()
    $leaf.Dispose()
  }

  $g.Dispose()
  $blob.Dispose()
  return $bmp
}

function New-Scene([bool]$withBg, [bool]$mono) {
  $bmp = New-Object System.Drawing.Bitmap($design, $design, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($bmp)
  $g.SmoothingMode = 'AntiAlias'
  $g.InterpolationMode = 'HighQualityBicubic'
  $g.PixelOffsetMode = 'HighQuality'
  $g.CompositingQuality = 'HighQuality'
  $g.Clear([System.Drawing.Color]::Transparent)

  if ($withBg) {
    $bgPath = New-RoundedPath 0 0 $design $design 232
    $bgBr = New-SoftBrush (New-Object System.Drawing.RectangleF(0, 0, $design, $design)) $bgTop $bgMid $bgBot 62
    $g.FillPath($bgBr, $bgPath)
    $bgBr.Dispose()
    if (-not $mono) {
      # garis tepi tipis supaya ikon tetap terlihat di wallpaper terang
      $edge = New-Object System.Drawing.Pen([System.Drawing.Color]::FromArgb(34, 255, 255, 255), 6)
      $g.DrawPath($edge, $bgPath)
      $edge.Dispose()
    }
    $bgPath.Dispose()
  }

  if (-not $mono) {
    Add-Glow $g 512 484 468 396 $([System.Drawing.Color]::FromArgb(74, 61, 220, 151))
    if ($withBg) {
      Add-Glow $g 336 252 310 250 $([System.Drawing.Color]::FromArgb(22, 255, 255, 255))
    }
    # bayangan lembut di bawah mochi
    $g.FillEllipse((New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(38, 0, 0, 0))), 196, 736, 632, 140)
    $g.FillEllipse((New-Object System.Drawing.SolidBrush([System.Drawing.Color]::FromArgb(78, 0, 0, 0))), 268, 762, 488, 82)
  }

  $body = New-BodyLayer $mono
  $g.DrawImage($body, 0, 0, $design, $design)
  $body.Dispose()

  $g.Dispose()
  return $bmp
}

function Save-Scaled($master, [string]$path, [int]$size, [double]$contentScale = 1.0) {
  $out = New-Object System.Drawing.Bitmap($size, $size, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
  $g = [System.Drawing.Graphics]::FromImage($out)
  $g.SmoothingMode = 'AntiAlias'
  $g.InterpolationMode = 'HighQualityBicubic'
  $g.PixelOffsetMode = 'HighQuality'
  $g.CompositingQuality = 'HighQuality'
  $g.Clear([System.Drawing.Color]::Transparent)

  $s = $size * $contentScale
  $off = ($size - $s) / 2.0
  $dst = New-Object System.Drawing.RectangleF($off, $off, $s, $s)
  $src = New-Object System.Drawing.RectangleF(0, 0, $design, $design)
  $g.DrawImage($master, $dst, $src, [System.Drawing.GraphicsUnit]::Pixel)
  $g.Dispose()

  $dir = Split-Path -Parent $path
  if (-not (Test-Path $dir)) { New-Item -ItemType Directory -Force -Path $dir | Out-Null }
  $out.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
  $out.Dispose()
  Write-Host ("  {0,-58} {1,4} px" -f $path.Replace($root + '\', ''), $size)
}

Write-Host 'ikon: membuat master...'
$legacy = New-Scene $true $false
$fore   = New-Scene $false $false
$mono   = New-Scene $false $true

Write-Host 'ikon: menulis mipmap...'
$legacySizes = @{ 'mdpi' = 48; 'hdpi' = 72; 'xhdpi' = 96; 'xxhdpi' = 144; 'xxxhdpi' = 192 }
foreach ($k in $legacySizes.Keys) {
  Save-Scaled $legacy (Join-Path $root "res\mipmap-$k\ic_launcher.png") $legacySizes[$k] 1.0
}
Save-Scaled $legacy (Join-Path $root 'res\drawable\ic_launcher.png') 192 1.0

# Lapisan adaptive: komposisi sudah muat di area aman 66dp/108dp, jadi skala 1.0.
Save-Scaled $fore (Join-Path $root 'res\drawable\ic_launcher_foreground.png') 432 1.0
Save-Scaled $mono (Join-Path $root 'res\drawable\ic_launcher_monochrome.png') 432 1.0

$legacy.Dispose(); $fore.Dispose(); $mono.Dispose()
Write-Host 'ikon: selesai.'
