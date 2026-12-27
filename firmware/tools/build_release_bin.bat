@echo off
chcp 65001 >nul
if not exist "%~dp0build_release_bin.ps1" (
    echo [ERROR] Missing build_release_bin.ps1 in tools folder!
    pause
    exit /b 1
)
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0build_release_bin.ps1"
echo.
pause
