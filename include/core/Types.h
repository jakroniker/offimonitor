#pragma once

#include <cstdint>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace core {

static constexpr uint8_t MAX_SELECTED_LINES = 6;
static constexpr uint8_t CONFIG_SCHEMA_VERSION = 3;

enum class Provider : uint8_t {
  WienerLinien = 0,
  Oebb = 1,
};

enum class Language : uint8_t {
  DE = 0,
  EN = 1,
};

enum class Orientation : uint8_t {
  Landscape = 0,  // 800x480 (buttons on top)
  Portrait = 1,   // 480x800 (rotated 90° CW, buttons on right)
};

enum class FooterStatusMode : uint8_t {
  Minimal = 0,  // Only warn when battery < 15% or Wi-Fi offline
  Always = 1,   // Always show battery % & Wi-Fi indicator in footer
};

struct SelectedLine {
  uint32_t rbl = 0;            // WL RBL number OR ÖBB EVA station ID
  char stopName[48] = {0};
  char line[12] = {0};         // WL line ("38", "U4") OR ÖBB badge ("S", "ÖBB")
  char terminus[48] = {0};     // WL terminus OR ÖBB corridor destination ("Meidling / Wien Hbf")
  char vtype = 'B';            // U, T, B, N, S (S-Bahn/REX), Z (ÖBB all trains)
  Provider provider = Provider::WienerLinien;
  uint32_t dirEva = 0;         // ÖBB optional dirInput EVA ID (0 = all directions)
  char productsMask[16] = {0}; // ÖBB HAFAS productsFilter bitmask (e.g. "0000110000000")
};

inline bool isSameSelectionKey(const SelectedLine& a, Provider bProv, uint32_t bRbl,
                               const std::string& bLine, uint32_t bDirEva,
                               const std::string& bProductsMask) {
  if (a.provider != bProv || a.rbl != bRbl) return false;
  if (bProv == Provider::Oebb) {
    return a.dirEva == bDirEva && bLine == a.line && bProductsMask == a.productsMask;
  }
  return bLine == a.line;
}

struct AppConfig {
  uint8_t version = CONFIG_SCHEMA_VERSION;
  bool onboarded = false;
  char wifiSsid[64] = {0};
  char wifiPass[65] = {0};  // Supports up to 63-char WPA2 passphrase or 64-hex PSK + NUL
  Language lang = Language::DE;
  Orientation orientation = Orientation::Landscape;
  FooterStatusMode footerStatus = FooterStatusMode::Always;
  uint16_t refreshSec = 60;      // 30, 60, 120, 300 (normal mode)
  bool lowPowerMode = false;     // true = 30 min refresh, deep sleep, clock times
  bool quietEnabled = true;      // night quiet hours
  uint16_t quietStartMin = 0;    // 00:00 (minutes from midnight)
  uint16_t quietEndMin = 330;    // 05:30
  uint8_t walkMinutes = 0;       // 0..15 min filter
  uint8_t lineCount = 0;
  SelectedLine lines[MAX_SELECTED_LINES] = {};
};

struct DepartureItem {
  int minutes = 0;               // < 0 when device/server clock is unavailable
  char timeStr[8] = {0};         // "HH:MM" (effective departure time incl. delay)
  char plannedTimeStr[8] = {0};  // "HH:MM" (scheduled time, set for ÖBB departures)
  bool realtime = false;
  int64_t epochSec = 0;
  std::string shortTowards;      // WL short-turn OR ÖBB train destination ("Wien Hbf", "Flughafen Wien")
  std::string trainLine;         // ÖBB per-departure train designation ("S1", "S2", "REX1", "RJX65")
  std::string platform;          // ÖBB track/platform ("2", "3", "7A-B")
  int delayMinutes = 0;          // ÖBB real-time delay in minutes (>0 = delayed)
  bool platformChanged = false;
  bool cancelled = false;
};

struct DepartureRow {
  Provider provider = Provider::WienerLinien;
  uint32_t rbl = 0;
  uint32_t dirEva = 0;
  std::string line;
  std::string stopName;
  std::string towards;
  bool disrupted = false;
  bool fetchFailed = false;
  std::vector<DepartureItem> departures;
};

struct TrafficAlert {
  std::vector<std::string> lines;
  std::string title;
  std::string text;
};

struct DepartureModel {
  std::vector<DepartureRow> rows;
  std::vector<TrafficAlert> alerts;
  std::string error;
  std::string updatedStr;  // "HH:MM"
  bool anyPlanned = false;
  bool ok = false;
};

struct DeviceTelemetry {
  int batteryPct = -1;
  int voltageMv = 0;
  int currentMa = 0;
  bool currentValid = false;
  bool usbPower = false;
  bool batteryValid = false;
  float tempC = 0.0f;
  float humidityPct = 0.0f;
  bool envValid = false;
  int wifiRssi = 0;
  bool wifiConnected = false;
  std::string ipAddr;
  std::string macAddr;
  std::string dbVersion;
  int dbStops = 0;
  int dbEntries = 0;
  int dbOebbEntries = 0;
};

struct WifiNetwork {
  std::string ssid;
  int rssi = -100;
  bool encrypted = true;
};

inline bool isValidCivilDate(int year, int month, int day) {
  if (year < 1970 || year > 2099 || month < 1 || month > 12 || day < 1) return false;
  static const int DAYS[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int maxDay = DAYS[month - 1];
  if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || (year % 400 == 0))) {
    maxDay = 29;
  }
  return day <= maxDay;
}

inline bool isQuietNow(const AppConfig& cfg, int minutesFromMidnight) {
  if (!cfg.quietEnabled || minutesFromMidnight < 0) return false;
  int s = cfg.quietStartMin % 1440;
  int e = cfg.quietEndMin % 1440;
  if (s == e) return false;
  if (s < e) {
    return minutesFromMidnight >= s && minutesFromMidnight < e;
  }
  return minutesFromMidnight >= s || minutesFromMidnight < e;
}

// Compute exact real elapsed seconds until quiet-mode status flips (entering or leaving quiet hours).
// Steps in 60s increments using localtime_r() so spring-forward (missing 02:xx) and fall-back
// (repeated 02:xx) DST transitions are ALWAYS 100% exact without mktime() ambiguity!
inline uint32_t secondsUntilQuietChange(const AppConfig& cfg, int64_t nowEpochSec) {
  if (!cfg.quietEnabled || nowEpochSec < 1735689600LL) return 1800;
  if ((cfg.quietStartMin % 1440) == (cfg.quietEndMin % 1440)) return 1800;

  time_t nowT = static_cast<time_t>(nowEpochSec);
  struct tm lt = {};
  localtime_r(&nowT, &lt);
  bool currentlyQuiet = isQuietNow(cfg, lt.tm_hour * 60 + lt.tm_min);

  // Align to the next whole minute boundary
  int64_t nextMinEpoch = (nowEpochSec / 60 + 1) * 60;
  for (int step = 0; step < 1560; ++step) {  // Up to 26 hours covers fall-back 25h day
    time_t candT = static_cast<time_t>(nextMinEpoch + static_cast<int64_t>(step) * 60);
    struct tm clt = {};
    localtime_r(&candT, &clt);
    if (isQuietNow(cfg, clt.tm_hour * 60 + clt.tm_min) != currentlyQuiet) {
      int64_t diff = static_cast<int64_t>(candT) - nowEpochSec;
      return static_cast<uint32_t>(diff > 0 ? diff : 60);
    }
  }
  return 1800;
}

}  // namespace core
