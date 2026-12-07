#!/usr/bin/env python3
"""
Öffimonitor — Einfacher Cross-Platform Flasher für Seeed Studio reTerminal Sticky
Funktioniert unter macOS, Windows und Linux ohne PlatformIO oder Arduino IDE.
"""

from __future__ import annotations

import argparse
import gzip
import os
import platform
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

STICKY_VID = 0x1A86
STICKY_PID = 0x55D3  # QinHeng CH343P USB Single Serial


def header():
    print()
    print("============================================================")
    print("  Öffimonitor — Installer für Seeed reTerminal Sticky")
    print("============================================================")
    print()


def find_ports():
    try:
        import serial.tools.list_ports as list_ports
    except ImportError:
        print("FEHLER: 'pyserial' ist nicht installiert.")
        sys.exit(1)

    all_ports = list(list_ports.comports())
    sticky_ports = []
    other_ports = []
    for p in all_ports:
        desc = (p.description or "").lower()
        dev = (p.device or "").lower()
        # Ignore macOS Bluetooth & debug virtual ports
        if "bluetooth" in dev or "debug-console" in dev:
            continue
        is_sticky = (
            (p.vid == STICKY_VID and p.pid == STICKY_PID)
            or "ch343" in desc
            or "usb single serial" in desc
            or "wchusbserial" in dev
            or "1a86" in (p.hwid or "").lower()
        )
        if is_sticky:
            sticky_ports.append(p)
        else:
            other_ports.append(p)
    return sticky_ports, other_ports


def choose_port(explicit_port: str | None) -> str:
    if explicit_port:
        return explicit_port

    sticky_ports, other_ports = find_ports()

    if len(sticky_ports) == 1:
        p = sticky_ports[0]
        print(f"reTerminal Sticky erkannt: {p.device} ({p.description})")
        return p.device

    candidates = sticky_ports if sticky_ports else other_ports
    if not candidates:
        print("Kein reTerminal Sticky gefunden!")
        print()
        print("Bitte prüfe:")
        print("  1. Ist der reTerminal Sticky mit einem USB-C-DATENKABEL verbunden?")
        print("     (Reine Ladekabel funktionieren nicht!)")
        print("  2. Falls der Sticky schläft: kurz die oberste Taste (AI/OK) drücken.")
        sys_name = platform.system()
        if sys_name == "Darwin":
            print("  3. macOS: Ab macOS 13 wird CH343 meist direkt erkannt. Falls nicht,")
            print("     kann der WCH CH34xVCP-Treiber installiert werden.")
        elif sys_name == "Windows":
            print("  3. Windows: Falls im Geräte-Manager ein gelbes Ausrufezeichen steht,")
            print("     installiere den WCH CH343SER-Treiber (wch-ic.com).")
        elif sys_name == "Linux":
            print("  3. Linux: Schreibrechte auf /dev/ttyACM0 prüfen (udev-Regel oder dialout).")
        sys.exit(1)

    print("Mehrere serielle Ports gefunden — bitte wähle dein reTerminal Sticky:")
    for idx, p in enumerate(candidates, 1):
        tag = " [reTerminal Sticky]" if p in sticky_ports else ""
        print(f"  [{idx}] {p.device}  —  {p.description}{tag}")
    print()
    while True:
        choice = input(f"Nummer eingeben (1-{len(candidates)}): ").strip()
        if choice.isdigit() and 1 <= int(choice) <= len(candidates):
            return candidates[int(choice) - 1].device
        print("Ungültige Eingabe, bitte erneut versuchen.")


def run_esptool(port: str, baud: int, args: list[str]) -> int:
    cmd = [
        sys.executable,
        "-m",
        "esptool",
        "--chip",
        "esp32s3",
        "--port",
        port,
        "--baud",
        str(baud),
        "--before",
        "default-reset",
        "--after",
        "hard-reset",
    ] + args
    return subprocess.call(cmd)


def main():
    parser = argparse.ArgumentParser(description="Flash Öffimonitor onto Seeed reTerminal Sticky")
    parser.add_argument("--port", help="Serial port (e.g. COM5, /dev/cu.usbmodem..., /dev/ttyACM0)")
    parser.add_argument("--baud", type=int, default=921600, help="Upload baud rate (default 921600)")
    parser.add_argument("--erase-nvs", action="store_true", help="Erase saved Wi-Fi & stops (fresh onboarding)")
    parser.add_argument("--yes", "-y", action="store_true", help="Skip confirmation prompt")
    args = parser.parse_args()

    header()

    repo_root = Path(__file__).resolve().parent.parent
    fw_dir = repo_root / "firmware"
    required = [
        fw_dir / "bootloader.bin",
        fw_dir / "partitions.bin",
        fw_dir / "boot_app0.bin",
        fw_dir / "firmware.bin",
        fw_dir / "littlefs.bin.gz",
    ]
    missing = [str(p.relative_to(repo_root)) for p in required if not p.exists()]
    if missing:
        print("FEHLER: Folgende Firmware-Dateien fehlen im Ordner 'firmware/':")
        for m in missing:
            print(f"  - {m}")
        sys.exit(1)

    port = choose_port(args.port)

    if not args.yes:
        print()
        print("Die bestehende Firmware auf dem reTerminal Sticky wird durch")
        print("Öffimonitor (inkl. Wiener-Linien-Stationsdatenbank) ersetzt.")
        ans = input("Jetzt flashen? [J/n]: ").strip().lower()
        if ans not in ("", "j", "ja", "y", "yes"):
            print("Abgebrochen.")
            sys.exit(0)

    with tempfile.TemporaryDirectory(prefix="offimonitor_flash_") as tmp:
        littlefs_path = Path(tmp) / "littlefs.bin"
        print()
        print("Entpacke Wiener-Linien-Stationsdatenbank (LittleFS)...")
        with gzip.open(fw_dir / "littlefs.bin.gz", "rb") as src, open(littlefs_path, "wb") as dst:
            shutil.copyfileobj(src, dst)

        if args.erase_nvs:
            print("Lösche gespeicherte Einstellungen (NVS)...")
            run_esptool(port, 460800, ["erase-region", "0x9000", "0x5000"])

        write_args = [
            "write-flash",
            "-z",
            "--flash-mode",
            "qio",
            "--flash-freq",
            "80m",
            "--flash-size",
            "32MB",
            "0x000000",
            str(fw_dir / "bootloader.bin"),
            "0x008000",
            str(fw_dir / "partitions.bin"),
            "0x00e000",
            str(fw_dir / "boot_app0.bin"),
            "0x010000",
            str(fw_dir / "firmware.bin"),
            "0x810000",
            str(littlefs_path),
        ]

        print(f"Flashe Öffimonitor auf {port} (das dauert ca. 25 Sekunden)...")
        print()
        rc = run_esptool(port, args.baud, write_args)
        if rc != 0 and args.baud > 460800:
            print()
            print("Wiederhole mit 460800 Baud...")
            rc = run_esptool(port, 460800, write_args)

        if rc != 0:
            print()
            print("FEHLER beim Flashen!")
            print("Tipp: USB-Kabel kurz ab- und wieder anstecken und erneut starten.")
            sys.exit(rc)

    print()
    print("============================================================")
    print("  FERTIG! Öffimonitor wurde erfolgreich geflasht.")
    print("  Der reTerminal Sticky startet jetzt in die Ersteinrichtung.")
    print("  Du kannst das USB-Kabel danach einfach abstecken.")
    print("============================================================")
    print()


if __name__ == "__main__":
    main()
