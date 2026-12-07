@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"

echo.
echo Oeffimonitor -- Windows Flasher
echo ------------------------------------------------------------

set "PY_CMD="
where py >nul 2>&1
if %errorlevel%==0 (
  py -3 --version >nul 2>&1
  if %errorlevel%==0 set "PY_CMD=py -3"
)
if "%PY_CMD%"=="" (
  where python >nul 2>&1
  if %errorlevel%==0 set "PY_CMD=python"
)

if "%PY_CMD%"=="" (
  echo FEHLER: Python 3 wurde nicht gefunden.
  echo Bitte installiere Python 3 kostenlos aus dem Microsoft Store oder von:
  echo   https://www.python.org/downloads/windows/
  echo (Wichtig: Haken bei "Add Python to PATH" setzen!)
  echo.
  pause
  exit /b 1
)

set "VENV_DIR=.flash-venv"
if not exist "%VENV_DIR%\Scripts\python.exe" (
  echo Richte einmalig kleines Flash-Werkzeug (esptool + pyserial) ein...
  %PY_CMD% -m venv "%VENV_DIR%"
  if errorlevel 1 (
    echo FEHLER beim Anlegen der Python-Umgebung.
    pause
    exit /b 1
  )
  "%VENV_DIR%\Scripts\python.exe" -m pip install --quiet --upgrade pip esptool pyserial
  if errorlevel 1 (
    echo FEHLER beim Installieren von esptool/pyserial. Internetverbindung pruefen.
    pause
    exit /b 1
  )
)

"%VENV_DIR%\Scripts\python.exe" scripts\flash.py %*
echo.
pause
