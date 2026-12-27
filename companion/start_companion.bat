@echo off
setlocal EnableExtensions
chcp 65001 >nul
cd /d "%~dp0"

set "PY_EXE="
call :try_exe "%VFD_PYTHON%"
if defined PY_EXE goto :run
set "PY3_TMP=%TEMP%\vfd_py3_path_%RANDOM%.txt"
py -3 -c "import sys; print(sys.executable)" > "%PY3_TMP%" 2>nul
if errorlevel 1 goto :skip_py3
set /p PY_CAND=<"%PY3_TMP%"
del "%PY3_TMP%" >nul 2>nul
call :try_exe "%PY_CAND%"
if defined PY_EXE goto :run
:skip_py3
del "%PY3_TMP%" >nul 2>nul
for /f "delims=" %%i in ('where python.exe 2^>nul') do call :try_exe "%%i"
if defined PY_EXE goto :run
call :try_exe "%USERPROFILE%\.dsh\dsh-runtimes\dsh-primary-runtime\dependencies\python\python.exe"
if defined PY_EXE goto :run
call :try_exe "%USERPROFILE%\.platformio\python3\python.exe"
if defined PY_EXE goto :run
for /d %%D in ("%LOCALAPPDATA%\Programs\Python\Python3*") do call :try_exe "%%~fD\python.exe"
if defined PY_EXE goto :run
goto :no_python

:try_exe
if defined PY_EXE exit /b 0
set "CAND=%~1"
if not defined CAND exit /b 0
if not exist "%CAND%" exit /b 0
echo "%CAND%" | find /i "WindowsApps" >nul
if not errorlevel 1 exit /b 0
"%CAND%" -c "import sys; sys.exit(0 if sys.version_info[0]==3 else 1)" >nul 2>nul
if errorlevel 1 exit /b 0
set "PY_EXE=%CAND%"
exit /b 0

:run
"%PY_EXE%" -u vfd_companion.py %*
set "RC=%ERRORLEVEL%"
if not "%RC%"=="0" pause
exit /b %RC%

:no_python
echo [错误] 未找到可用的真实 Python 3 解释器（已跳过 Microsoft Store 的 WindowsApps\python.exe 假壳）。
echo 请安装 Python 3，或设置环境变量 VFD_PYTHON 指向 python.exe 的完整路径。
echo 例如: set VFD_PYTHON=C:\Users\你的用户名\AppData\Local\Programs\Python\Python312\python.exe
pause
exit /b 1
