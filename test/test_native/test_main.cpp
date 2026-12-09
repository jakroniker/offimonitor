#include <unity.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>

#include "core/OebbParser.h"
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

void test_oebb_catalog_merge_and_search() {
  core::StationCatalog catalog;
  TEST_ASSERT_TRUE(catalog.loadMergedFromFiles("data/stations.tsv", "data/oebb_stations.tsv"));
  TEST_ASSERT_GREATER_THAN(1500, catalog.wlStopCount());
  TEST_ASSERT_GREATER_THAN(50, catalog.oebbStopCount());
  TEST_ASSERT_GREATER_THAN(100, catalog.oebbEntryCount());

  // Liesing must merge ÖBB S-Bahn/REX directions at top with Wiener Linien buses below
  auto res = catalog.searchStops("Liesing", 6);
  TEST_ASSERT_FALSE(res.empty());
  TEST_ASSERT_EQUAL_STRING("Liesing", res[0].stopName.c_str());
  TEST_ASSERT_TRUE(res[0].linesSummary.find("S,") == 0);

  auto plats = catalog.platformsForStop(res[0].stopIdx);
  TEST_ASSERT_GREATER_OR_EQUAL(4, static_cast<int>(plats.size()));
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(core::Provider::Oebb),
                          static_cast<uint8_t>(plats[0].provider));
  TEST_ASSERT_EQUAL_UINT32(1192301, plats[0].rbl);
  TEST_ASSERT_EQUAL_UINT32(1191201, plats[0].dirEva);
  TEST_ASSERT_EQUAL_STRING("S", plats[0].line.c_str());
  TEST_ASSERT_EQUAL_STRING("Meidling / Wien Hbf", plats[0].terminus.c_str());

  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(core::Provider::Oebb),
                          static_cast<uint8_t>(plats[1].provider));
  TEST_ASSERT_EQUAL_UINT32(1192301, plats[1].rbl);
  TEST_ASSERT_EQUAL_UINT32(1231701, plats[1].dirEva);
  TEST_ASSERT_EQUAL_STRING("Mödling / Wr. Neustadt", plats[1].terminus.c_str());

  // Wiener Linien buses must still be present right below ÖBB entries
  bool has60A = false;
  for (const auto& p : plats) {
    if (p.provider == core::Provider::WienerLinien && p.line == "60A") has60A = true;
  }
  TEST_ASSERT_TRUE(has60A);

  // Breitensee must have real ÖBB S45 entries and NO dead WL vtype='S' entries
  auto bRes = catalog.searchStops("Breitensee", 4);
  TEST_ASSERT_FALSE(bRes.empty());
  TEST_ASSERT_EQUAL_STRING("Breitensee", bRes[0].stopName.c_str());
  auto bPlats = catalog.platformsForStop(bRes[0].stopIdx);
  int oebbCount = 0;
  int deadWlS = 0;
  for (const auto& p : bPlats) {
    if (p.provider == core::Provider::Oebb) ++oebbCount;
    if (p.provider == core::Provider::WienerLinien && p.vtype == 'S') ++deadWlS;
  }
  TEST_ASSERT_EQUAL_INT(2, oebbCount);
  TEST_ASSERT_EQUAL_INT(0, deadWlS);

  // Umland stop only in ÖBB catalog must be searchable with German folding
  auto mRes = catalog.searchStops("Moedling", 4);
  TEST_ASSERT_FALSE(mRes.empty());
  TEST_ASSERT_EQUAL_STRING("Mödling", mRes[0].stopName.c_str());

  // Corrupt ÖBB TSV must be rejected
  core::StationCatalog bad;
  std::string badMask = "# version=2026-12-08 stops=1 entries=1\nLiesing\tS\tMeidling\t1192301\t1191201\t12345\tS\n";
  TEST_ASSERT_FALSE(bad.loadMergedFromBuffers(nullptr, 0, badMask.data(), badMask.size()));
  std::string zeroEva = "# version=2026-12-08 stops=1 entries=1\nLiesing\tS\tMeidling\t0\t1191201\t0000110000000\tS\n";
  TEST_ASSERT_FALSE(bad.loadMergedFromBuffers(nullptr, 0, zeroEva.data(), zeroEva.size()));

  // ÖBB reconciliation keeps dirEva distinct and flags orphaned old WL S-Bahn selections
  core::AppConfig rCfg;
  rCfg.lineCount = 3;
  rCfg.lines[0] = {1192301, "Liesing", "S", "Meidling / Wien Hbf", 'S', core::Provider::Oebb, 1191201, "0000110000000"};
  rCfg.lines[1] = {1192301, "Liesing", "S", "Mödling / Wr. Neustadt", 'S', core::Provider::Oebb, 1231701, "0000110000000"};
  rCfg.lines[2] = {9504, "Breitensee", "S45", "Handelskai", 'S', core::Provider::WienerLinien, 0, ""};
  int migrated = 0, missing = 0;
  catalog.reconcileSelectedLines(rCfg, migrated, missing);
  TEST_ASSERT_EQUAL_INT(0, migrated);
  TEST_ASSERT_EQUAL_INT(1, missing);

  // Graceful fallback: corrupt ÖBB file next to valid WL file must still load WL catalog at boot
  const char* badOebbPath = "/tmp/offimonitor_corrupt_oebb.tsv";
  {
    std::ofstream bf(badOebbPath, std::ios::binary);
    bf << "# version=2026-12-08 stops=99 entries=99\nCORRUPT\tLINE\n";
  }
  core::StationCatalog fallbackCat;
  TEST_ASSERT_TRUE(fallbackCat.loadMergedFromFiles("data/stations.tsv", badOebbPath));
  TEST_ASSERT_GREATER_THAN(1500, fallbackCat.wlStopCount());
  TEST_ASSERT_EQUAL_UINT16(0, fallbackCat.oebbStopCount());
  std::remove(badOebbPath);
}

void test_oebb_parser_departures_delays_cancel_and_dst() {
  // HTML entity decoding & normalization
  TEST_ASSERT_EQUAL_STRING("Mödling", core::OebbParser::decodeHtmlEntities("M&#246;dling").c_str());
  TEST_ASSERT_EQUAL_STRING("Gießhübl", core::OebbParser::decodeHtmlEntities("Gie&#223;h&#252;bl").c_str());
  TEST_ASSERT_EQUAL_STRING("S1", core::OebbParser::normalizeTrainLine("S 1").c_str());
  TEST_ASSERT_EQUAL_STRING("S45", core::OebbParser::normalizeTrainLine("S 45").c_str());
  TEST_ASSERT_EQUAL_STRING("REX1", core::OebbParser::normalizeTrainLine("REX 1").c_str());
  TEST_ASSERT_EQUAL_STRING("CAT", core::OebbParser::normalizeTrainLine("Bus CAT").c_str());
  TEST_ASSERT_EQUAL_STRING("Wr. Neustadt Hbf", core::OebbParser::cleanDestination("Wr.Neustadt Hbf").c_str());
  TEST_ASSERT_EQUAL_STRING("Mödling", core::OebbParser::cleanDestination("M&#246;dling Bahnhof").c_str());
  TEST_ASSERT_EQUAL_STRING("Wien Raxstraße", core::OebbParser::cleanDestination("<b>Wien Raxstra&#223;e</b>").c_str());

  // HTTP Date header parsing & Vienna HH:MM formatting (CET & CEST)
  int64_t httpEp = 0;
  char vHHMM[8] = {0};
  TEST_ASSERT_TRUE(core::OebbParser::parseHttpDate("Tue, 08 Dec 2026 14:24:10 GMT", httpEp));
  core::OebbParser::formatViennaHHMM(httpEp, vHHMM);
  TEST_ASSERT_EQUAL_STRING("15:24", vHHMM);
  TEST_ASSERT_TRUE(core::OebbParser::parseHttpDate("Wed, 15 Jul 2026 10:05:00 GMT", httpEp));
  core::OebbParser::formatViennaHHMM(httpEp, vHHMM);
  TEST_ASSERT_EQUAL_STRING("12:05", vHHMM);

  // Doubled autumn DST fallback hour (2026-10-25 02:15 CEST vs CET disambiguation)
  int64_t refCest = 0, refCet = 0, epFall1 = 0, epFall2 = 0;
  char tmpDst[8] = {0};
  TEST_ASSERT_TRUE(core::WienerLinienParser::parseIsoTime("2026-10-25T02:10:00+0200", refCest, tmpDst));
  TEST_ASSERT_TRUE(core::WienerLinienParser::parseIsoTime("2026-10-25T02:10:00+0100", refCet, tmpDst));
  TEST_ASSERT_TRUE(core::OebbParser::parseViennaDateTime("25.10.2026", "02:15", refCest, epFall1, tmpDst));
  TEST_ASSERT_TRUE(core::OebbParser::parseViennaDateTime("25.10.2026", "02:15", refCet, epFall2, tmpDst));
  TEST_ASSERT_EQUAL_INT64(300, epFall1 - refCest);
  TEST_ASSERT_EQUAL_INT64(300, epFall2 - refCet);
  TEST_ASSERT_EQUAL_INT64(3600, epFall2 - epFall1);

  // Vienna CET (+01:00) & CEST (+02:00) parsing
  int64_t epCet = 0, epCest = 0;
  char hhmm[8] = {0};
  TEST_ASSERT_TRUE(core::OebbParser::parseViennaDateTime("08.12.2026", "15:24", 0, epCet, hhmm));
  TEST_ASSERT_EQUAL_STRING("15:24", hhmm);
  int64_t expectedCet = 0;
  char tmp[8] = {0};
  TEST_ASSERT_TRUE(core::WienerLinienParser::parseIsoTime("2026-12-08T15:24:00+0100", expectedCet, tmp));
  TEST_ASSERT_EQUAL_INT64(expectedCet, epCet);

  TEST_ASSERT_TRUE(core::OebbParser::parseViennaDateTime("15.07.2026", "12:00", 0, epCest, hhmm));
  int64_t expectedCest = 0;
  TEST_ASSERT_TRUE(core::WienerLinienParser::parseIsoTime("2026-07-15T12:00:00+0200", expectedCest, tmp));
  TEST_ASSERT_EQUAL_INT64(expectedCest, epCest);

  // URL building (ÖBB vs WL isolation)
  core::AppConfig cfg;
  cfg.lang = core::Language::DE;
  cfg.lineCount = 2;
  cfg.lines[0] = {1192301, "Liesing", "S", "Meidling / Wien Hbf", 'S', core::Provider::Oebb, 1191201, "0000110000000"};
  cfg.lines[1] = {1192301, "Liesing", "S", "Mödling / Wr. Neustadt", 'S', core::Provider::Oebb, 1231701, "0000110000000"};
  TEST_ASSERT_EQUAL_STRING("", core::WienerLinienParser::buildMonitorUrl(cfg).c_str());

  std::string urlIn = core::OebbParser::buildBoardUrl(cfg.lines[0], 20);
  TEST_ASSERT_TRUE(urlIn.find("https://fahrplan.oebb.at/bin/stboard.exe/dn") == 0);
  TEST_ASSERT_TRUE(urlIn.find("evaId=1192301") != std::string::npos);
  TEST_ASSERT_TRUE(urlIn.find("dirInput=1191201") != std::string::npos);
  TEST_ASSERT_TRUE(urlIn.find("productsFilter=0000110000000") != std::string::npos);

  // Parse inbound Liesing fixture at 15:24 CET
  std::string inBody = readFile("test/fixtures/sample-oebb-liesing-in.json");
  core::DepartureRow rowIn;
  bool anyPlanned = false;
  TEST_ASSERT_TRUE(core::OebbParser::parseBoard(inBody.data(), inBody.size(), cfg.lines[0], cfg,
                                                expectedCet, rowIn, anyPlanned));
  TEST_ASSERT_FALSE(anyPlanned);
  TEST_ASSERT_EQUAL_UINT(3, rowIn.departures.size());  // Normal mode capped at 3
  TEST_ASSERT_EQUAL_STRING("S1", rowIn.departures[0].trainLine.c_str());
  TEST_ASSERT_EQUAL_INT(3, rowIn.departures[0].minutes);
  TEST_ASSERT_EQUAL_STRING("15:27", rowIn.departures[0].timeStr);
  TEST_ASSERT_EQUAL_STRING("Wien Hbf", rowIn.departures[0].shortTowards.c_str());
  TEST_ASSERT_EQUAL_STRING("2", rowIn.departures[0].platform.c_str());

  // Second train: S2 delayed +4 min (15:30 planned -> 15:34 real = 10 min) with platform change
  TEST_ASSERT_EQUAL_STRING("S2", rowIn.departures[1].trainLine.c_str());
  TEST_ASSERT_EQUAL_INT(10, rowIn.departures[1].minutes);
  TEST_ASSERT_EQUAL_INT(4, rowIn.departures[1].delayMinutes);
  TEST_ASSERT_EQUAL_STRING("15:34", rowIn.departures[1].timeStr);
  TEST_ASSERT_EQUAL_STRING("15:30", rowIn.departures[1].plannedTimeStr);
  TEST_ASSERT_TRUE(rowIn.departures[1].platformChanged);

  // Parse outbound Liesing fixture: delayed S3 (+8 min -> 15:26) + cancelled S2 (15:28) + REX1 (15:44)
  std::string outBody = readFile("test/fixtures/sample-oebb-liesing-out.json");
  core::DepartureRow rowOut;
  TEST_ASSERT_TRUE(core::OebbParser::parseBoard(outBody.data(), outBody.size(), cfg.lines[1], cfg,
                                                expectedCet, rowOut, anyPlanned));
  TEST_ASSERT_EQUAL_UINT(3, rowOut.departures.size());
  TEST_ASSERT_EQUAL_STRING("S3", rowOut.departures[0].trainLine.c_str());
  TEST_ASSERT_EQUAL_INT(2, rowOut.departures[0].minutes);
  TEST_ASSERT_EQUAL_INT(8, rowOut.departures[0].delayMinutes);
  TEST_ASSERT_EQUAL_STRING("Wr. Neustadt Hbf", rowOut.departures[0].shortTowards.c_str());

  TEST_ASSERT_EQUAL_STRING("S2", rowOut.departures[1].trainLine.c_str());
  TEST_ASSERT_TRUE(rowOut.departures[1].cancelled);
  TEST_ASSERT_EQUAL_STRING("Mödling", rowOut.departures[1].shortTowards.c_str());

  TEST_ASSERT_EQUAL_STRING("REX1", rowOut.departures[2].trainLine.c_str());
  TEST_ASSERT_EQUAL_INT(20, rowOut.departures[2].minutes);

  // Walk minutes filter (5 min) must filter out the 2-min S3 and 4-min cancelled S2
  cfg.walkMinutes = 5;
  core::DepartureRow rowWalk;
  TEST_ASSERT_TRUE(core::OebbParser::parseBoard(outBody.data(), outBody.size(), cfg.lines[1], cfg,
                                                expectedCet, rowWalk, anyPlanned));
  TEST_ASSERT_EQUAL_UINT(2, rowWalk.departures.size());
  TEST_ASSERT_EQUAL_STRING("REX1", rowWalk.departures[0].trainLine.c_str());

  // Clock unavailable fallback (nowEpochSec == 0): must NOT drop trains due to walkMinutes or emit 0 min
  core::DepartureRow rowNoClock;
  TEST_ASSERT_TRUE(core::OebbParser::parseBoard(inBody.data(), inBody.size(), cfg.lines[0], cfg,
                                                0, rowNoClock, anyPlanned));
  TEST_ASSERT_EQUAL_UINT(3, rowNoClock.departures.size());
  TEST_ASSERT_EQUAL_INT(-1, rowNoClock.departures[0].minutes);
  cfg.walkMinutes = 0;

  // Midnight rollover with omitted `dld` (planned 23:55 -> delayed 00:05 next day)
  const char* midnightBody = R"JSON(journeysObj = {
    "stationName":"Liesing (Wien)",
    "stationEvaId":"1192301",
    "rtInfo":true,
    "journey":[
      {"ti":"23:55","da":"08.12.2026","pr":"S 1","st":"Wien Hbf","tr":"2","trChg":false,
       "rt":{"status":null,"dlm":"10","dlt":"00:05","dld":""}}
    ]
  })JSON";
  int64_t refLate = 0;
  TEST_ASSERT_TRUE(core::WienerLinienParser::parseIsoTime("2026-12-08T23:50:00+0100", refLate, tmp));
  core::DepartureRow rowMid;
  TEST_ASSERT_TRUE(core::OebbParser::parseBoard(midnightBody, std::strlen(midnightBody), cfg.lines[0], cfg,
                                                refLate, rowMid, anyPlanned));
  TEST_ASSERT_EQUAL_UINT(1, rowMid.departures.size());
  TEST_ASSERT_EQUAL_INT(15, rowMid.departures[0].minutes);
  TEST_ASSERT_EQUAL_STRING("00:05", rowMid.departures[0].timeStr);
  TEST_ASSERT_EQUAL_STRING("23:55", rowMid.departures[0].plannedTimeStr);

  // Render ÖBB departures cleanly in Normal, Low-Power & Portrait modes without crashing
  core::DepartureModel model;
  model.ok = true;
  model.updatedStr = "15:24";
  model.rows = {rowIn, rowOut};
  core::DeviceTelemetry tel;
  ui::Canvas c;
  ui::TapList taps;
  c.setOrientation(core::Orientation::Landscape);
  ui::Screens::renderDepartures(c, cfg, model, tel, 0, taps);
  TEST_ASSERT_FALSE(taps.empty());

  cfg.lowPowerMode = true;
  ui::Screens::renderDepartures(c, cfg, model, tel, 0, taps);

  cfg.lowPowerMode = false;
  cfg.orientation = core::Orientation::Portrait;
  c.setOrientation(core::Orientation::Portrait);
  ui::Screens::renderDepartures(c, cfg, model, tel, 0, taps);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_station_catalog_search_and_integrity);
  RUN_TEST(test_station_db_builder_ota_and_reconciliation);
  RUN_TEST(test_parser_departures_shortturn_and_disruptions);
  RUN_TEST(test_dst_exact_quiet_hours);
  RUN_TEST(test_keyboard_and_screen_layout);
  RUN_TEST(test_oebb_catalog_merge_and_search);
  RUN_TEST(test_oebb_parser_departures_delays_cancel_and_dst);
  return UNITY_END();
}
