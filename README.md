<div align="center">

<img src="assets/icon.svg" width="76" height="76" alt="Öffimonitor Icon">

# Öffimonitor

**Eigenständige Echtzeit-Abfahrtsmonitor-Firmware für die Wiener Linien auf dem Seeed Studio reTerminal Sticky**

*Kein TRMNL-Server · Kein Home Assistant · Kein Cloud-Abo — flashen, WLAN & Haltestellen direkt am Touchscreen wählen, fertig.*

[![ESP32-S3](https://img.shields.io/badge/Hardware-reTerminal%20Sticky%20(ESP32--S3)-111111?style=flat-square)](https://www.seeedstudio.com/sticky/docs/en/device-guide/hardware-overview/)
[![PlatformIO](https://img.shields.io/badge/Build-PlatformIO%20%7C%20Arduino--ESP32%203.3-111111?style=flat-square)](platformio.ini)
[![Wiener Linien OGD](https://img.shields.io/badge/Daten-Wiener%20Linien%20OGD%20(CC%20BY%204.0)-111111?style=flat-square)](https://www.wienerlinien.at/open-data)
[![Language](https://img.shields.io/badge/UI-Deutsch%20%7C%20English-111111?style=flat-square)](include/core/I18n.h)

<br>

<img src="assets/hero.jpg" alt="Öffimonitor auf einem Seeed Studio reTerminal Sticky im Wohnungseingang" width="100%">

</div>

---

## Überblick

**Öffimonitor** verwandelt das magnetische 3,97"-E-Paper-Display **Seeed Studio reTerminal Sticky** (800 × 480 px, kapazitiver Touchscreen) in ein eigenständiges Produkt für Wohnungseingang, Schreibtisch oder Kühlschrank:

- **100 % Standalone:** Direkte TLS-verifizierte HTTPS-Abfrage der offenen Echtzeit-API der Wiener Linien — komplett ohne eigenen Server.
- **Geführtes 4-Schritt-Onboarding direkt am Gerät:** Sprache wählen (`DE` / `EN`) → WLAN scannen & Passwort eintippen → Haltestellen suchen & Linien/Richtungen anhaken → loslegen.
- **Ganz Wien offline im Flash + OTA-Update:** Alle **1.726 Haltestellen** und **6.231 Steige (RBLs)** liegen kompakt in LittleFS (`/stations.tsv`) für sofortige Live-Suche (< 0,3 ms im PSRAM) und lassen sich im Einstellungsmenü jederzeit über WLAN aus den offiziellen OGD-Daten aktualisieren (inkl. automatischem RBL-Abgleich).
- **Vollwertige Onscreen-Tastatur:** QWERTZ (`DE`) & QWERTY (`EN`) inkl. Umlauten (`ä ö ü ß`), Zahlen und allen ASCII-Sonderzeichen für bis zu 64-Zeichen-WLAN-Passwörter/PSKs.
- **Maximale Reaktionsgeschwindigkeit (Dual-Core):** Dedizierter E-Paper-Worker auf **Core 0** mit gepacktem 1-Bit-Framebuffer-Blit (~4 ms) & Dirty-Rect-Coalescing, während **Core 1** direktes GT911-Touch-Register-Polling mit **250 Hz** fährt — kein Verschlucken schneller Eingaben.
- **Normal- & Low-Power-Modus:**
  - **Normal-Modus** (ideal am USB-Kabel): Großer Minuten-Countdown + Uhrzeit darunter, konfigurierbarer Takt (`30 s` / `1 min` / `2 min` / `5 min`).
  - **Low-Power-Modus** (ideal im Akkubetrieb): **30-Minuten-Takt** mit ESP32-S3 **Deep Sleep** zwischen den Updates und großer Darstellung der konkreten **Abfahrtsuhrzeiten** (`20:21 20:30 20:40 20:50`).
- **Störungen, Kurzführungen & Hoch-/Querformat:** Zeigt aktive Störungen als umrahmte Boxen (Antippen öffnet eine mehrseitige Vollbild-Detailansicht), markiert Kurzführungen (z. B. `→ Johnstraße`) direkt an der betroffenen Abfahrt und unterstützt sowohl **Querformat (`800×480`)** als auch **Hochformat (`480×800`)** inkl. automatischer Touch-Rotation.

---

## Screenshots (Original-Firmware-Renders)

### Abfahrtsansichten

<table>
  <tr>
    <td width="50%" align="center">
      <img src="assets/screenshots/departures-normal.png" alt="Normal-Modus Countdown"><br>
      <sub><b>Normal-Modus</b> — Minuten-Countdown & Uhrzeit</sub>
    </td>
    <td width="50%" align="center">
      <img src="assets/screenshots/departures-alert.png" alt="Mit aktiver Störung"><br>
      <sub><b>Störungsanzeige</b> — <code>!</code>-Badge & antippbare Störungsbox</sub>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <img src="assets/screenshots/departures-lowpower.png" alt="Low-Power-Modus 30 min"><br>
      <sub><b>Low-Power-Modus (30 min · Deep Sleep)</b> — konkrete Abfahrtsuhrzeiten</sub>
    </td>
    <td width="50%" align="center">
      <img src="assets/screenshots/departures-portrait.png" alt="Hochformat 480x800" height="320"><br>
      <sub><b>Hochformat (480×800)</b> — jederzeit in den Einstellungen umschaltbar</sub>
    </td>
  </tr>
</table>

### Onboarding, Onscreen-Tastatur & Einstellungen

<table>
  <tr>
    <td width="50%" align="center">
      <img src="assets/screenshots/onboarding-welcome.png" alt="Onboarding Start & Sprache"><br>
      <sub><b>Onboarding Schritt 1</b> — Sprachwahl Deutsch / English</sub>
    </td>
    <td width="50%" align="center">
      <img src="assets/screenshots/station-search.png" alt="Stationssuche mit QWERTZ-Tastatur"><br>
      <sub><b>Live-Stationssuche</b> — QWERTZ-Onscreen-Tastatur mit Umlaut- & Akzent-Suche</sub>
    </td>
  </tr>
  <tr>
    <td width="50%" align="center">
      <img src="assets/screenshots/line-picker.png" alt="Linien- und Richtungsauswahl"><br>
      <sub><b>Linien- & Richtungsauswahl</b> — bis zu 6 Steige kombinierbar</sub>
    </td>
    <td width="50%" align="center">
      <img src="assets/screenshots/settings-menu.png" alt="Einstellungsmenü"><br>
      <sub><b>Einstellungsmenü</b> — WLAN, Stationen/OTA, Anzeige, Energie, Akku & Über</sub>
    </td>
  </tr>
</table>

---

## Tastenbelegung

| Taste | Pin | Hauptscreen | Menüs / Overlays |
| --- | --- | --- | --- |
| **AI / OK** (kurz) | `GPIO4` | Einstellungen öffnen | Zurück zum Monitor |
| **AI / OK** (lang, 2,5 s) | `GPIO4` | Standby (Deep Sleep) — Drücken weckt auf | Standby (Deep Sleep) |
| **UP** | `GPIO5` | Vorherige Seite (bei > 1 Seite) / sonst Einstellungen | Seite zurück |
| **DOWN** | `GPIO6` | Sofort aktualisieren | Seite vor |

Zusätzlich öffnen im Hauptscreen ein Tipp auf das **Zahnrad** unten rechts die Einstellungen, ein Tipp auf **`Stand HH:MM`** erzwingt ein sofortiges Update, und ein Tipp auf eine **Störungsbox** öffnet den vollständigen Störungstext.

---

## Hardware & Architektur

| Komponente | Hardware (reTerminal Sticky) | Nutzung in Öffimonitor |
| --- | --- | --- |
| **MCU & Speicher** | ESP32-S3, 32 MB QSPI Flash, 8 MB OPI PSRAM | Core 1 = UI/Touch/Netzwerk · Core 0 = async E-Ink · 48 KB Framebuffer, Stationsindex & JSON-Parser im PSRAM |
| **Display** | 3,97" E-Paper, 800×480 (SSD1677 / SSD2677) | Automatische Controller-Erkennung über `Seeed_GFX2`, direkter 1-Bit-Framebuffer-Blit (~4 ms), Partial- & Full-Refresh |
| **Touch** | Kapazitiver GT911 (I²C0 `GPIO2/3`) | Direktes 400-kHz-Register-Polling (`0x814E/0x814F`) mit Multi-Touch-`track_id` & sofortigem Finger-Up |
| **Akku & Power** | 750 mAh LiPo, BQ27220 Fuel Gauge (`0x55`), USB-Detect (`GPIO9`) | Prozent, Spannung, Strom & Ladezustand im Statusmenü und optional in der Fußzeile |
| **Uhr & Klima** | PCF8563 RTC (`0x51`), SHT40 (`0x44`) auf I²C1 (`GPIO0/1`) | SNTP-synchronisierte RTC für exakte DST-Ruhezeiten (`CET/CEST`), Temperatur & Luftfeuchtigkeit im Gerätestatus |

---

## Bauen, Testen & Flashen

Voraussetzung: [PlatformIO CLI](https://platformio.org/) (z. B. via `uv tool install --python 3.12 platformio`) und ein USB-C-Datenkabel am reTerminal Sticky.

```bash
# 1. Optional: aktuelle Wiener-Linien-Stationsdatenbank neu aus OGD erzeugen
python3 scripts/build_stations.py

# 2. Native Host-Unit-Tests ausführen (Catalog, OTA-Builder, Parser, DST, Keyboard)
pio test -e native

# 3. Firmware bauen und auf den reTerminal Sticky flashen
pio run -e sticky -t upload

# 4. LittleFS-Stationsdatenbank (/stations.tsv) bauen und flashen (beim Erst-Flashen wichtig!)
pio run -e sticky -t uploadfs
```

> **Hinweis für Linux:** Falls `/dev/ttyACM0` keine Schreibrechte hat, einmalig diese udev-Regel anlegen:
> ```bash
> echo 'SUBSYSTEM=="tty", ATTRS{idVendor}=="1a86", ATTRS{idProduct}=="55d3", MODE="0666"' | sudo tee /etc/udev/rules.d/99-reterminal-sticky.rules && sudo udevadm control --reload-rules && sudo udevadm trigger
> ```

> **Fehlende LittleFS-Partition?** Falls einmal nur die Firmware ohne `uploadfs` geflasht wurde, erkennt das Onboarding das fehlende Verzeichnis automatisch und bietet nach der WLAN-Verbindung direkt den OTA-Download der Stationsliste an.

### Projektstruktur

```text
├── platformio.ini          # ESP32-S3 (pioarduino 3.3.13) & native Unity Test-Env
├── partitions.csv          # 32 MB Flash: NVS, OTA app0/app1 (je 4 MB), LittleFS (4 MB)
├── data/stations.tsv       # Kompaktes Wiener-Linien-Haltestellenverzeichnis (1.726 Stops)
├── include/ & src/
│   ├── core/               # StationCatalog, StationDbBuilder (OTA), WienerLinienParser, I18n, PsramAlloc
│   ├── ui/                 # 1-Bit Canvas, OnscreenKeyboard, alle Screens (Landscape & Portrait)
│   ├── hw/                 # Dual-Core EPD Worker, direkter GT911 Touch, BQ27220, PCF8563, SHT40, Deep Sleep
│   └── app/                # AppController, ConfigStore (NVS), NetworkClient (TLS + SNTP + OTA)
├── scripts/
│   ├── build_stations.py   # Generiert data/stations.tsv aus Wiener Linien OGD CSVs
│   ├── generate_fonts.py   # Rastert Noto Sans + DejaVu Symbol-Fallback als PROGMEM UTF-8 Fonts
│   └── render_screenshots.cpp # Erzeugt pixelgenaue E-Ink-Screenshots direkt aus dem UI-Code
└── test/                   # Native Unity-Testsuite inkl. versionierter OGD/API-Fixtures
```

---

## Entwickler & Datenquelle

- **Entwickler:** Jakob Roniger (`jakob@roniger.eu`)
- **Datenquelle:** Stadt Wien / Wiener Linien Open Government Data ([CC BY 4.0](https://www.wienerlinien.at/open-data))
