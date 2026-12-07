#include <unity.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>

#include "core/StationCatalog.h"
#include "core/StationDbBuilder.h"
#include "core/Types.h"
#include "core/WienerLinienParser.h"
#include "ui/Canvas.h"
#include "ui/Keyboard.h"
#include "ui/Screens.h"

static std::string readFile(const char* path) {
  std::ifstream f(path, std::ios::binary);
  TEST_ASSERT_TRUE_MESSAGE(f.good(), path);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

void test_station_catalog_search_and_integrity() {
  core::StationCatalog catalog;
  TEST_ASSERT_TRUE(catalog.loadFromFile("data/stations.tsv"));
  TEST_ASSERT_GREATER_THAN(1500, catalog.stopCount());
  TEST_ASSERT_GREATER_THAN(5000, catalog.entryCount());

  auto res1 = catalog.searchStops("Gatterb");
  TEST_ASSERT_FALSE(res1.empty());
  TEST_ASSERT_EQUAL_STRING("Gatterburggasse", res1[0].stopName.c_str());

  auto res2 = catalog.searchStops("doebling");
  bool foundDoebling = false;
  for (const auto& r : res2) {
    if (r.stopName.find("Döbling") != std::string::npos) foundDoebling = true;
  }
  TEST_ASSERT_TRUE(foundDoebling);

  auto res3 = catalog.searchStops("Niederhofstrasse");
  TEST_ASSERT_FALSE(res3.empty());
  TEST_ASSERT_EQUAL_STRING("Niederhofstraße", res3[0].stopName.c_str());

  // Accented Vienna stop names
  auto a1 = catalog.searchStops("Esterhazy");
  TEST_ASSERT_FALSE(a1.empty());
  TEST_ASSERT_EQUAL_STRING("Esterházygasse", a1[0].stopName.c_str());
  auto a2 = catalog.searchStops("Linne");
  TEST_ASSERT_FALSE(a2.empty());
  TEST_ASSERT_EQUAL_STRING("Linnéplatz", a2[0].stopName.c_str());
  auto a3 = catalog.searchStops("Bleriot");
  TEST_ASSERT_FALSE(a3.empty());
  TEST_ASSERT_EQUAL_STRING("Blériotgasse", a3[0].stopName.c_str());

  // Reject corrupt headers, negative values, overflow, and non-numeric RBLs
  core::StationCatalog bad;
  std::string c1 = "# version=2026-12-07 stops=99 entries=99\nGatterburggasse\t38\tSchottentor\t2985\tT\n";
  TEST_ASSERT_FALSE(bad.loadFromBuffer(c1.data(), c1.size()));
  std::string c2 = "# version=2026-12-07 stops=-1 entries=1\nGatterburggasse\t38\tSchottentor\t2985\tT\n";
  TEST_ASSERT_FALSE(bad.loadFromBuffer(c2.data(), c2.size()));
  std::string c3 = "# version=2026-12-07 stops=1 entries=1\nGatterburggasse\t38\tSchottentor\tabc\tT\n";
  TEST_ASSERT_FALSE(bad.loadFromBuffer(c3.data(), c3.size()));
  std::string c4 = "# version=2026-12-07 stops=1 entries=1\nGatterburggasse\t38\tSchottentor\t0\tT\n";
  TEST_ASSERT_FALSE(bad.loadFromBuffer(c4.data(), c4.size()));
  // Subsequent # comment line must NOT reset previously parsed header stops=/entries= counts!
  // Conflicting duplicate counts on the SAME comment line must also be rejected!
  std::string c5 =
      "# version=2026-12-07 stops=2 entries=2\n"
      "# extra comment\n"
      "Gatterburggasse\t38\tSchottentor\t2985\tT\n";
  TEST_ASSERT_FALSE(bad.loadFromBuffer(c5.data(), c5.size()));
  std::string c6 = "# version=2026-12-07 stops=1 stops=2 entries=1\nGatterburggasse\t38\tSchottentor\t2985\tT\n";
  TEST_ASSERT_FALSE(bad.loadFromBuffer(c6.data(), c6.size()));
}

void test_station_db_builder_ota_and_reconciliation() {
  std::string hCsv = readFile("test/fixtures/mini_haltestellen.csv");
  std::string lCsv = readFile("test/fixtures/mini_linien.csv");
  std::string sCsv = readFile("test/fixtures/mini_steige.csv");

  // Default Vienna coverage threshold (1500/5200) must reject small/partial CSVs
  std::string dummy;
  TEST_ASSERT_FALSE(core::StationDbBuilder::buildTsv(
      hCsv.data(), hCsv.size(), lCsv.data(), lCsv.size(), sCsv.data(), sCsv.size(),
      "2026-12-07", [&](const std::string& ln) { dummy += ln; return true; }));

  // Swapped column order in linien.csv must still resolve BEZEICHNUNG properly by header name!
  std::string lSwapped =
      "\"LINIEN_ID\";\"REIHENFOLGE\";\"BEZEICHNUNG\";\"ECHTZEIT\";\"VERKEHRSMITTEL\";\"STAND\"\n"
      "2001;380;\"38\";1;\"ptTram\";\n"
      "2002;110;\"10A\";1;\"ptBusCity\";\n";

  std::string tsvOut;
  int sCnt = 0, eCnt = 0;
  TEST_ASSERT_TRUE(core::StationDbBuilder::buildTsv(
      hCsv.data(), hCsv.size(), lSwapped.data(), lSwapped.size(), sCsv.data(), sCsv.size(),
      "2026-12-07", [&](const std::string& ln) { tsvOut += ln; return true; },
      &sCnt, &eCnt, 1, 1));
  TEST_ASSERT_EQUAL_INT(4, sCnt);
  TEST_ASSERT_EQUAL_INT(5, eCnt);
  TEST_ASSERT_TRUE(tsvOut.find("Gatterburggasse\t38\tSchottentor\t2985\tT\n") != std::string::npos);
  TEST_ASSERT_TRUE(tsvOut.find("Gatterburggasse\t380\t") == std::string::npos);  // Not sort order!
  TEST_ASSERT_TRUE(tsvOut.find("Schottentor\t38\tSchottentor\t") == std::string::npos);

  // Mid-line truncated CSV must be rejected
  std::string sTrunc = sCsv.substr(0, sCsv.size() - 12);
  std::string dummy2;
  TEST_ASSERT_FALSE(core::StationDbBuilder::buildTsv(
      hCsv.data(), hCsv.size(), lCsv.data(), lCsv.size(), sTrunc.data(), sTrunc.size(),
      "2026-12-07", [&](const std::string& ln) { dummy2 += ln; return true; },
      nullptr, nullptr, 1, 1));

  // Extra unexpected column in a CSV row must be rejected
  std::string lExtraCol = lCsv + "2003;\"U4\";4;1;\"ptMetro\";;EXTRA\n";
  TEST_ASSERT_FALSE(core::StationDbBuilder::buildTsv(
      hCsv.data(), hCsv.size(), lExtraCol.data(), lExtraCol.size(), sCsv.data(), sCsv.size(),
      "2026-12-07", [&](const std::string& ln) { dummy2 += ln; return true; },
      nullptr, nullptr, 1, 1));

  // Missing Metro (U-Bahn) or realtime lines declared in linien.csv (e.g. 5%-truncated steige.csv) must be rejected!
  std::string lWithU4 = lCsv + "2003;\"U4\";4;1;\"ptMetro\";\n";
  TEST_ASSERT_FALSE(core::StationDbBuilder::buildTsv(
      hCsv.data(), hCsv.size(), lWithU4.data(), lWithU4.size(), sCsv.data(), sCsv.size(),
      "2026-12-07", [&](const std::string& ln) { dummy2 += ln; return true; },
      nullptr, nullptr, 1, 1));

  // RBL reconciliation & metadata refresh
  core::StationCatalog miniCat;
  TEST_ASSERT_TRUE(miniCat.loadFromBuffer(tsvOut.data(), tsvOut.size()));
  core::AppConfig rCfg;
  rCfg.lineCount = 2;
  rCfg.lines[0] = {9999, "Gatterburggasse", "38", "Schottentor", 'T'};
  rCfg.lines[1] = {8888, "Unbekannt", "99", "Nirgendwo", 'B'};
  int migrated = 0, missing = 0;
  bool metaUpdated = false;
  miniCat.reconcileSelectedLines(rCfg, migrated, missing, &metaUpdated);
  TEST_ASSERT_EQUAL_INT(1, migrated);
  TEST_ASSERT_EQUAL_INT(1, missing);
  TEST_ASSERT_EQUAL_UINT32(2985, rCfg.lines[0].rbl);
}

void test_parser_departures_shortturn_and_disruptions() {
  core::AppConfig cfg;
  cfg.lang = core::Language::DE;
  cfg.lineCount = 2;
  cfg.lines[0] = {205, "Pokornygasse", "37", "Schottentor", 'T'};
  cfg.lines[1] = {2985, "Gatterburggasse", "38", "Schottentor", 'T'};

  // Strict ISO timestamp validation
  int64_t ep = 0;
  char hhmm[8] = {0};
  TEST_ASSERT_TRUE(core::WienerLinienParser::parseIsoTime("2026-11-26T20:21:00.000+0100", ep, hhmm));
  TEST_ASSERT_EQUAL_STRING("20:21", hhmm);
  TEST_ASSERT_FALSE(core::WienerLinienParser::parseIsoTime("2026-02-31T10:00:00+0100", ep, hhmm));
  TEST_ASSERT_FALSE(core::WienerLinienParser::parseIsoTime("2026-11-26T20:21:00+XX", ep, hhmm));
  TEST_ASSERT_FALSE(core::WienerLinienParser::parseIsoTime("2026-11-26T20:21:00+9966", ep, hhmm));

  std::string sampleNormal = readFile("test/fixtures/sample-payload.json");
  std::string sampleAlert = readFile("test/fixtures/sample-payload-stoerung.json");

  auto mNormal = core::WienerLinienParser::parseResponse(sampleNormal.data(), sampleNormal.size(), cfg, 0, nullptr);
  TEST_ASSERT_TRUE(mNormal.ok);
  TEST_ASSERT_EQUAL_UINT(2, mNormal.rows.size());
  TEST_ASSERT_TRUE(mNormal.alerts.empty());

  auto mAlert = core::WienerLinienParser::parseResponse(sampleAlert.data(), sampleAlert.size(), cfg, 0, nullptr);
  TEST_ASSERT_TRUE(mAlert.ok);
  TEST_ASSERT_FALSE(mAlert.alerts.empty());
  TEST_ASSERT_TRUE(mAlert.rows[1].disrupted);
  TEST_ASSERT_FALSE(mAlert.rows[0].disrupted);

  // Short-turn 10A -> Johnstraße
  core::AppConfig cfg10A;
  cfg10A.lineCount = 1;
  cfg10A.lines[0] = {2985, "Gatterburggasse", "10A", "Niederhofstraße", 'B'};
  cfg10A.lowPowerMode = true;
  auto m10A = core::WienerLinienParser::parseResponse(sampleNormal.data(), sampleNormal.size(), cfg10A, 0, nullptr);
  TEST_ASSERT_TRUE(m10A.ok);
  bool foundJohn = false;
  for (const auto& d : m10A.rows[0].departures) {
    if (d.shortTowards.find("Johnstraße") != std::string::npos) foundJohn = true;
  }
  TEST_ASSERT_TRUE(foundJohn);

  // Pure stop-only disruption (relatedStops without relatedLines)
  const char* stopOnlyJson = R"JSON({
    "message": {"value": "OK", "serverTime": "2026-11-26T20:20:00.000+0100"},
    "data": {
      "monitors": [{
        "locationStop": {"properties": {"name": "60200376", "title": "Gatterburggasse", "attributes": {"rbl": 2985}}},
        "lines": [{"name": "38", "towards": "Schottentor", "departures": {"departure": []}}]
      }],
      "trafficInfos": [{
        "name": "stop_alert_1",
        "title": "Aufzug außer Betrieb",
        "description": "Aufzug am Bahnsteig 1 gestört.",
        "status": "active",
        "relatedStops": [2985]
      }]
    }
  })JSON";
  core::AppConfig cfg38;
  cfg38.lineCount = 1;
  cfg38.lines[0] = {2985, "Gatterburggasse", "38", "Schottentor", 'T'};
  auto mStopAlert = core::WienerLinienParser::parseResponse(stopOnlyJson, std::strlen(stopOnlyJson), cfg38, 0, nullptr);
  TEST_ASSERT_TRUE(mStopAlert.ok);
  TEST_ASSERT_EQUAL_UINT(1, mStopAlert.alerts.size());
  TEST_ASSERT_TRUE(mStopAlert.rows[0].disrupted);
}

void test_dst_exact_quiet_hours() {
  setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
  tzset();

  core::AppConfig cfg;
  cfg.quietEnabled = true;

  // 1. Spring-forward 2026-03-29 00:30 CET -> 05:30 CEST = exact 4h (14400 s)
  cfg.quietStartMin = 0;
  cfg.quietEndMin = 5 * 60 + 30;
  int64_t ep = 0;
  char tmp[8];
  TEST_ASSERT_TRUE(core::WienerLinienParser::parseIsoTime("2026-03-29T00:30:00.000+0100", ep, tmp));
  TEST_ASSERT_EQUAL_UINT32(4 * 3600, core::secondsUntilQuietChange(cfg, ep));

  // 2. Spring-forward missing 02:30 -> quiet ends at 03:00 CEST (90 min = 5400 s from 00:30 CET!)
  cfg.quietEndMin = 2 * 60 + 30;
  TEST_ASSERT_EQUAL_UINT32(90 * 60, core::secondsUntilQuietChange(cfg, ep));

  // 3. Fall-back 2026-10-25 02:10 CEST (+0200) -> 02:30 CEST = exact 20 min (1200 s), NOT 80 min!
  cfg.quietStartMin = 0;
  cfg.quietEndMin = 2 * 60 + 30;
  TEST_ASSERT_TRUE(core::WienerLinienParser::parseIsoTime("2026-10-25T02:10:00.000+0200", ep, tmp));
  TEST_ASSERT_EQUAL_UINT32(20 * 60, core::secondsUntilQuietChange(cfg, ep));
}

void test_keyboard_and_screen_layout() {
  ui::Canvas c;
  c.setOrientation(core::Orientation::Landscape);
  ui::OnscreenKeyboard kb;
  kb.begin(ui::KbMode::Password, core::Language::DE, "Pass", "SSID", "");
  kb.render(c);

  // 64-byte PSK capacity
  kb.setText(std::string(63, 'a'));
  uint16_t dummyStop = 0;
  auto r = kb.handleTap(30, 300, dummyStop);
  TEST_ASSERT_TRUE(r == ui::KbResult::Changed || r == ui::KbResult::LayerChanged);
  TEST_ASSERT_EQUAL_UINT(64, kb.text().size());
  kb.handleTap(30, 300, dummyStop);
  TEST_ASSERT_EQUAL_UINT(64, kb.text().size());

  // Divider preservation on renderTopOnly()
  kb.render(c);
  int divY = kb.keysDirtyRect(c).y;
  TEST_ASSERT_TRUE(c.getPixel(400, divY));
  kb.renderTopOnly(c);
  TEST_ASSERT_TRUE(c.getPixel(400, divY));

  // Anti-overlap row count
  TEST_ASSERT_LESS_OR_EQUAL(2, ui::Screens::maxRowsPerPage(core::Orientation::Landscape, 2, false));
  TEST_ASSERT_LESS_OR_EQUAL(4, ui::Screens::maxRowsPerPage(core::Orientation::Portrait, 2, false));
  TEST_ASSERT_EQUAL_INT(4, ui::Screens::maxRowsPerPage(core::Orientation::Landscape, 0, false));

  // Long URL wrapping & pagination in Disruption Overlay
  core::AppConfig cfg;
  ui::TapList taps;
  core::TrafficAlert longAlert;
  longAlert.lines = {"38"};
  longAlert.title = "Lange Störung";
  longAlert.text = "https://www.wienerlinien.at/ogd_realtime/very_long_unbroken_url_segment_0123456789_0123456789_0123456789 ";
  for (int i = 0; i < 35; ++i) {
    longAlert.text += "Wegen einer Gleisbaustelle kommt es auf Linie 38 zu Verzögerungen. ";
  }
  int totalPages = 0;
  ui::Screens::renderDisruptionOverlay(c, cfg, {longAlert}, 0, totalPages, taps);
  TEST_ASSERT_GREATER_OR_EQUAL(2, totalPages);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_station_catalog_search_and_integrity);
  RUN_TEST(test_station_db_builder_ota_and_reconciliation);
  RUN_TEST(test_parser_departures_shortturn_and_disruptions);
  RUN_TEST(test_dst_exact_quiet_hours);
  RUN_TEST(test_keyboard_and_screen_layout);
  return UNITY_END();
}
