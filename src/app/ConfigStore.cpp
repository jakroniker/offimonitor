#include "app/ConfigStore.h"

#include <Preferences.h>

#include <cstring>

namespace app {

namespace {
constexpr const char* NS = "offimon";
constexpr const char* KEY_V2 = "cfg_v2";
constexpr const char* KEY_V1 = "cfg_v1";

struct AppConfigV1 {
  uint8_t version;
  bool onboarded;
  char wifiSsid[64];
  char wifiPass[64];
  core::Language lang;
  core::Orientation orientation;
  core::FooterStatusMode footerStatus;
  uint16_t refreshSec;
  bool lowPowerMode;
  bool quietEnabled;
  uint16_t quietStartMin;
  uint16_t quietEndMin;
  uint8_t walkMinutes;
  uint8_t lineCount;
  core::SelectedLine lines[core::MAX_SELECTED_LINES];
};

void sanitize(core::AppConfig& cfg) {
  cfg.version = core::CONFIG_SCHEMA_VERSION;
  cfg.wifiSsid[sizeof(cfg.wifiSsid) - 1] = '\0';
  cfg.wifiPass[sizeof(cfg.wifiPass) - 1] = '\0';

  if (cfg.lang != core::Language::DE && cfg.lang != core::Language::EN) {
    cfg.lang = core::Language::DE;
  }
  if (cfg.orientation != core::Orientation::Landscape &&
      cfg.orientation != core::Orientation::Portrait) {
    cfg.orientation = core::Orientation::Landscape;
  }
  if (cfg.footerStatus != core::FooterStatusMode::Minimal &&
      cfg.footerStatus != core::FooterStatusMode::Always) {
    cfg.footerStatus = core::FooterStatusMode::Always;
  }
  if (cfg.lineCount > core::MAX_SELECTED_LINES) cfg.lineCount = core::MAX_SELECTED_LINES;
  if (cfg.refreshSec != 30 && cfg.refreshSec != 60 && cfg.refreshSec != 120 && cfg.refreshSec != 300) {
    cfg.refreshSec = 60;
  }
  if (cfg.walkMinutes > 15) cfg.walkMinutes = 15;
  cfg.quietStartMin %= 1440;
  cfg.quietEndMin %= 1440;

  for (uint8_t i = 0; i < core::MAX_SELECTED_LINES; ++i) {
    cfg.lines[i].stopName[sizeof(cfg.lines[i].stopName) - 1] = '\0';
    cfg.lines[i].line[sizeof(cfg.lines[i].line) - 1] = '\0';
    cfg.lines[i].terminus[sizeof(cfg.lines[i].terminus) - 1] = '\0';
  }
}

}  // namespace

void ConfigStore::load(core::AppConfig& cfg) {
  cfg = core::AppConfig{};
  Preferences prefs;
  if (!prefs.begin(NS, true)) return;

  bool loadedV2 = false;
  bool migratedFromV1 = false;
  if (prefs.getBytesLength(KEY_V2) == sizeof(core::AppConfig)) {
    core::AppConfig tmp;
    if (prefs.getBytes(KEY_V2, &tmp, sizeof(tmp)) == sizeof(tmp) &&
        tmp.version == core::CONFIG_SCHEMA_VERSION) {
      cfg = tmp;
      loadedV2 = true;
    }
  }
  if (!loadedV2 && prefs.getBytesLength(KEY_V1) == sizeof(AppConfigV1)) {
    AppConfigV1 v1 = {};
    if (prefs.getBytes(KEY_V1, &v1, sizeof(v1)) == sizeof(v1) && v1.version == 1) {
      cfg.onboarded = v1.onboarded;
      std::strncpy(cfg.wifiSsid, v1.wifiSsid, sizeof(cfg.wifiSsid) - 1);
      std::strncpy(cfg.wifiPass, v1.wifiPass, sizeof(cfg.wifiPass) - 1);
      cfg.lang = v1.lang;
      cfg.orientation = v1.orientation;
      cfg.footerStatus = v1.footerStatus;
      cfg.refreshSec = v1.refreshSec;
      cfg.lowPowerMode = v1.lowPowerMode;
      cfg.quietEnabled = v1.quietEnabled;
      cfg.quietStartMin = v1.quietStartMin;
      cfg.quietEndMin = v1.quietEndMin;
      cfg.walkMinutes = v1.walkMinutes;
      cfg.lineCount = v1.lineCount;
      std::memcpy(cfg.lines, v1.lines, sizeof(cfg.lines));
      migratedFromV1 = true;
    }
  }
  prefs.end();

  sanitize(cfg);
  if (migratedFromV1) {
    (void)save(cfg);
  }
}

bool ConfigStore::save(const core::AppConfig& cfg) {
  Preferences prefs;
  if (!prefs.begin(NS, false)) return false;
  core::AppConfig copy = cfg;
  sanitize(copy);
  size_t written = prefs.putBytes(KEY_V2, &copy, sizeof(copy));
  prefs.end();
  return written == sizeof(copy);
}

bool ConfigStore::factoryReset() {
  Preferences prefs;
  if (!prefs.begin(NS, false)) return false;
  bool ok = prefs.clear();
  prefs.end();
  return ok;
}

}  // namespace app
