# ============================================================================
# FW-07 real C++ host render audit sheet builder
#   1) Compiles REAL firmware sources (GfxCanvas + M3eKit + fonts_cn_10x10.h +
#      App::render() of Clock/Audio/PcMon/Inbox/Pomodoro/Dashboard/Briefing/Lab)
#      with a host C++ compiler (Zig c++ / any clang-compatible c++17 compiler).
#   2) Runs the host binary -> 18 raw 253x63 frames + validates every App's
#      getWakeZones() against 253x63 bounds.
#   3) Runs tools/fw07_render_sheet.py (Pillow) -> 4x 505nm audit PNG.
#   Usage: powershell -ExecutionPolicy Bypass -File tools\build_fw07_render_sheet.ps1
# ============================================================================
$ErrorActionPreference = "Stop"
[Console]::OutputEncoding = [System.Text.Encoding]::UTF8

$Root = Split-Path -Parent $PSScriptRoot
$Tools = Join-Path $Root "tools"
$HostDir = Join-Path $Tools "host_render"
$OutPng = Join-Path $Tools "fw07_real_render_sheet.png"

if (-not $env:TEMP) { $env:TEMP = [System.IO.Path]::GetTempPath() }

# --- locate host C++ compiler (Zig c++ portable wheel or PATH zig) ----------
$zigCandidates = New-Object System.Collections.Generic.List[string]
if ($env:ZIG_EXE) { $zigCandidates.Add($env:ZIG_EXE) }
$zigCandidates.Add((Join-Path $env:TEMP "fw07_zig\ziglang\zig.exe"))
$cmd = Get-Command zig -ErrorAction SilentlyContinue
if ($cmd) { $zigCandidates.Add($cmd.Source) }
$Zig = $null
foreach ($c in $zigCandidates) { if ($c -and (Test-Path -LiteralPath $c)) { $Zig = $c; break } }
if (-not $Zig) {
    Write-Host "[ERROR] Host C++ compiler not found. Install portable Zig (pip install ziglang) or set ZIG_EXE." -ForegroundColor Red
    exit 1
}
Write-Host "[ENV] Host C++ compiler: $Zig" -ForegroundColor Gray

$srcs = @(
    "tools\host_render\host_main.cpp",
    "tools\host_render\host_stubs.cpp",
    "src\drivers\gfx_canvas.cpp",
    "src\ui\m3e_kit.cpp",
    "src\ui\lone_trail_kit.cpp",
    "src\ui\lone_trail_pages.cpp",
    "src\ui\ui_transition.cpp",
    "src\apps\app_clock.cpp",
    "src\apps\app_audio.cpp",
    "src\apps\app_pcmon.cpp",
    "src\apps\app_inbox.cpp",
    "src\apps\app_pomodoro.cpp",
    "src\apps\app_dashboard.cpp",
    "src\apps\app_briefing.cpp",
"src\apps\app_lab.cpp"
) | ForEach-Object { Join-Path $Root $_ }

$hostExe = Join-Path $env:TEMP "fw07_host.exe"
$framesBin = Join-Path $env:TEMP "fw07_frames.bin"
Write-Host "[1/3] Compiling real C++ renderer (host)..." -ForegroundColor Green
$zigArgs = @("c++", "-std=c++17", "-O1", "-Wno-deprecated-declarations",
    "-I" + (Join-Path $HostDir "shim"),
    "-I" + $HostDir,
    "-I" + (Join-Path $Root "src"),
    "-I" + (Join-Path $Root "include")) + $srcs + @("-o", $hostExe)
& $Zig @zigArgs
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] Host render compile failed!" -ForegroundColor Red; exit 1 }

Write-Host "[2/4] Rendering FW-07 18 real frames + checking wake zones..." -ForegroundColor Green
& $hostExe $framesBin fw07
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] Host renderer reported wake-zone failures!" -ForegroundColor Red; exit 1 }

Write-Host "[3/5] Rendering FW-09 9 comparison frames..." -ForegroundColor Green
$framesBin09 = Join-Path $env:TEMP "fw09_frames.bin"
& $hostExe $framesBin09 fw09
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-09 host renderer failed!" -ForegroundColor Red; exit 1 }

Write-Host "[4/6] Rendering FW-11 6 fix frames..." -ForegroundColor Green
$framesBin11 = Join-Path $env:TEMP "fw11_frames.bin"
& $hostExe $framesBin11 fw11
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-11 host renderer failed!" -ForegroundColor Red; exit 1 }

Write-Host "[5/6] Rendering FW-12 7 dials + pcmon frames..." -ForegroundColor Green
$framesBin12 = Join-Path $env:TEMP "fw12_frames.bin"
& $hostExe $framesBin12 fw12
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-12 host renderer failed!" -ForegroundColor Red; exit 1 }

Write-Host "[5b/7] Rendering FW-16 3 Pomodoro wizard/ready frames..." -ForegroundColor Green
$framesBin16 = Join-Path $env:TEMP "fw16_frames.bin"
& $hostExe $framesBin16 fw16
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-16 host renderer failed!" -ForegroundColor Red; exit 1 }

Write-Host "[5c/7] Rendering FW-17A 17 Lone + 2 M3E real-C++ frames..." -ForegroundColor Green
$framesBin17 = Join-Path $env:TEMP "fw17a_frames.bin"
$log17a = (& $hostExe $framesBin17 fw17a 2>&1 | Out-String)
$ec17a = $LASTEXITCODE
[System.IO.File]::WriteAllText((Join-Path $Tools "fw17a_host_zone_log.txt"), $log17a, (New-Object System.Text.UTF8Encoding($false)))
if ($ec17a -ne 0) { Write-Host "[ERROR] FW-17A host renderer reported wake-zone failures!" -ForegroundColor Red; exit 1 }

Write-Host "[5d/7] Rendering FW-17B 4 fixes + 16 motion frames..." -ForegroundColor Green
$framesBin17b = Join-Path $env:TEMP "fw17b_frames.bin"
$log17b = (& $hostExe $framesBin17b fw17b 2>&1 | Out-String)
$ec17b = $LASTEXITCODE
[System.IO.File]::WriteAllText((Join-Path $Tools "fw17b_host_zone_log.txt"), $log17b, (New-Object System.Text.UTF8Encoding($false)))
if ($ec17b -ne 0) { Write-Host "[ERROR] FW-17B host motion renderer failed!" -ForegroundColor Red; exit 1 }

Write-Host "[5e/8] Rendering FW-18 12 Rhine pages + 4 boot frames (17 real C++ frames)..." -ForegroundColor Green
$framesBin18 = Join-Path $env:TEMP "fw18_frames.bin"
$log18 = (& $hostExe $framesBin18 fw18 2>&1 | Out-String)
$ec18 = $LASTEXITCODE
[System.IO.File]::WriteAllText((Join-Path $Tools "fw18_host_log.txt"), $log18, (New-Object System.Text.UTF8Encoding($false)))
if ($ec18 -ne 0) { Write-Host "[ERROR] FW-18 host renderer reported pixel gate failures! See tools/fw18_host_log.txt" -ForegroundColor Red; $log18 | Select-String -Pattern "FAIL|FW18_RESULT"; exit 1 }

Write-Host "[5f/9] Rendering FW-19 13 polish frames + pixel gates..." -ForegroundColor Green
$framesBin19 = Join-Path $env:TEMP "fw19_frames.bin"
$log19 = (& $hostExe $framesBin19 fw19 2>&1 | Out-String)
$ec19 = $LASTEXITCODE
[System.IO.File]::WriteAllText((Join-Path $Tools "fw19_host_log.txt"), $log19, (New-Object System.Text.UTF8Encoding($false)))
if ($ec19 -ne 0) { Write-Host "[ERROR] FW-19 host renderer reported pixel gate failures! See tools/fw19_host_log.txt" -ForegroundColor Red; $log19 | Select-String -Pattern "FAIL|FW19_RESULT"; exit 1 }

Write-Host "[5g/10] Rendering FW-20 13 naming polish frames + pixel gates..." -ForegroundColor Green
$framesBin20 = Join-Path $env:TEMP "fw20_frames.bin"
$log20 = (& $hostExe $framesBin20 fw20 2>&1 | Out-String)
$ec20 = $LASTEXITCODE
[System.IO.File]::WriteAllText((Join-Path $Tools "fw20_host_log.txt"), $log20, (New-Object System.Text.UTF8Encoding($false)))
if ($ec20 -ne 0) { Write-Host "[ERROR] FW-20 host renderer reported pixel gate failures! See tools/fw20_host_log.txt" -ForegroundColor Red; $log20 | Select-String -Pattern "FAIL|FW20_RESULT"; exit 1 }

Write-Host "[5h/11] Rendering FW-21 11 final polish frames + pixel gates..." -ForegroundColor Green
$framesBin21 = Join-Path $env:TEMP "fw21_frames.bin"
$log21 = (& $hostExe $framesBin21 fw21 2>&1 | Out-String)
$ec21 = $LASTEXITCODE
[System.IO.File]::WriteAllText((Join-Path $Tools "fw21_host_log.txt"), $log21, (New-Object System.Text.UTF8Encoding($false)))
if ($ec21 -ne 0) { Write-Host "[ERROR] FW-21 host renderer reported pixel gate failures! See tools/fw21_host_log.txt" -ForegroundColor Red; $log21 | Select-String -Pattern "FAIL|FW21_RESULT"; exit 1 }

Write-Host "[5i/12] Rendering FW-22 12 Rhine telemetry motion frames + pixel gates..." -ForegroundColor Green
$framesBin22 = Join-Path $env:TEMP "fw22_frames.bin"
$log22 = (& $hostExe $framesBin22 fw22 2>&1 | Out-String)
$ec22 = $LASTEXITCODE
[System.IO.File]::WriteAllText((Join-Path $Tools "fw22_host_log.txt"), $log22, (New-Object System.Text.UTF8Encoding($false)))
if ($ec22 -ne 0) { Write-Host "[ERROR] FW-22 host renderer reported pixel gate failures! See tools/fw22_host_log.txt" -ForegroundColor Red; $log22 | Select-String -Pattern "FAIL|FW22_RESULT"; exit 1 }

Write-Host "[6/9] Composing 4x 505nm audit PNGs..." -ForegroundColor Green
$pyCandidates = New-Object System.Collections.Generic.List[string]
if ($env:DSH_PYTHON) { $pyCandidates.Add($env:DSH_PYTHON) }
$pyCandidates.Add("python")
$cmd = Get-Command python -ErrorAction SilentlyContinue
if ($cmd) { $pyCandidates.Add($cmd.Source) }
$Py = $null
foreach ($c in $pyCandidates) { if ($c -and (Test-Path -LiteralPath $c)) { $Py = $c; break } }
if (-not $Py) { Write-Host "[ERROR] Python with Pillow not found." -ForegroundColor Red; exit 1 }
& $Py (Join-Path $Tools "fw07_render_sheet.py") $framesBin $OutPng
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-07 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
$OutPng09 = Join-Path $Tools "fw09_weather_fix_sheet.png"
& $Py (Join-Path $Tools "fw09_render_sheet.py") $framesBin09 $OutPng09
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-09 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
$OutPng11 = Join-Path $Tools "fw11_fix_sheet.png"
& $Py (Join-Path $Tools "fw11_render_sheet.py") $framesBin11 $OutPng11
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-11 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
$OutPng12 = Join-Path $Tools "fw12_dials_pcmon_sheet.png"
& $Py (Join-Path $Tools "fw12_render_sheet.py") $framesBin12 $OutPng12
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-12 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
$OutPng16 = Join-Path $Tools "fw16_pomo_wizard_sheet.png"
& $Py (Join-Path $Tools "fw16_render_sheet.py") $framesBin16 $OutPng16
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-16 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
$OutPng17 = Join-Path $Tools "fw17a_lone_trail_real_sheet.png"
& $Py (Join-Path $Tools "fw17a_render_sheet.py") $framesBin17 $OutPng17
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-17A PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
$OutPng17b = Join-Path $Tools "fw17b_transitions_real_sheet.png"
& $Py (Join-Path $Tools "fw17b_render_sheet.py") $framesBin17b $OutPng17b
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-17B PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
$OutPng18 = Join-Path $Tools "fw18_rhine_real_sheet.png"
& $Py (Join-Path $Tools "fw18_render_sheet.py") $framesBin18 $OutPng18
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-18 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
$OutPng19 = Join-Path $Tools "fw19_polish_real_sheet.png"
& $Py (Join-Path $Tools "fw19_render_sheet.py") $framesBin19 $OutPng19
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-19 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
Write-Host "[OK] $OutPng19" -ForegroundColor Cyan
$OutPng20 = Join-Path $Tools "fw20_naming_polish_sheet.png"
& $Py (Join-Path $Tools "fw20_render_sheet.py") $framesBin20 $OutPng20
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-20 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
Write-Host "[OK] $OutPng20" -ForegroundColor Cyan
$OutPng21 = Join-Path $Tools "fw21_final_audit_sheet.png"
& $Py (Join-Path $Tools "fw21_render_sheet.py") $framesBin21 $OutPng21
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-21 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
Write-Host "[OK] $OutPng21" -ForegroundColor Cyan
$OutPng22 = Join-Path $Tools "fw22_motion_audit_sheet.png"
& $Py (Join-Path $Tools "fw22_render_sheet.py") $framesBin22 $OutPng22
if ($LASTEXITCODE -ne 0) { Write-Host "[ERROR] FW-22 PNG sheet composition failed!" -ForegroundColor Red; exit 1 }
Write-Host "[OK] $OutPng22" -ForegroundColor Cyan
Write-Host "[OK] $OutPng18" -ForegroundColor Cyan
Write-Host "[OK] $OutPng17b" -ForegroundColor Cyan
Write-Host "[OK] $OutPng17" -ForegroundColor Cyan
Write-Host "[OK] $OutPng16" -ForegroundColor Cyan
Write-Host "[OK] $OutPng" -ForegroundColor Cyan
Write-Host "[OK] $OutPng09" -ForegroundColor Cyan
Write-Host "[OK] $OutPng11" -ForegroundColor Cyan
Write-Host "[OK] $OutPng12" -ForegroundColor Cyan
