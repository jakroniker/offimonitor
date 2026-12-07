#!/usr/bin/env bash
# Doppelklickbar auf macOS (Finder) oder im Terminal: ./flash-mac.command
set -euo pipefail

cd "$(dirname "$0")"

echo ""
echo "Öffimonitor — macOS Flasher"
echo "------------------------------------------------------------"

if ! command -v python3 >/dev/null 2>&1; then
  echo "FEHLER: python3 wurde nicht gefunden."
  echo "Bitte installiere Python 3 von https://www.python.org/downloads/macos/"
  echo "oder führe einmal 'xcode-select --install' aus."
  read -r -p "Enter drücken zum Beenden..."
  exit 1
fi

VENV_DIR=".flash-venv"
if [ ! -x "$VENV_DIR/bin/python" ]; then
  echo "Richte einmalig kleines Flash-Werkzeug (esptool + pyserial) ein..."
  python3 -m venv "$VENV_DIR"
  "$VENV_DIR/bin/pip" install --quiet --upgrade pip esptool pyserial
fi

"$VENV_DIR/bin/python" scripts/flash.py "$@"

echo ""
read -r -p "Enter drücken zum Schließen..."
