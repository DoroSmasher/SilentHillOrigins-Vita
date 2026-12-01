@echo off
rem Silent Hill Origins for PS Vita: one-click build.
rem Run it: a window asks for your game image(s) and what to take from the PS2 version.
rem The first run downloads Python, Zig and VitaSDK into the tools folder here (portable, nothing is installed).
setlocal
cd /d "%~dp0"
set "TOOLS=%~dp0tools"
set "PY=%TOOLS%\python\python.exe"
set "PY_URL=https://www.python.org/ftp/python/3.14.6/python-3.14.6-embed-amd64.zip"
set "PY_SHA=DF901E84A896FF1EE720AD03377E0C8D8C2244FDA79808AEEAFF6316DF1CB75C"
set "PYTHONNOUSERSITE=1"
set "PYTHONPATH="
set "PYTHONHOME="
if exist "%PY%" goto run
echo Downloading Python 3.14.6 (12 MB, once)...
if not exist "%TOOLS%" mkdir "%TOOLS%"
"%SystemRoot%\System32\curl.exe" -L --fail --silent --show-error -o "%TOOLS%\python.zip" "%PY_URL%"
if errorlevel 1 goto nodl
set "GOT="
for /f "usebackq delims=" %%h in (`powershell -NoProfile -Command "(Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $env:TOOLS 'python.zip')).Hash"`) do set "GOT=%%h"
if /i not "%GOT%"=="%PY_SHA%" goto badpy
if exist "%TOOLS%\python" rmdir /s /q "%TOOLS%\python"
mkdir "%TOOLS%\python"
"%SystemRoot%\System32\tar.exe" -xf "%TOOLS%\python.zip" -C "%TOOLS%\python"
if errorlevel 1 goto fail
del "%TOOLS%\python.zip"
rem without the ._pth file this Python behaves like a normal one (finds the scripts next to the one it runs)
del "%TOOLS%\python\python314._pth"
:run
if not "%~1"=="" goto console
rem the window (builder\window.ps1): choose the images and what to take from the PS2 version
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0builder\window.ps1" -Python "%PY%"
if errorlevel 1 goto fail
exit /b 0
:console
rem options given (see builder\easy_build.py): no window, the build in this console
"%PY%" builder\easy_build.py %*
if errorlevel 1 goto fail
echo.
pause
exit /b 0
:badpy
del "%TOOLS%\python.zip"
echo ERROR: the Python download is damaged (wrong checksum). Run BUILD.bat again.
goto fail
:nodl
echo ERROR: could not download Python. Check the internet connection and run BUILD.bat again.
:fail
echo.
pause
exit /b 1
