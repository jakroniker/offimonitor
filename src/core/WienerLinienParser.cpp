#include "core/WienerLinienParser.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>

#include "core/I18n.h"
#include "core/PsramAlloc.h"
#include "core/StationCatalog.h"

namespace core {

namespace {

// ArduinoJson v7 allocator backed by PSRAM on ESP32-S3
struct PsramJsonAllocator : ArduinoJson::Allocator {
  void* allocate(size_t size) override { return psramAlloc(size); }
  void deallocate(void* pointer) override { psramFree(pointer); }
  void* reallocate(void* ptr, size_t new_size) override {
    if (!ptr) return allocate(new_size);
    if (new_size == 0) {
      deallocate(ptr);
      return nullptr;
    }
#if defined(ESP32) && !defined(OFFIMONITOR_NATIVE)
    if (psramFound()) {
      void* p = ps_realloc(ptr, new_size);
      if (p) return p;
    }
#endif
    return std::realloc(ptr, new_size);
  }
};

int64_t daysFromCivil(int y, unsigned m, unsigned d) {
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

std::string trimSpaces(const std::string& s) {
  size_t a = 0;
  while (a < s.size() && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n')) ++a;
  size_t b = s.size();
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
  return s.substr(a, b - a);
}

std::string collapseSpaces(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  bool prevSpace = false;
  for (char c : s) {
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!prevSpace && !out.empty()) {
        out.push_back(' ');
        prevSpace = true;
      }
    } else {
      out.push_back(c);
      prevSpace = false;
    }
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  return out;
}

}  // namespace

std::string WienerLinienParser::buildMonitorUrl(const AppConfig& cfg) {
  std::vector<uint32_t> rbls;
  for (uint8_t i = 0; i < cfg.lineCount && i < MAX_SELECTED_LINES; ++i) {
    if (cfg.lines[i].provider != Provider::WienerLinien) continue;
    uint32_t r = cfg.lines[i].rbl;
    if (r > 0 && std::find(rbls.begin(), rbls.end(), r) == rbls.end()) {
      rbls.push_back(r);
    }
  }
  if (rbls.empty()) return "";
  std::string url = "https://www.wienerlinien.at/ogd_realtime/monitor?";
  for (size_t i = 0; i < rbls.size(); ++i) {
    if (i > 0) url += "&";
    url += "rbl=" + std::to_string(rbls[i]);
  }
  url += "&activateTrafficInfo=stoerungkurz&activateTrafficInfo=stoerunglang";
  return url;
}

bool WienerLinienParser::parseIsoTime(const char* iso, int64_t& outEpochSec, char outLocalHHMM[8]) {
  if (!iso || std::strlen(iso) < 19) return false;
  int year = 0, mon = 0, day = 0, hour = 0, min = 0, sec = 0;
  int consumed = 0;
  if (std::sscanf(iso, "%4d-%2d-%2dT%2d:%2d:%2d%n", &year, &mon, &day, &hour, &min, &sec, &consumed) != 6 ||
      consumed != 19) {
    return false;
  }
  if (!isValidCivilDate(year, mon, day) || hour < 0 || hour > 23 || min < 0 || min > 59 ||
      sec < 0 || sec > 59) {
    return false;
  }

  // Optional fractional seconds (.000)
  const char* p = iso + 19;
  if (*p == '.') {
    ++p;
    if (!std::isdigit(static_cast<unsigned char>(*p))) return false;
    while (std::isdigit(static_cast<unsigned char>(*p))) ++p;
  }

  // Strict timezone suffix validation: Z, +HHMM, -HHMM, +HH:MM, -HH:MM (no garbage!)
  int tzOffsetSec = 0;
  if (*p == 'Z' || *p == 'z') {
    if (p[1] != '\0') return false;
  } else if (*p == '+' || *p == '-') {
    int sign = (*p == '-') ? -1 : 1;
    ++p;
    if (!std::isdigit(static_cast<unsigned char>(p[0])) ||
        !std::isdigit(static_cast<unsigned char>(p[1]))) {
      return false;
    }
    int tzh = (p[0] - '0') * 10 + (p[1] - '0');
    p += 2;
    if (*p == ':') ++p;
    if (!std::isdigit(static_cast<unsigned char>(p[0])) ||
        !std::isdigit(static_cast<unsigned char>(p[1])) || p[2] != '\0') {
      return false;
    }
    int tzm = (p[0] - '0') * 10 + (p[1] - '0');
    if (tzh > 14 || tzm > 59 || (tzh == 14 && tzm > 0)) return false;
    tzOffsetSec = sign * (tzh * 3600 + tzm * 60);
  } else {
    return false;
  }

  int64_t days = daysFromCivil(year, static_cast<unsigned>(mon), static_cast<unsigned>(day));
  int64_t localSec = days * 86400LL + hour * 3600LL + min * 60LL + sec;
  outEpochSec = localSec - tzOffsetSec;
  std::snprintf(outLocalHHMM, 8, "%02d:%02d", hour, min);
  return true;
}

std::string WienerLinienParser::cleanTowards(const std::string& raw) {
  std::string s = trimSpaces(raw);
  while (s.size() >= 2) {
    size_t len = s.size();
    char last = s[len - 1];
    char prev = s[len - 2];
    if (prev == ' ' && (last == 'U' || last == 'S' || last == 'R' || last == 'H')) {
      s.resize(len - 2);
      s = trimSpaces(s);
    } else {
      break;
    }
  }
  return s;
}

DepartureModel WienerLinienParser::parseResponse(const char* json, size_t len, const AppConfig& cfg,
                                                 int64_t nowEpochSec, const char* nowLocalHHMM) {
  DepartureModel model;
  model.updatedStr = (nowLocalHHMM && nowLocalHHMM[0]) ? nowLocalHHMM : "--:--";

  if (!json || len == 0) {
    model.error = tr(cfg.lang, Str::NoData);
    return model;
  }

  static PsramJsonAllocator psAlloc;

  JsonDocument filter(&psAlloc);
  filter["message"]["value"] = true;
  filter["message"]["serverTime"] = true;
  auto fMon = filter["data"]["monitors"][0];
  fMon["locationStop"]["properties"]["title"] = true;
  fMon["locationStop"]["properties"]["name"] = true;
  fMon["locationStop"]["properties"]["attributes"]["rbl"] = true;
  fMon["refTrafficInfoNames"] = true;
  auto fLine = fMon["lines"][0];
  fLine["name"] = true;
  fLine["towards"] = true;
  auto fDep = fLine["departures"]["departure"][0];
  fDep["departureTime"]["timeReal"] = true;
  fDep["departureTime"]["timePlanned"] = true;
  fDep["departureTime"]["countdown"] = true;
  fDep["vehicle"]["name"] = true;
  fDep["vehicle"]["towards"] = true;
  auto fInfo = filter["data"]["trafficInfos"][0];
  fInfo["name"] = true;
  fInfo["title"] = true;
  fInfo["reasonName"] = true;
  fInfo["description"] = true;
  fInfo["status"] = true;
  fInfo["relatedLines"][0] = true;
  fInfo["relatedStops"][0] = true;

  JsonDocument doc(&psAlloc);
  DeserializationError err = deserializeJson(
      doc, json, len, DeserializationOption::Filter(filter), DeserializationOption::NestingLimit(16));
  if (err) {
    model.error = std::string("JSON: ") + err.c_str();
    return model;
  }

  // Prefer serverTime from the API response so local RTC drift cannot skew countdowns
  int64_t refEpoch = nowEpochSec;
  const char* serverTime = doc["message"]["serverTime"].as<const char*>();
  if (serverTime && serverTime[0]) {
    int64_t srvEpoch = 0;
    char srvHHMM[8] = {0};
    if (parseIsoTime(serverTime, srvEpoch, srvHHMM)) {
      refEpoch = srvEpoch;
      model.updatedStr = srvHHMM;
    }
  }

  JsonArray monitors = doc["data"]["monitors"].as<JsonArray>();
  if (monitors.isNull()) {
    const char* msgVal = doc["message"]["value"].as<const char*>();
    if (msgVal && msgVal[0] && std::strcmp(msgVal, "OK") != 0) {
      model.error = std::string("Wiener Linien: ") + msgVal;
    } else {
      model.error = tr(cfg.lang, Str::NoData);
    }
    return model;
  }

  const size_t maxDeps = cfg.lowPowerMode ? 5 : 3;
  const int minMinutes = static_cast<int>(cfg.walkMinutes);

  // Per-row metadata for accurate disruption scoping
  struct RowScope {
    uint32_t rbl = 0;
    uint32_t diva = 0;
    std::string line;
    std::set<std::string> refInfoNames;
  };
  std::vector<RowScope> rowScopes;
  rowScopes.reserve(cfg.lineCount);
  model.rows.reserve(cfg.lineCount);

  for (uint8_t i = 0; i < cfg.lineCount && i < MAX_SELECTED_LINES; ++i) {
    const SelectedLine& sel = cfg.lines[i];
    if (sel.provider != Provider::WienerLinien) continue;
    DepartureRow row;
    row.provider = Provider::WienerLinien;
    row.rbl = sel.rbl;
    row.line = sel.line;
    row.stopName = sel.stopName;
    row.towards = cleanTowards(sel.terminus);

    RowScope scope;
    scope.rbl = sel.rbl;
    scope.line = sel.line;

    for (JsonObject mon : monitors) {
      uint32_t monRbl = mon["locationStop"]["properties"]["attributes"]["rbl"].as<uint32_t>();
      if (monRbl != sel.rbl) continue;

      const char* stopTitle = mon["locationStop"]["properties"]["title"].as<const char*>();
      if (stopTitle && stopTitle[0] && row.stopName.empty()) {
        row.stopName = stopTitle;
      }
      const char* divaStr = mon["locationStop"]["properties"]["name"].as<const char*>();
      if (divaStr && divaStr[0]) {
        scope.diva = static_cast<uint32_t>(std::strtoul(divaStr, nullptr, 10));
      }

      // Collect monitor-level referenced trafficInfo names (comma-separated string or array)
      JsonVariant refNames = mon["refTrafficInfoNames"];
      if (refNames.is<const char*>()) {
        std::string s = refNames.as<const char*>();
        size_t p = 0;
        while (p < s.size()) {
          size_t c = s.find(',', p);
          if (c == std::string::npos) c = s.size();
          std::string tok = trimSpaces(s.substr(p, c - p));
          if (!tok.empty()) scope.refInfoNames.insert(tok);
          p = c + 1;
        }
      } else if (refNames.is<JsonArray>()) {
        for (JsonVariant v : refNames.as<JsonArray>()) {
          if (v.is<const char*>()) scope.refInfoNames.insert(trimSpaces(v.as<const char*>()));
        }
      }

      JsonArray lines = mon["lines"].as<JsonArray>();
      for (JsonObject ln : lines) {
        const char* lname = ln["name"].as<const char*>();
        if (!lname || row.line != lname) continue;
        const char* tw = ln["towards"].as<const char*>();
        if (tw && tw[0]) {
          row.towards = cleanTowards(tw);
        }
        std::string rowTowardsFolded = StationCatalog::foldQuery(row.towards);

        JsonArray deps = ln["departures"]["departure"].as<JsonArray>();
        for (JsonObject dep : deps) {
          // Check vehicle-level line override if present
          const char* vehLine = dep["vehicle"]["name"].as<const char*>();
          if (vehLine && vehLine[0] && row.line != vehLine) continue;

          JsonObject dt = dep["departureTime"].as<JsonObject>();
          if (dt.isNull()) continue;
          const char* tReal = dt["timeReal"].as<const char*>();
          const char* tPlan = dt["timePlanned"].as<const char*>();
          int64_t depEpoch = 0;
          char hhmm[8] = {0};
          bool isRealtime = false;
          if (tReal && tReal[0] && parseIsoTime(tReal, depEpoch, hhmm)) {
            isRealtime = true;
          } else if (tPlan && tPlan[0] && parseIsoTime(tPlan, depEpoch, hhmm)) {
            isRealtime = false;
          } else {
            continue;
          }

          int mins = 0;
          if (refEpoch > 0) {
            int64_t diff = depEpoch - refEpoch;
            if (diff < 0) continue;
            mins = static_cast<int>(diff / 60);
          } else if (!dt["countdown"].isNull()) {
            mins = dt["countdown"].as<int>();
            if (mins < 0) continue;
          }
          if (mins < minMinutes) continue;

          DepartureItem item;
          item.minutes = mins;
          std::strncpy(item.timeStr, hhmm, sizeof(item.timeStr) - 1);
          item.timeStr[sizeof(item.timeStr) - 1] = '\0';
          item.realtime = isRealtime;
          item.epochSec = depEpoch;

          // Detect short-turn / differing vehicle destination (e.g., 10A terminating at Johnstraße)
          const char* vehTowards = dep["vehicle"]["towards"].as<const char*>();
          if (vehTowards && vehTowards[0]) {
            std::string cleanedVeh = cleanTowards(vehTowards);
            if (!cleanedVeh.empty() &&
                StationCatalog::foldQuery(cleanedVeh) != rowTowardsFolded) {
              item.shortTowards = cleanedVeh;
            }
          }
          row.departures.push_back(std::move(item));
        }
      }
    }

    std::sort(row.departures.begin(), row.departures.end(),
              [](const DepartureItem& a, const DepartureItem& b) { return a.epochSec < b.epochSec; });
    if (row.departures.size() > maxDeps) {
      row.departures.resize(maxDeps);
    }
    for (const auto& d : row.departures) {
      if (!d.realtime) model.anyPlanned = true;
    }
    model.rows.push_back(std::move(row));
    rowScopes.push_back(std::move(scope));
  }

  // Parse active trafficInfos with accurate per-row scoping (refTrafficInfoNames + relatedStops + relatedLines)
  JsonArray infos = doc["data"]["trafficInfos"].as<JsonArray>();
  std::set<std::string> seenAlerts;
  if (!infos.isNull()) {
    for (JsonObject info : infos) {
      const char* status = info["status"].as<const char*>();
      if (status && status[0] && std::strcmp(status, "active") != 0) continue;

      const char* nameKey = info["name"].as<const char*>();
      const char* title = info["title"].as<const char*>();
      const char* reason = info["reasonName"].as<const char*>();
      const char* desc = info["description"].as<const char*>();

      std::string infoName = (nameKey && nameKey[0]) ? trimSpaces(nameKey) : "";

      std::set<std::string> infoLines;
      for (JsonVariant v : info["relatedLines"].as<JsonArray>()) {
        if (v.is<const char*>()) infoLines.insert(trimSpaces(v.as<const char*>()));
      }
      std::set<uint32_t> infoStops;
      for (JsonVariant v : info["relatedStops"].as<JsonArray>()) {
        uint32_t sv = v.as<uint32_t>();
        if (sv > 0) infoStops.insert(sv);
      }

      std::vector<std::string> matchedLines;
      for (size_t idx = 0; idx < rowScopes.size(); ++idx) {
        const auto& sc = rowScopes[idx];
        bool refMatch = (!infoName.empty() && sc.refInfoNames.count(infoName) > 0);
        bool lineMatch = infoLines.count(sc.line) > 0;
        bool stopMatch = infoStops.empty() || infoStops.count(sc.rbl) > 0 ||
                         (sc.diva > 0 && infoStops.count(sc.diva) > 0);

        bool applies = false;
        if (refMatch && (infoLines.empty() || lineMatch)) {
          applies = true;
        } else if (lineMatch && stopMatch) {
          applies = true;
        } else if (infoLines.empty() && !infoStops.empty() && stopMatch) {
          // Pure stop-level disruption (relatedStops without relatedLines)
          applies = true;
        }

        if (applies) {
          model.rows[idx].disrupted = true;
          if (std::find(matchedLines.begin(), matchedLines.end(), sc.line) == matchedLines.end()) {
            matchedLines.push_back(sc.line);
          }
        }
      }

      if (matchedLines.empty()) continue;

      std::string dedupKey = !infoName.empty() ? infoName : ((title && title[0]) ? std::string(title) : "");
      if (!dedupKey.empty() && seenAlerts.count(dedupKey)) continue;
      if (!dedupKey.empty()) seenAlerts.insert(dedupKey);

      TrafficAlert alert;
      alert.lines = std::move(matchedLines);
      if (reason && reason[0]) {
        alert.title = trimSpaces(reason);
      } else if (title && title[0]) {
        alert.title = trimSpaces(title);
      } else {
        alert.title = (cfg.lang == Language::EN) ? "Disruption" : "Störung";
      }
      alert.text = desc ? collapseSpaces(desc) : "";
      model.alerts.push_back(std::move(alert));
    }
  }

  model.ok = true;
  return model;
}

}  // namespace core
