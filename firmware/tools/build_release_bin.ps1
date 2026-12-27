# ============================================================================
# GP1247AI V4.0 (ESP32-S3-N16R8) — Release builder
#   1) PlatformIO clean build (project firmware dir, build_dir under %TEMP%)
#   2) Copy/verify release\bin\esptool.exe
#   3) Merge bootloader(0x0) + partitions(0x8000) + boot_app0(0xE000) +
#      firmware(0x10000) into release\bin\VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin
#      with --flash-mode dio --flash-freq 80m --flash-size 16MB
#      (verified against PlatformIO's actual esptool upload command line)
#   4) Verify binary headers at 0x0 / 0x8000 / 0xE000 / 0x10000
#   5) Compile tools\VFD_Flasher.cs -> release\VFD_Flasher.exe (Windows csc.exe)
# ============================================================================
$ErrorActionPreference = "Stop"
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

$Root    = Split-Path -Parent $PSScriptRoot
$Rel     = Join-Path $Root "release"
$RelBin  = Join-Path $Rel "bin"
$OutBin  = Join-Path $RelBin "VFD_Terminal_V4.0_GP1247AI_N16R8_full.bin"
$Ver     = "V4.0"

Write-Host "============================================================================" -ForegroundColor Cyan
Write-Host "  GP1247AI $Ver (ESP32-S3-N16R8) — Release full.bin + VFD_Flasher.exe builder" -ForegroundColor Cyan
Write-Host "============================================================================" -ForegroundColor Cyan

if (-not $env:USERPROFILE)  { $env:USERPROFILE  = [Environment]::GetFolderPath("UserProfile") }
if (-not $env:LOCALAPPDATA) { $env:LOCALAPPDATA = [Environment]::GetFolderPath("LocalApplicationData") }
if (-not $env:TEMP)         { $env:TEMP         = [System.IO.Path]::GetTempPath() }

# --- 1) Locate PlatformIO ---------------------------------------------------
$pioCandidates = New-Object System.Collections.Generic.List[string]
if ($env:PLATFORMIO_EXE) { $pioCandidates.Add($env:PLATFORMIO_EXE) }
$pioCandidates.Add((Join-Path $env:LOCALAPPDATA "Temp\pio_venv\Scripts\platformio.exe"))
$pioCandidates.Add((Join-Path $env:USERPROFILE ".platformio\penv\Scripts\platformio.exe"))
$cmd = Get-Command platformio -ErrorAction SilentlyContinue
if ($cmd) { $pioCandidates.Add($cmd.Source) }
$cmd = Get-Command pio -ErrorAction SilentlyContinue
if ($cmd) { $pioCandidates.Add($cmd.Source) }
$Pio = $null
foreach ($c in $pioCandidates) {
    if ($c -and (Test-Path -LiteralPath $c)) { $Pio = $c; break }
}
if (-not $Pio) {
    Write-Host "[ERROR] PlatformIO executable not found (tried pio_venv / .platformio / PATH)." -ForegroundColor Red
    exit 1
}
Write-Host "[ENV] PlatformIO : $Pio" -ForegroundColor Gray

# --- 2) PlatformIO clean build ---------------------------------------------
Write-Host "`n[1/5] PlatformIO clean build (firmware dir)..." -ForegroundColor Green
$env:PLATFORMIO_SETTING_ENABLE_TELEMETRY = "no"
& $Pio run -d $Root -t clean
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] PlatformIO clean failed!" -ForegroundColor Red; exit 1 }
& $Pio run -d $Root
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] PlatformIO build failed!" -ForegroundColor Red; exit 1 }

# --- 3) Locate build artifacts ---------------------------------------------
$Build = Join-Path $env:TEMP "gp1247_fw_build\vfd_terminal_s3"
if (-not (Test-Path -LiteralPath (Join-Path $Build "bootloader.bin"))) {
    $hit = Get-ChildItem -Path (Join-Path $env:TEMP "gp1247_fw_build") -Recurse -Filter "bootloader.bin" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($hit) { $Build = $hit.DirectoryName }
}
$BinBoot = Join-Path $Build "bootloader.bin"
$BinPart = Join-Path $Build "partitions.bin"
$BinApp  = Join-Path $Build "firmware.bin"
foreach ($f in @($BinBoot, $BinPart, $BinApp)) {
    if (-not (Test-Path -LiteralPath $f)) { Write-Host "[ERROR] Missing build artifact: $f" -ForegroundColor Red; exit 1 }
}

$BootApp0 = Join-Path $env:USERPROFILE ".platformio\packages\framework-arduinoespressif32\tools\partitions\boot_app0.bin"
if (-not (Test-Path -LiteralPath $BootApp0)) {
    $hit = Get-ChildItem -Path (Join-Path $env:USERPROFILE ".platformio\packages") -Recurse -Filter "boot_app0.bin" -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($hit) { $BootApp0 = $hit.FullName }
}
if (-not (Test-Path -LiteralPath $BootApp0)) { Write-Host "[ERROR] boot_app0.bin not found in PlatformIO packages!" -ForegroundColor Red; exit 1 }

Write-Host "  bootloader : $BinBoot ($((Get-Item -LiteralPath $BinBoot).Length) B)" -ForegroundColor Gray
Write-Host "  partitions : $BinPart ($((Get-Item -LiteralPath $BinPart).Length) B)" -ForegroundColor Gray
Write-Host "  boot_app0  : $BootApp0 ($((Get-Item -LiteralPath $BootApp0).Length) B)" -ForegroundColor Gray
Write-Host "  firmware   : $BinApp ($((Get-Item -LiteralPath $BinApp).Length) B)" -ForegroundColor Gray

# --- 4) esptool + merge full.bin -------------------------------------------
New-Item -ItemType Directory -Force -Path $RelBin | Out-Null
$Esptool = Join-Path $RelBin "esptool.exe"
if (-not (Test-Path -LiteralPath $Esptool)) {
    $legacy = ".\legacy_ref\release\bin\esptool.exe"
    if (Test-Path -LiteralPath $legacy) {
        Copy-Item -LiteralPath $legacy -Destination $Esptool -Force
        Write-Host "  copied esptool.exe from legacy release (read-only source)" -ForegroundColor Gray
    }
}
if (-not (Test-Path -LiteralPath $Esptool)) { Write-Host "[ERROR] release\bin\esptool.exe missing!" -ForegroundColor Red; exit 1 }

Write-Host "`n[2/5] Merging full.bin (offsets verified from PlatformIO upload command)..." -ForegroundColor Green
# Verified against `pio run -v -t upload`:
#   write_flash -z --flash_mode dio --flash_freq 80m --flash_size 16MB
#     0x0000 bootloader.bin 0x8000 partitions.bin 0xe000 boot_app0.bin 0x10000 firmware.bin
& $Esptool --chip esp32s3 merge-bin -o $OutBin --flash-mode dio --flash-freq 80m --flash-size 16MB `
    0x0 $BinBoot 0x8000 $BinPart 0xe000 $BootApp0 0x10000 $BinApp
if ($LASTEXITCODE -ne 0) {
    & $Esptool --chip esp32s3 merge_bin -o $OutBin --flash_mode dio --flash_freq 80m --flash_size 16MB `
        0x0 $BinBoot 0x8000 $BinPart 0xe000 $BootApp0 0x10000 $BinApp
}
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] merge-bin failed!" -ForegroundColor Red; exit 1 }

# --- 5) Verify headers at key offsets --------------------------------------
Write-Host "`n[3/5] Verifying merged binary headers..." -ForegroundColor Green
$fs = [System.IO.File]::OpenRead($OutBin)
try {
    $hdr = New-Object byte[] 16
    function Read-At([long]$off) {
        $fs.Seek($off, [System.IO.SeekOrigin]::Begin) | Out-Null
        return $fs.ReadByte()
    }
    $b0 = Read-At 0x0
    $b8000_0 = Read-At 0x8000
    $b8000_1 = Read-At 0x8001
    $fs.Seek(0xE000, [System.IO.SeekOrigin]::Begin) | Out-Null
    $bE000 = New-Object byte[] 16
    $fs.Read($bE000, 0, 16) | Out-Null
    $b10000 = Read-At 0x10000

    $bootApp0Bytes = [System.IO.File]::ReadAllBytes($BootApp0)
    $e000Ok = $true
    for ($i = 0; $i -lt 16; $i++) { if ($bE000[$i] -ne $bootApp0Bytes[$i]) { $e000Ok = $false; break } }

    Write-Host ("  0x00000 : 0x{0:X2} (expect 0xE9 bootloader) -> {1}" -f $b0, $(if ($b0 -eq 0xE9) { "OK" } else { "BAD" }))
    Write-Host ("  0x08000 : 0x{0:X2} 0x{1:X2} (expect 0xAA 0x50 partition table) -> {2}" -f $b8000_0, $b8000_1, $(if ($b8000_0 -eq 0xAA -and $b8000_1 -eq 0x50) { "OK" } else { "BAD" }))
    Write-Host ("  0x0E000 : {0} (expect boot_app0.bin) -> {1}" -f ([BitConverter]::ToString($bE000)), $(if ($e000Ok) { "OK" } else { "BAD" }))
    Write-Host ("  0x10000 : 0x{0:X2} (expect 0xE9 app) -> {1}" -f $b10000, $(if ($b10000 -eq 0xE9) { "OK" } else { "BAD" }))
    if ($b0 -ne 0xE9 -or $b8000_0 -ne 0xAA -or $b8000_1 -ne 0x50 -or -not $e000Ok -or $b10000 -ne 0xE9) {
        Write-Host "[ERROR] Merged binary header verification failed!" -ForegroundColor Red
        exit 1
    }
} finally {
    $fs.Close()
}

# --- 6) Compile VFD_Flasher.exe --------------------------------------------
Write-Host "`n[4/5] Compiling VFD_Flasher.exe (.NET Framework csc)..." -ForegroundColor Green
$Csc = Join-Path $env:WINDIR "Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if (-not (Test-Path -LiteralPath $Csc)) { $Csc = Join-Path $env:WINDIR "Microsoft.NET\Framework\v4.0.30319\csc.exe" }
if (-not (Test-Path -LiteralPath $Csc)) { Write-Host "[ERROR] .NET Framework csc.exe not found!" -ForegroundColor Red; exit 1 }
$FlasherSrc = Join-Path $Root "tools\VFD_Flasher.cs"
$FlasherExe = Join-Path $Rel "VFD_Flasher.exe"
& $Csc /nologo /optimize /utf8output /target:winexe "/out:$FlasherExe" $FlasherSrc /r:System.Windows.Forms.dll /r:System.Drawing.dll /r:System.Management.dll
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] VFD_Flasher.cs compile failed!" -ForegroundColor Red; exit 1 }

# Optional GB2312 external full font
$FontSrc = ".\legacy_ref\release\cn10_gb2312.bin"
$FontDst = Join-Path $Rel "cn10_gb2312.bin"
if ((-not (Test-Path -LiteralPath $FontDst)) -and (Test-Path -LiteralPath $FontSrc)) {
    Copy-Item -LiteralPath $FontSrc -Destination $FontDst -Force
}

Write-Host "`n[5/5] Release package ready!" -ForegroundColor Cyan
Write-Host "Release dir : $Rel" -ForegroundColor Green
Get-ChildItem -LiteralPath $Rel -Recurse -File | Select-Object FullName, Length | Format-Table -AutoSize
Get-FileHash -Algorithm SHA256 -LiteralPath $FlasherExe, $OutBin, $Esptool |
    Format-Table @{L="File";E={Split-Path $_.Path -Leaf}}, @{L="Size";E={(Get-Item -LiteralPath $_.Path).Length}}, @{L="SHA256(16)";E={$_.Hash.Substring(0,16)}} -AutoSize
