#include "app/ConfigStore.h"

#include <Preferences.h>

#include <cstring>

namespace app {

namespace {
constexpr const char* NS = "offimon";
constexpr const char* KEY_V3 = "cfg_v3";
constexpr const char* KEY_V2 = "cfg_v2";
constexpr const char* KEY_V1 = "cfg_v1";

struct SelectedLineV1V2 {
  uint32_t rbl;
  char stopName[48];
  char line[12];
  char terminus[48];
  char vtype;
};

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
  SelectedLineV1V2 lines[core::MAX_SELECTED_LINES];
};

struct AppConfigV2 {
  uint8_t version;
  bool onboarded;
  char wifiSsid[64];
  char wifiPass[65];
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
  SelectedLineV1V2 lines[core::MAX_SELECTED_LINES];
};

void copyLegacyLines(core::AppConfig& dst, const SelectedLineV1V2* src, uint8_t count) {
  uint8_t n = (count > core::MAX_SELECTED_LINES) ? core::MAX_SELECTED_LINES : count;
  for (uint8_t i = 0; i < n; ++i) {
    dst.lines[i] = core::SelectedLine{};
    dst.lines[i].rbl = src[i].rbl;
    std::strncpy(dst.lines[i].stopName, src[i].stopName, sizeof(dst.lines[i].stopName) - 1);
    std::strncpy(dst.lines[i].line, src[i].line, sizeof(dst.lines[i].line) - 1);
    std::strncpy(dst.lines[i].terminus, src[i].terminus, sizeof(dst.lines[i].terminus) - 1);
    dst.lines[i].vtype = src[i].vtype;
    dst.lines[i].provider = core::Provider::WienerLinien;
    dst.lines[i].dirEva = 0;
    dst.lines[i].productsMask[0] = '\0';
  }
}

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
    cfg.lines[i].productsMask[sizeof(cfg.lines[i].productsMask) - 1] = '\0';
    if (cfg.lines[i].provider != core::Provider::WienerLinien &&
        cfg.lines[i].provider != core::Provider::Oebb) {
      cfg.lines[i].provider = core::Provider::WienerLinien;
    }
    if (cfg.lines[i].provider == core::Provider::Oebb) {
      size_t mlen = std::strlen(cfg.lines[i].productsMask);
      bool maskOk = (mlen > 0 && mlen <= 15);
      for (size_t k = 0; maskOk && k < mlen; ++k) {
        if (cfg.lines[i].productsMask[k] != '0' && cfg.lines[i].productsMask[k] != '1') {
          maskOk = false;
        }
      }
      if (!maskOk) {
        std::strncpy(cfg.lines[i].productsMask, "0000110000000", sizeof(cfg.lines[i].productsMask) - 1);
        cfg.lines[i].productsMask[sizeof(cfg.lines[i].productsMask) - 1] = '\0';
      }
    }
  }
}

}  // namespace

void ConfigStore::load(core::AppConfig& cfg) {
  cfg = core::AppConfig{};
  Preferences prefs;
  if (!prefs.begin(NS, true)) return;

  bool loadedV3 = false;
  bool migrated = false;
  if (prefs.getBytesLength(KEY_V3) == sizeof(core::AppConfig)) {
    core::AppConfig tmp;
    if (prefs.getBytes(KEY_V3, &tmp, sizeof(tmp)) == sizeof(tmp) &&
        tmp.version == core::CONFIG_SCHEMA_VERSION) {
      cfg = tmp;
      loadedV3 = true;
    }
  }
  if (!loadedV3 && prefs.getBytesLength(KEY_V2) == sizeof(AppConfigV2)) {
    AppConfigV2 v2 = {};
    if (prefs.getBytes(KEY_V2, &v2, sizeof(v2)) == sizeof(v2) && v2.version == 2) {
      cfg.onboarded = v2.onboarded;
      std::strncpy(cfg.wifiSsid, v2.wifiSsid, sizeof(cfg.wifiSsid) - 1);
      std::strncpy(cfg.wifiPass, v2.wifiPass, sizeof(cfg.wifiPass) - 1);
      cfg.lang = v2.lang;
      cfg.orientation = v2.orientation;
      cfg.footerStatus = v2.footerStatus;
      cfg.refreshSec = v2.refreshSec;
      cfg.lowPowerMode = v2.lowPowerMode;
      cfg.quietEnabled = v2.quietEnabled;
      cfg.quietStartMin = v2.quietStartMin;
      cfg.quietEndMin = v2.quietEndMin;
      cfg.walkMinutes = v2.walkMinutes;
      cfg.lineCount = v2.lineCount;
      copyLegacyLines(cfg, v2.lines, v2.lineCount);
      migrated = true;
    }
  }
  if (!loadedV3 && !migrated && prefs.getBytesLength(KEY_V1) == sizeof(AppConfigV1)) {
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
      copyLegacyLines(cfg, v1.lines, v1.lineCount);
      migrated = true;
    }
  }
  prefs.end();

  sanitize(cfg);
  if (migrated && save(cfg)) {
    Preferences cleanup;
    if (cleanup.begin(NS, false)) {
      cleanup.remove(KEY_V2);
      cleanup.remove(KEY_V1);
      cleanup.end();
    }
  }
}

bool ConfigStore::save(const core::AppConfig& cfg) {
  Preferences prefs;
  if (!prefs.begin(NS, false)) return false;
  core::AppConfig copy = cfg;
  sanitize(copy);
  size_t written = prefs.putBytes(KEY_V3, &copy, sizeof(copy));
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
