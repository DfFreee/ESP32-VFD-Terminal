@echo off
chcp 65001 >nul
set "CSC=%WINDIR%\Microsoft.NET\Framework64\v4.0.30319\csc.exe"
if not exist "%CSC%" set "CSC=%WINDIR%\Microsoft.NET\Framework\v4.0.30319\csc.exe"
if not exist "%CSC%" (
    echo [ERROR] .NET Framework 4.8 csc.exe not found!
    pause
    exit /b 1
)

if not exist "%~dp0VFD_Flasher.cs" (
    echo [ERROR] Missing tools\VFD_Flasher.cs!
    pause
    exit /b 1
)

if not exist "%~dp0..\release" mkdir "%~dp0..\release"
echo Compiling VFD_Flasher.cs -> release\VFD_Flasher.exe ...
"%CSC%" /nologo /optimize /utf8output /target:winexe /out:"%~dp0..\release\VFD_Flasher.exe" "%~dp0VFD_Flasher.cs" /r:System.Windows.Forms.dll /r:System.Drawing.dll /r:System.Management.dll
if errorlevel 1 (
    echo [ERROR] Compile failed!
    pause
    exit /b 1
)

echo [OK] Updated release\VFD_Flasher.exe (GP1247AI V4.0, DIO-Boot + NVS-Safe)!
powershell -NoProfile -Command "(Get-FileHash '%~dp0..\release\VFD_Flasher.exe' -Algorithm SHA256).Hash.Substring(0,16)"
pause
