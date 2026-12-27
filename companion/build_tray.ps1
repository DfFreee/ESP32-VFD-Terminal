# GP1247AI V4.0 COMP-02 — one-click build for the 3-in-1 tray and services
# Uses Windows built-in .NET Framework 4.8 csc.exe (zero external compiler).
param(
    [string]$Root = $PSScriptRoot
)
$ErrorActionPreference = 'Stop'
if ([string]::IsNullOrEmpty($Root)) { $Root = Split-Path -Parent $MyInvocation.MyCommand.Path }
Set-Location -LiteralPath $Root

$csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (-not (Test-Path -LiteralPath $csc)) {
    $csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319\csc.exe'
}
if (-not (Test-Path -LiteralPath $csc)) {
    throw 'csc.exe (.NET Framework 4.8) not found under %WINDIR%\Microsoft.NET'
}
Write-Host "[csc] $csc" -ForegroundColor Cyan

$srcDir = Join-Path $Root 'src'
$svcDir = Join-Path $Root 'services'
$sensorsDir = Join-Path $svcDir 'sensors'
New-Item -ItemType Directory -Force -Path $svcDir, $sensorsDir | Out-Null

# 1) Three-in-one system tray daemon (Windows GUI subsystem, zero console window)
$traySrc = Join-Path $srcDir 'VFD_Companion_Tray.cs'
$trayOut = Join-Path $Root 'VFD_Companion_Tray.exe'
Write-Host '[1/4] Compiling VFD_Companion_Tray.exe (winexe)...' -ForegroundColor Green
& $csc /nologo /target:winexe /optimize+ /out:$trayOut `
    /r:System.Windows.Forms.dll /r:System.Drawing.dll /r:System.Core.dll `
    $traySrc
if ($LASTEXITCODE -ne 0) { throw "csc failed building VFD_Companion_Tray.exe (exit $LASTEXITCODE)" }
if (-not (Test-Path -LiteralPath $trayOut)) { throw 'VFD_Companion_Tray.exe missing after build' }

# 2) Audio spectrum / lyric sender (clean adapted from old read-only reference)
$audioSrc = Join-Path $svcDir 'vfd_audio_sender.cs'
$audioOut = Join-Path $svcDir 'vfd_audio_sender.exe'
Write-Host '[2/4] Compiling services\vfd_audio_sender.exe...' -ForegroundColor Green
& $csc /nologo /target:exe /optimize+ /out:$audioOut `
    /r:System.Drawing.dll /r:System.Security.dll `
    $audioSrc
if ($LASTEXITCODE -ne 0) { throw "csc failed building vfd_audio_sender.exe (exit $LASTEXITCODE)" }

# 3) Real CPU/GPU sensor bridge for pc_monitor_sender.py (LHM DLLs in services\sensors)
$sensorSrc = Join-Path $svcDir 'vfd_sensors.cs'
$sensorOut = Join-Path $svcDir 'vfd_sensors.exe'
$lhm = Join-Path $sensorsDir 'LibreHardwareMonitorLib.dll'
$stj = Join-Path $sensorsDir 'System.Text.Json.dll'
if (-not (Test-Path -LiteralPath $lhm) -or -not (Test-Path -LiteralPath $stj)) {
    throw 'services\sensors\LibreHardwareMonitorLib.dll or System.Text.Json.dll missing'
}
Write-Host '[3/4] Compiling services\vfd_sensors.exe...' -ForegroundColor Green
& $csc /nologo /target:exe /optimize+ /out:$sensorOut `
    /r:$lhm /r:$stj `
    $sensorSrc
if ($LASTEXITCODE -ne 0) { throw "csc failed building vfd_sensors.exe (exit $LASTEXITCODE)" }

# 4) Sanity check all deliverables
Write-Host '[4/4] Verifying deliverables...' -ForegroundColor Green
foreach ($f in @($trayOut, $audioOut, $sensorOut, (Join-Path $svcDir 'pc_monitor_sender.py'), (Join-Path $svcDir 'smtc_lyrics.py'))) {
    if (-not (Test-Path -LiteralPath $f)) { throw "missing deliverable: $f" }
    $len = (Get-Item -LiteralPath $f).Length
    Write-Host ("  OK {0}  {1} B" -f (Split-Path $f -Leaf), $len) -ForegroundColor Cyan
}
Write-Host 'Build complete: VFD_Companion_Tray.exe + services\vfd_audio_sender.exe + services\vfd_sensors.exe' -ForegroundColor Cyan
