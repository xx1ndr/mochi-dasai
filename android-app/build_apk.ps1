<#
  build_apk.ps1 - build APK Mochi Dasai tanpa Gradle.
  Pakai aapt2 + javac + d8 + zipalign + apksigner dari Android SDK.
  Output: android-app/MochiDasai.apk
#>

$ErrorActionPreference = 'Stop'

$Here   = Split-Path -Parent $MyInvocation.MyCommand.Path
$Proj   = $Here
$OutApk = Join-Path $Proj 'MochiDasai.apk'
$Build  = Join-Path $Proj 'build'

# --- lokasi tool ---------------------------------------------------------
$Sdk = if ($env:ANDROID_HOME) { $env:ANDROID_HOME }
       elseif ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT }
       else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
if (-not (Test-Path $Sdk)) { throw "Android SDK tidak ditemukan: $Sdk" }

$Bt = Get-ChildItem (Join-Path $Sdk 'build-tools') -Directory |
      Sort-Object { [version]$_.Name } -Descending | Select-Object -First 1
if (-not $Bt) { throw "build-tools tidak ada di $Sdk\build-tools" }
$BtDir = $Bt.FullName

$Aapt2     = Join-Path $BtDir 'aapt2.exe'
$Aapt      = Join-Path $BtDir 'aapt.exe'
$ZipAlign  = Join-Path $BtDir 'zipalign.exe'
$D8        = Join-Path $BtDir 'd8.bat'
$ApkSigner = Join-Path $BtDir 'apksigner.bat'
foreach ($t in @($Aapt2, $Aapt, $ZipAlign, $D8, $ApkSigner)) {
  if (-not (Test-Path $t)) { throw "tool tidak ada: $t" }
}

# platform stabil: utamakan android-34, lalu 35, lalu tertinggi
$Platforms = Get-ChildItem (Join-Path $Sdk 'platforms') -Directory |
             Where-Object { $_.Name -match '^android-(\d+)$' } |
             Sort-Object { [int]($_.Name -replace '^android-','') } -Descending
$Platform = $Platforms | Where-Object { $_.Name -eq 'android-34' } | Select-Object -First 1
if (-not $Platform) { $Platform = $Platforms | Where-Object { $_.Name -eq 'android-35' } | Select-Object -First 1 }
if (-not $Platform) { $Platform = $Platforms | Select-Object -First 1 }
if (-not $Platform) { throw "platform android tidak ada" }
$AndroidJar = Join-Path $Platform.FullName 'android.jar'
$PlatformNum = [int]($Platform.Name -replace '^android-','')

# JDK: JAVA_HOME dulu, lalu gradle jdks, lalu Program Files
$Java = $null; $Javac = $null; $Keytool = $null
$candidates = @()
if ($env:JAVA_HOME) { $candidates += $env:JAVA_HOME }
$gradleJdks = Join-Path $env:USERPROFILE '.gradle\jdks'
if (Test-Path $gradleJdks) {
  $candidates += (Get-ChildItem $gradleJdks -Directory | Select-Object -ExpandProperty FullName)
}
$candidates += @(
  'C:\Program Files\Eclipse Adoptium',
  'C:\Program Files\Java',
  'C:\Program Files\Microsoft'
)
foreach ($c in $candidates) {
  if (-not $c -or -not (Test-Path $c)) { continue }
  $j = Get-ChildItem $c -Filter java.exe -Recurse -ErrorAction SilentlyContinue | Select-Object -First 1
  if ($j) { $Java = $j.FullName; break }
}
if (-not $Java) { throw "java.exe tidak ditemukan. Set JAVA_HOME ke JDK 17/21." }
$JavaHome = Split-Path -Parent (Split-Path -Parent $Java)
$Javac    = Join-Path $JavaHome 'bin\javac.exe'
$Keytool  = Join-Path $JavaHome 'bin\keytool.exe'
foreach ($t in @($Java, $Javac, $Keytool)) {
  if (-not (Test-Path $t)) { throw "JDK tidak lengkap, tidak ada: $t" }
}
$env:JAVA_HOME = $JavaHome
$env:PATH = (Join-Path $JavaHome 'bin') + ';' + $env:PATH

Write-Host "SDK       : $Sdk"
Write-Host "build-tools: $($Bt.Name)"
Write-Host "platform  : $($Platform.Name)"
Write-Host "JDK       : $JavaHome"

# --- bersihkan -----------------------------------------------------------
if (Test-Path $Build) { Remove-Item $Build -Recurse -Force }
New-Item -ItemType Directory -Force -Path $Build | Out-Null
$ResFlat = Join-Path $Build 'res'
$Gen     = Join-Path $Build 'gen'
$Classes = Join-Path $Build 'classes'
$DexDir  = Join-Path $Build 'dex'
foreach ($d in @($ResFlat, $Gen, $Classes, $DexDir)) {
  New-Item -ItemType Directory -Force -Path $d | Out-Null
}

# --- 1. resource ---------------------------------------------------------
Write-Host '[1/6] compile resource...'
& $Aapt2 compile --dir (Join-Path $Proj 'res') -o $ResFlat
if ($LASTEXITCODE -ne 0) { throw "aapt2 compile gagal" }

$Flat = Get-ChildItem $ResFlat -Filter '*.flat' -Recurse
if (-not $Flat) { throw "tidak ada resource .flat" }

Write-Host '[2/6] link resource + manifest...'
$Unsigned = Join-Path $Build 'unsigned.apk'
$LinkArgs = @(
  'link',
  '-o', $Unsigned,
  '-I', $AndroidJar,
  '--manifest', (Join-Path $Proj 'AndroidManifest.xml'),
  '--java', $Gen,
  '--min-sdk-version', '23',
  '--version-code', '1',
  '--version-name', '1.0',
  '--auto-add-overlay'
) + ($Flat | ForEach-Object { $_.FullName })
& $Aapt2 @LinkArgs
if ($LASTEXITCODE -ne 0) { throw "aapt2 link gagal" }

# --- 2. java -------------------------------------------------------------
Write-Host '[3/6] javac...'
$Sources = @(Get-ChildItem (Join-Path $Proj 'src') -Filter '*.java' -Recurse |
             Select-Object -ExpandProperty FullName)
$Sources += @(Get-ChildItem $Gen -Filter '*.java' -Recurse |
              Select-Object -ExpandProperty FullName)
if (-not $Sources) { throw "tidak ada file java" }

$JavacLog = Join-Path $Build 'javac.log'
$ea = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
& $Javac -source 8 -target 8 -encoding UTF-8 -Xlint:-options `
  -bootclasspath $AndroidJar -classpath $AndroidJar `
  -d $Classes @Sources 2>&1 | Tee-Object -FilePath $JavacLog | Out-Null
$javacCode = $LASTEXITCODE
$ErrorActionPreference = $ea
if ($javacCode -ne 0) {
  Get-Content $JavacLog
  throw "javac gagal"
}

# --- 3. dex --------------------------------------------------------------
Write-Host '[4/6] d8 (dex)...'
$ClassFiles = Get-ChildItem $Classes -Filter '*.class' -Recurse |
              Select-Object -ExpandProperty FullName
if (-not $ClassFiles) { throw "tidak ada .class hasil javac" }

& $D8 --release --min-api 23 --lib $AndroidJar --output $DexDir @ClassFiles
if ($LASTEXITCODE -ne 0) { throw "d8 gagal" }
$Dex = Join-Path $DexDir 'classes.dex'
if (-not (Test-Path $Dex)) { throw "classes.dex tidak dihasilkan" }

# --- 4. masukkan dex ke apk ---------------------------------------------
Write-Host '[5/6] masukkan dex & zipalign...'
Push-Location $DexDir
try {
  & $Aapt add $Unsigned 'classes.dex'
  if ($LASTEXITCODE -ne 0) { throw "aapt add gagal" }
} finally { Pop-Location }

$Aligned = Join-Path $Build 'aligned.apk'
& $ZipAlign -f -p 4 $Unsigned $Aligned
if ($LASTEXITCODE -ne 0) { throw "zipalign gagal" }

# --- 5. tanda tangan -----------------------------------------------------
Write-Host '[6/6] tanda tangan (debug keystore)...'
$Ks = Join-Path $env:USERPROFILE '.android\debug.keystore'
if (-not (Test-Path $Ks)) {
  New-Item -ItemType Directory -Force -Path (Split-Path $Ks) | Out-Null
  & $Keytool -genkeypair -v -keystore $Ks -storepass android `
    -alias androiddebugkey -keypass android `
    -keyalg RSA -keysize 2048 -validity 10000 `
    -dname 'CN=Android Debug,O=Android,C=US'
  if ($LASTEXITCODE -ne 0) { throw "keytool gagal membuat debug keystore" }
}

if (Test-Path $OutApk) { Remove-Item $OutApk -Force }
& $ApkSigner sign --ks $Ks --ks-pass pass:android --key-pass pass:android `
  --ks-key-alias androiddebugkey --out $OutApk $Aligned
if ($LASTEXITCODE -ne 0) { throw "apksigner gagal" }

Write-Host ''
Write-Host 'verifikasi:'
& $ApkSigner verify --verbose --print-certs $OutApk
if ($LASTEXITCODE -ne 0) { throw "APK tidak valid" }

$f = Get-Item $OutApk
Write-Host ''
Write-Host ("OK  {0}  ({1:N1} KB)" -f $f.FullName, ($f.Length / 1KB))
