#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "core/StationCatalog.h"
#include "core/Types.h"
#include "core/WienerLinienParser.h"
#include "ui/Canvas.h"
#include "ui/Keyboard.h"
#include "ui/Screens.h"

static std::string readFile(const char* path) {
  std::ifstream f(path, std::ios::binary);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

int main() {
  core::StationCatalog catalog;
  if (!catalog.loadFromFile("data/stations.tsv")) {
    std::fprintf(stderr, "Failed to load data/stations.tsv\n");
    return 1;
  }

  core::AppConfig cfg;
  cfg.lang = core::Language::DE;
  std::strcpy(cfg.wifiSsid, "Wien-WLAN");
  cfg.lineCount = 2;
  cfg.lines[0] = {205, "Pokornygasse", "37", "Schottentor", 'T'};
  cfg.lines[1] = {2985, "Gatterburggasse", "38", "Schottentor", 'T'};

  std::string sampleNormal = readFile("test/fixtures/sample-payload.json");
  std::string sampleAlert = readFile("test/fixtures/sample-payload-stoerung.json");

  auto mNormal = core::WienerLinienParser::parseResponse(sampleNormal.data(), sampleNormal.size(), cfg, 0, nullptr);
  auto mAlert = core::WienerLinienParser::parseResponse(sampleAlert.data(), sampleAlert.size(), cfg, 0, nullptr);

  cfg.lowPowerMode = true;
  auto mLP = core::WienerLinienParser::parseResponse(sampleNormal.data(), sampleNormal.size(), cfg, 0, nullptr);
  cfg.lowPowerMode = false;

  core::DeviceTelemetry tel;
  tel.batteryValid = true;
  tel.batteryPct = 86;
  tel.voltageMv = 4045;
  tel.currentMa = 120;
  tel.currentValid = true;
  tel.usbPower = true;
  tel.wifiConnected = true;
  tel.wifiRssi = -54;
  tel.ipAddr = "192.168.1.142";
  tel.macAddr = "1C:29:04:3F:88:90";
  tel.envValid = true;
  tel.tempC = 22.1f;
  tel.humidityPct = 48.0f;
  tel.dbVersion = catalog.version();
  tel.dbStops = catalog.stopCount();
  tel.dbEntries = catalog.entryCount();

  ui::Canvas c;
  ui::TapList taps;

  c.setOrientation(core::Orientation::Landscape);

  // 1. Departures Normal (Countdown)
  ui::Screens::renderDepartures(c, cfg, mNormal, tel, 0, taps);
  c.savePbm("/tmp/offi_shots/departures-normal.pbm");

  // 2. Departures with Disruption Alert
  ui::Screens::renderDepartures(c, cfg, mAlert, tel, 0, taps);
  c.savePbm("/tmp/offi_shots/departures-alert.pbm");

  // 3. Low-Power Mode (30 min · Clock times)
  cfg.lowPowerMode = true;
  ui::Screens::renderDepartures(c, cfg, mLP, tel, 0, taps);
  c.savePbm("/tmp/offi_shots/departures-lowpower.pbm");
  cfg.lowPowerMode = false;

  // 4. Onboarding Welcome
  ui::Screens::renderWelcome(c, cfg, taps);
  c.savePbm("/tmp/offi_shots/onboarding-welcome.pbm");

  // 5. Station Search + QWERTZ Onscreen Keyboard
  ui::OnscreenKeyboard kb;
  kb.begin(ui::KbMode::StationSearch, core::Language::DE, "", "", "Gatter");
  kb.setSearchResults(catalog.searchStops("Gatter", 6));
  kb.render(c);
  c.savePbm("/tmp/offi_shots/station-search.pbm");

  // 6. Line & Direction Picker
  auto gatterIdx = catalog.searchStops("Gatterburggasse", 1)[0].stopIdx;
  auto gatterPlatforms = catalog.platformsForStop(gatterIdx);
  ui::Screens::renderLinePicker(c, cfg, "Gatterburggasse", gatterPlatforms, 0, taps);
  c.savePbm("/tmp/offi_shots/line-picker.pbm");

  // 7. Settings Menu
  ui::Screens::renderSettingsMenu(c, cfg, tel, taps);
  c.savePbm("/tmp/offi_shots/settings-menu.pbm");

  // 8. About Screen
  ui::Screens::renderAbout(c, cfg, taps);
  c.savePbm("/tmp/offi_shots/about.pbm");

  // 9. Portrait Mode Departures
  c.setOrientation(core::Orientation::Portrait);
  cfg.orientation = core::Orientation::Portrait;
  ui::Screens::renderDepartures(c, cfg, mAlert, tel, 0, taps);
  c.savePbm("/tmp/offi_shots/departures-portrait.pbm");

  return 0;
}
