#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

#include "core/OebbParser.h"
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
  if (!catalog.loadMergedFromFiles("data/stations.tsv", "data/oebb_stations.tsv")) {
    std::fprintf(stderr, "Failed to load station catalogs\n");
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

  // 10. ÖBB S-Bahn Liesing (2 directions, Landscape Normal + Low-Power + Picker)
  c.setOrientation(core::Orientation::Landscape);
  cfg.orientation = core::Orientation::Landscape;
  core::AppConfig oebbCfg = cfg;
  oebbCfg.lineCount = 2;
  oebbCfg.lines[0] = {1192301, "Liesing", "S", "Meidling / Wien Hbf", 'S', core::Provider::Oebb, 1191201, "0000110000000"};
  oebbCfg.lines[1] = {1192301, "Liesing", "S", "Mödling / Wr. Neustadt", 'S', core::Provider::Oebb, 1231701, "0000110000000"};

  int64_t refEp = 0;
  char refHHMM[8] = {0};
  core::WienerLinienParser::parseIsoTime("2026-12-08T15:24:00+0100", refEp, refHHMM);
  std::string inBody = readFile("test/fixtures/sample-oebb-liesing-in.json");
  std::string outBody = readFile("test/fixtures/sample-oebb-liesing-out.json");

  core::DepartureRow rIn, rOut;
  bool p1 = false, p2 = false;
  core::OebbParser::parseBoard(inBody.data(), inBody.size(), oebbCfg.lines[0], oebbCfg, refEp, rIn, p1);
  core::OebbParser::parseBoard(outBody.data(), outBody.size(), oebbCfg.lines[1], oebbCfg, refEp, rOut, p2);

  core::DepartureModel oebbModel;
  oebbModel.ok = true;
  oebbModel.updatedStr = "15:24";
  oebbModel.rows = {rIn, rOut};
  ui::Screens::renderDepartures(c, oebbCfg, oebbModel, tel, 0, taps);
  c.savePbm("/tmp/offi_shots/oebb-liesing-normal.pbm");

  // 11. Mixed ÖBB + Wiener Linien (4 rows in Landscape)
  core::DepartureModel mixedModel = oebbModel;
  mixedModel.rows.push_back(mNormal.rows[0]);
  mixedModel.rows.push_back(mNormal.rows[1]);
  ui::Screens::renderDepartures(c, oebbCfg, mixedModel, tel, 0, taps);
  c.savePbm("/tmp/offi_shots/oebb-mixed-4rows.pbm");

  // 12. ÖBB Low-Power Mode
  oebbCfg.lowPowerMode = true;
  core::OebbParser::parseBoard(inBody.data(), inBody.size(), oebbCfg.lines[0], oebbCfg, refEp, rIn, p1);
  core::OebbParser::parseBoard(outBody.data(), outBody.size(), oebbCfg.lines[1], oebbCfg, refEp, rOut, p2);
  oebbModel.rows = {rIn, rOut};
  ui::Screens::renderDepartures(c, oebbCfg, oebbModel, tel, 0, taps);
  c.savePbm("/tmp/offi_shots/oebb-liesing-lowpower.pbm");
  oebbCfg.lowPowerMode = false;

  // 13. Liesing Unified Line & Direction Picker (ÖBB + WL buses)
  auto liesingRes = catalog.searchStops("Liesing", 1);
  if (!liesingRes.empty()) {
    auto lPlats = catalog.platformsForStop(liesingRes[0].stopIdx);
    ui::Screens::renderLinePicker(c, oebbCfg, "Liesing", lPlats, 0, taps);
    c.savePbm("/tmp/offi_shots/oebb-liesing-picker.pbm");
  }

  return 0;
}
