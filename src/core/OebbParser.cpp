#include "core/OebbParser.h"

#include <ArduinoJson.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/PsramAlloc.h"

namespace core {

namespace {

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

// Day of week: 0 = Sunday, 1 = Monday, ..., 6 = Saturday
int weekdayFromDays(int64_t daysSinceEpoch) {
  // 1970-01-01 was Thursday (4)
  int64_t w = (daysSinceEpoch + 4) % 7;
  return static_cast<int>(w < 0 ? w + 7 : w);
}

int lastSundayOfMonth(int year, unsigned month) {
  static const int DAYS[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int lastDay = DAYS[month - 1];
  int64_t d = daysFromCivil(year, month, static_cast<unsigned>(lastDay));
  int wd = weekdayFromDays(d);  // 0 = Sunday
  return lastDay - wd;
}

// EU DST rule for Europe/Vienna:
// CEST (+02:00) from last Sunday of March 01:00 UTC until last Sunday of October 01:00 UTC.
bool isViennaDstAtUtc(int64_t utcEpochSec, int year) {
  int marSun = lastSundayOfMonth(year, 3);
  int octSun = lastSundayOfMonth(year, 10);
  int64_t dstStartUtc = daysFromCivil(year, 3, static_cast<unsigned>(marSun)) * 86400LL + 3600LL;
  int64_t dstEndUtc = daysFromCivil(year, 10, static_cast<unsigned>(octSun)) * 86400LL + 3600LL;
  return utcEpochSec >= dstStartUtc && utcEpochSec < dstEndUtc;
}

void appendUtf8(std::string& out, uint32_t cp) {
  if (cp == 0 || cp > 0x10FFFF) return;
  // Map Central European Latin-Extended-A glyphs (not present in Latin-1 bitmap fonts)
  // to clean readable equivalents so destinations like Břeclav or Győr never show '?'.
  switch (cp) {
    case 0x0104: cp = 'A'; break;  // Ą
    case 0x0105: cp = 'a'; break;  // ą
    case 0x0106: case 0x010C: cp = 'C'; break;  // Ć Č
    case 0x0107: case 0x010D: cp = 'c'; break;  // ć č
    case 0x010E: cp = 'D'; break;  // Ď
    case 0x010F: cp = 'd'; break;  // ď
    case 0x0118: case 0x011A: cp = 'E'; break;  // Ę Ě
    case 0x0119: case 0x011B: cp = 'e'; break;  // ę ě
    case 0x0141: cp = 'L'; break;  // Ł
    case 0x0142: cp = 'l'; break;  // ł
    case 0x0143: case 0x0147: cp = 'N'; break;  // Ń Ň
    case 0x0144: case 0x0148: cp = 'n'; break;  // ń ň
    case 0x0150: cp = 0xD6; break;  // Ő -> Ö
    case 0x0151: cp = 0xF6; break;  // ő -> ö
    case 0x0158: cp = 'R'; break;  // Ř
    case 0x0159: cp = 'r'; break;  // ř
    case 0x015A: case 0x0160: cp = 'S'; break;  // Ś Š
    case 0x015B: case 0x0161: cp = 's'; break;  // ś š
    case 0x0164: cp = 'T'; break;  // Ť
    case 0x0165: cp = 't'; break;  // ť
    case 0x016E: cp = 'U'; break;  // Ů
    case 0x016F: cp = 'u'; break;  // ů
    case 0x0170: cp = 0xDC; break;  // Ű -> Ü
    case 0x0171: cp = 0xFC; break;  // ű -> ü
    case 0x0179: case 0x017B: case 0x017D: cp = 'Z'; break;  // Ź Ż Ž
    case 0x017A: case 0x017C: case 0x017E: cp = 'z'; break;  // ź ż ž
    default: break;
  }
  if (cp < 0x80) {
    out.push_back(static_cast<char>(cp));
  } else if (cp < 0x800) {
    out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else if (cp < 0x10000) {
    out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  } else {
    out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
    out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
  }
}

std::string trimAndCollapse(const std::string& s) {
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

bool containsCaseInsensitive(const char* haystack, const char* needle) {
  if (!haystack || !needle || !needle[0]) return false;
  size_t nlen = std::strlen(needle);
  for (const char* p = haystack; *p; ++p) {
    size_t i = 0;
    while (i < nlen && p[i] &&
           std::tolower(static_cast<unsigned char>(p[i])) ==
               std::tolower(static_cast<unsigned char>(needle[i]))) {
      ++i;
    }
    if (i == nlen) return true;
  }
  return false;
}

bool equalsCaseInsensitive(const char* a, const char* b) {
  if (!a || !b) return false;
  while (*a && *b) {
    if (std::tolower(static_cast<unsigned char>(*a)) !=
        std::tolower(static_cast<unsigned char>(*b))) {
      return false;
    }
    ++a;
    ++b;
  }
  return *a == '\0' && *b == '\0';
}

}  // namespace

std::string OebbParser::buildBoardUrl(const SelectedLine& sel, int maxJourneys) {
  if (sel.provider != Provider::Oebb || sel.rbl == 0) return "";
  const char* mask = (sel.productsMask[0] != '\0') ? sel.productsMask : "0000110000000";
  if (maxJourneys < 1) maxJourneys = 1;
  if (maxJourneys > 40) maxJourneys = 40;

  std::string url =
      "https://fahrplan.oebb.at/bin/stboard.exe/dn"
      "?L=vs_scotty.vs_liveticker&tickerID=dep&start=yes&eqstops=no&evaId=";
  url += std::to_string(sel.rbl);
  if (sel.dirEva > 0) {
    url += "&dirInput=" + std::to_string(sel.dirEva);
  }
  url += "&maxJourneys=" + std::to_string(maxJourneys);
  url += "&additionalTime=0&productsFilter=";
  url += mask;
  url += "&boardType=dep&outputMode=tickerDataOnly";
  return url;
}

std::string OebbParser::decodeHtmlEntities(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  for (size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] == '&') {
      size_t semi = raw.find(';', i + 1);
      if (semi != std::string::npos && semi - i <= 10) {
        std::string ent = raw.substr(i + 1, semi - i - 1);
        if (!ent.empty() && ent[0] == '#') {
          uint32_t cp = 0;
          bool ok = false;
          if (ent.size() >= 2 && (ent[1] == 'x' || ent[1] == 'X')) {
            char* endp = nullptr;
            unsigned long v = std::strtoul(ent.c_str() + 2, &endp, 16);
            ok = (endp && *endp == '\0' && ent.size() > 2 && v <= 0x10FFFF);
            cp = static_cast<uint32_t>(v);
          } else if (ent.size() >= 2) {
            char* endp = nullptr;
            unsigned long v = std::strtoul(ent.c_str() + 1, &endp, 10);
            ok = (endp && *endp == '\0' && v <= 0x10FFFF);
            cp = static_cast<uint32_t>(v);
          }
          if (ok && cp > 0) {
            appendUtf8(out, cp);
            i = semi;
            continue;
          }
        } else {
          uint32_t cp = 0;
          if (ent == "amp") cp = '&';
          else if (ent == "lt") cp = '<';
          else if (ent == "gt") cp = '>';
          else if (ent == "quot") cp = '"';
          else if (ent == "apos") cp = '\'';
          else if (ent == "nbsp") cp = ' ';
          else if (ent == "auml") cp = 0xE4;
          else if (ent == "ouml") cp = 0xF6;
          else if (ent == "uuml") cp = 0xFC;
          else if (ent == "Auml") cp = 0xC4;
          else if (ent == "Ouml") cp = 0xD6;
          else if (ent == "Uuml") cp = 0xDC;
          else if (ent == "szlig") cp = 0xDF;
          if (cp > 0) {
            appendUtf8(out, cp);
            i = semi;
            continue;
          }
        }
      }
    }
    out.push_back(raw[i]);
  }
  return out;
}

std::string OebbParser::normalizeTrainLine(const std::string& raw) {
  std::string s = trimAndCollapse(decodeHtmlEntities(raw));
  if (s.empty()) return s;

  // Strip "Bus " prefix (e.g. "Bus CAT" -> "CAT")
  if (s.rfind("Bus ", 0) == 0 && s.size() > 4) {
    s = s.substr(4);
  }

  // Compact space between letter prefix and digits for compact E-Ink rendering
  // ("S 1" -> "S1", "S 45" -> "S45", "REX 1" -> "REX1", "CJX 9" -> "CJX9", "R 81" -> "R81",
  //  "RJ 658" -> "RJ 658" kept or compacted for short <= 6 chars)
  size_t sp = s.find(' ');
  if (sp != std::string::npos && sp + 1 < s.size()) {
    bool leftAlpha = true;
    for (size_t i = 0; i < sp; ++i) {
      if (!std::isalpha(static_cast<unsigned char>(s[i]))) {
        leftAlpha = false;
        break;
      }
    }
    bool rightDigit = std::isdigit(static_cast<unsigned char>(s[sp + 1])) != 0;
    if (leftAlpha && rightDigit && (s.size() - 1) <= 6) {
      s.erase(sp, 1);
    }
  }
  return s;
}

std::string stripHtmlTags(const std::string& raw) {
  std::string out;
  out.reserve(raw.size());
  bool inTag = false;
  for (char c : raw) {
    if (c == '<') {
      inTag = true;
    } else if (c == '>') {
      if (inTag) {
        inTag = false;
        out.push_back(' ');
      }
    } else if (!inTag) {
      out.push_back(c);
    }
  }
  return out;
}

std::string OebbParser::cleanDestination(const std::string& raw) {
  std::string s = trimAndCollapse(decodeHtmlEntities(stripHtmlTags(raw)));
  if (s.empty()) return s;

  // Tidy Austrian standard abbreviations missing a space
  auto replacePrefix = [&](const char* from, const char* to) {
    size_t flen = std::strlen(from);
    if (s.rfind(from, 0) == 0) {
      s.replace(0, flen, to);
    }
  };
  replacePrefix("Wr.Neustadt", "Wr. Neustadt");
  replacePrefix("St.Pölten", "St. Pölten");

  // Strip redundant trailing " Bahnhof" / " Bahnhst" if a longer name still remains
  auto stripSuffix = [&](const char* suf) {
    size_t slen = std::strlen(suf);
    if (s.size() > slen + 2 && s.compare(s.size() - slen, slen, suf) == 0) {
      s.resize(s.size() - slen);
      s = trimAndCollapse(s);
    }
  };
  stripSuffix(" Bahnhst");
  stripSuffix(" Bahnhof");
  return s;
}

bool OebbParser::parseViennaDateTime(const char* dateStr, const char* timeStr,
                                     int64_t refEpochSec, int64_t& outEpochSec, char outHHMM[8]) {
  if (!dateStr || !timeStr) return false;
  int day = 0, mon = 0, year = 0;
  int consumedD = 0;
  if (std::sscanf(dateStr, "%2d.%2d.%4d%n", &day, &mon, &year, &consumedD) != 3 ||
      consumedD < 8) {
    return false;
  }
  if (year < 100) year += 2000;
  if (!isValidCivilDate(year, mon, day)) return false;

  int hour = 0, min = 0;
  int consumedT = 0;
  if (std::sscanf(timeStr, "%2d:%2d%n", &hour, &min, &consumedT) != 2 || consumedT < 4) {
    return false;
  }
  if (hour < 0 || hour > 23 || min < 0 || min > 59) return false;

  int64_t localSec = daysFromCivil(year, static_cast<unsigned>(mon), static_cast<unsigned>(day)) * 86400LL +
                     hour * 3600LL + min * 60LL;

  // Test both CET (+3600) and CEST (+7200) candidates against EU DST boundary
  int64_t candCest = localSec - 7200LL;
  int64_t candCet = localSec - 3600LL;
  bool cestValid = isViennaDstAtUtc(candCest, year);
  bool cetValid = !isViennaDstAtUtc(candCet, year);

  if (cestValid && !cetValid) {
    outEpochSec = candCest;
  } else if (cetValid && !cestValid) {
    outEpochSec = candCet;
  } else if (cestValid && cetValid) {
    // Ambiguous 02:xx hour during autumn fallback: choose candidate nearest/after refEpochSec
    if (refEpochSec > 0) {
      int64_t dCest = candCest - refEpochSec;
      int64_t dCet = candCet - refEpochSec;
      if (dCest >= -60 && dCest < dCet) {
        outEpochSec = candCest;
      } else {
        outEpochSec = candCet;
      }
    } else {
      outEpochSec = candCet;
    }
  } else {
    // Spring-forward nonexistent 02:xx hour: shift to CET interpretation
    outEpochSec = candCet;
  }

  std::snprintf(outHHMM, 8, "%02d:%02d", hour, min);
  return true;
}

bool OebbParser::parseHttpDate(const char* httpDate, int64_t& outEpochSec) {
  if (!httpDate || !httpDate[0]) return false;
  // Example: "Tue, 08 Dec 2026 14:24:10 GMT"
  const char* comma = std::strchr(httpDate, ',');
  const char* p = comma ? (comma + 1) : httpDate;
  while (*p == ' ') ++p;

  int day = 0, year = 0, hour = 0, min = 0, sec = 0;
  char monStr[4] = {0};
  if (std::sscanf(p, "%2d %3s %4d %2d:%2d:%2d", &day, monStr, &year, &hour, &min, &sec) != 6) {
    return false;
  }
  static const char* const MONTHS[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
  int mon = 0;
  for (int i = 0; i < 12; ++i) {
    if (equalsCaseInsensitive(monStr, MONTHS[i])) {
      mon = i + 1;
      break;
    }
  }
  if (mon == 0 || !isValidCivilDate(year, mon, day) ||
      hour < 0 || hour > 23 || min < 0 || min > 59 || sec < 0 || sec > 59) {
    return false;
  }
  outEpochSec = daysFromCivil(year, static_cast<unsigned>(mon), static_cast<unsigned>(day)) * 86400LL +
                hour * 3600LL + min * 60LL + sec;
  return true;
}

void OebbParser::formatViennaHHMM(int64_t utcEpochSec, char outHHMM[8]) {
  if (utcEpochSec <= 0) {
    std::strcpy(outHHMM, "--:--");
    return;
  }
  // Approximate year from UTC days to evaluate EU DST window accurately
  int64_t approxYear = 1970 + (utcEpochSec / 31556952LL);
  int year = static_cast<int>(approxYear);
  // Refine year around Dec 31 / Jan 1 boundary
  while (daysFromCivil(year + 1, 1, 1) * 86400LL <= utcEpochSec) ++year;
  while (daysFromCivil(year, 1, 1) * 86400LL > utcEpochSec) --year;

  int64_t offsetSec = isViennaDstAtUtc(utcEpochSec, year) ? 7200LL : 3600LL;
  int64_t localSec = utcEpochSec + offsetSec;
  int64_t secOfDay = localSec % 86400LL;
  if (secOfDay < 0) secOfDay += 86400LL;
  int h = static_cast<int>(secOfDay / 3600LL);
  int m = static_cast<int>((secOfDay % 3600LL) / 60LL);
  std::snprintf(outHHMM, 8, "%02d:%02d", h, m);
}

bool OebbParser::parseBoard(const char* body, size_t len, const SelectedLine& sel,
                            const AppConfig& cfg, int64_t nowEpochSec,
                            DepartureRow& outRow, bool& outAnyPlanned) {
  outRow = DepartureRow{};
  outRow.provider = Provider::Oebb;
  outRow.rbl = sel.rbl;
  outRow.dirEva = sel.dirEva;
  outRow.line = sel.line[0] ? sel.line : "S";
  outRow.stopName = sel.stopName;
  outRow.towards = sel.terminus;
  outAnyPlanned = false;

  if (!body || len == 0) return false;

  // Strip JS wrapper `journeysObj = { ... }`
  const char* jsonStart = static_cast<const char*>(std::memchr(body, '{', len));
  if (!jsonStart) return false;
  const char* jsonEnd = body + len;
  while (jsonEnd > jsonStart && *(jsonEnd - 1) != '}') --jsonEnd;
  if (jsonEnd <= jsonStart) return false;
  size_t jsonLen = static_cast<size_t>(jsonEnd - jsonStart);

  static PsramJsonAllocator psAlloc;

  JsonDocument filter(&psAlloc);
  filter["stationName"] = true;
  filter["stationEvaId"] = true;
  filter["rtInfo"] = true;
  auto fJ = filter["journey"][0];
  fJ["ti"] = true;
  fJ["da"] = true;
  fJ["pr"] = true;
  fJ["st"] = true;
  fJ["tr"] = true;
  fJ["trChg"] = true;
  fJ["rt"] = true;

  JsonDocument doc(&psAlloc);
  DeserializationError err = deserializeJson(
      doc, jsonStart, jsonLen, DeserializationOption::Filter(filter),
      DeserializationOption::NestingLimit(12));
  if (err) {
    return false;
  }

  // Verify this actually looks like an ÖBB stationBoard response (stationEvaId present)
  if (doc["stationEvaId"].isNull()) {
    return false;
  }

  if (outRow.stopName.empty()) {
    const char* sname = doc["stationName"].as<const char*>();
    if (sname && sname[0]) {
      outRow.stopName = cleanDestination(sname);
    }
  }

  const bool boardHasRt = doc["rtInfo"].as<bool>();
  const size_t maxDeps = cfg.lowPowerMode ? 5 : 3;
  const int minMinutes = static_cast<int>(cfg.walkMinutes);

  JsonArray journeys = doc["journey"].as<JsonArray>();
  if (!journeys.isNull()) {
    for (JsonObject j : journeys) {
      const char* planTime = j["ti"].as<const char*>();
      const char* planDate = j["da"].as<const char*>();
      if (!planTime || !planDate) continue;

      int64_t planEpoch = 0;
      char planHHMM[8] = {0};
      if (!parseViennaDateTime(planDate, planTime, nowEpochSec, planEpoch, planHHMM)) {
        continue;
      }

      int64_t effEpoch = planEpoch;
      char effHHMM[8] = {0};
      std::strncpy(effHHMM, planHHMM, sizeof(effHHMM));
      // In HAFAS stboard.exe tickerDataOnly, board-level `rtInfo: true` indicates live ARIS/RT feed
      // is active; punctual journeys carry `"rt": false` while delayed/cancelled journeys carry an object.
      bool isRealtime = boardHasRt;
      int delayMin = 0;
      bool cancelled = false;

      JsonVariant rtVar = j["rt"];
      if (rtVar.is<JsonObject>()) {
        JsonObject rtObj = rtVar.as<JsonObject>();
        isRealtime = true;

        const char* statusStr = rtObj["status"].as<const char*>();
        if (statusStr && statusStr[0]) {
          // "Ausfall" / "Cancelled" marks a cancelled train (note: "Teilausfall" is partial route)
          if (equalsCaseInsensitive(statusStr, "Ausfall") ||
              equalsCaseInsensitive(statusStr, "Cancelled") ||
              containsCaseInsensitive(statusStr, "Fällt aus")) {
            cancelled = true;
          }
        }

        const char* dlmStr = rtObj["dlm"].as<const char*>();
        if (dlmStr && dlmStr[0]) {
          delayMin = std::atoi(dlmStr);
        } else if (rtObj["dlm"].is<int>()) {
          delayMin = rtObj["dlm"].as<int>();
        }
        if (delayMin < 0) delayMin = 0;

        const char* rtTime = rtObj["dlt"].as<const char*>();
        const char* rtDate = rtObj["dld"].as<const char*>();
        if (rtTime && rtTime[0]) {
          const bool hasRtDate = (rtDate && rtDate[0] != '\0');
          const char* useDate = hasRtDate ? rtDate : planDate;
          int64_t rtEpoch = 0;
          char rtHHMM[8] = {0};
          if (parseViennaDateTime(useDate, rtTime, nowEpochSec, rtEpoch, rtHHMM)) {
            // If dld was omitted and the delayed time crossed midnight (e.g. 23:55 -> 00:05),
            // roll forward by one day so the train is not dropped as already departed.
            if (!hasRtDate && rtEpoch < planEpoch - 43200LL) {
              rtEpoch += 86400LL;
            }
            effEpoch = rtEpoch;
            std::strncpy(effHHMM, rtHHMM, sizeof(effHHMM));
            if (delayMin == 0 && rtEpoch > planEpoch) {
              delayMin = static_cast<int>((rtEpoch - planEpoch) / 60);
            }
          }
        } else if (delayMin > 0) {
          effEpoch = planEpoch + static_cast<int64_t>(delayMin) * 60;
          int planH = 0, planM = 0;
          if (std::sscanf(planHHMM, "%2d:%2d", &planH, &planM) == 2) {
            int totalM = (planH * 60 + planM + delayMin) % 1440;
            std::snprintf(effHHMM, sizeof(effHHMM), "%02d:%02d", totalM / 60, totalM % 60);
          }
        }
      }

      int mins = -1;
      if (nowEpochSec > 0) {
        int64_t diff = effEpoch - nowEpochSec;
        if (diff < -59) continue;  // Already departed > 1 min ago
        mins = (diff <= 0) ? 0 : static_cast<int>(diff / 60);
        if (mins < minMinutes) continue;
      }

      DepartureItem item;
      item.minutes = mins;
      std::strncpy(item.timeStr, effHHMM, sizeof(item.timeStr) - 1);
      item.timeStr[sizeof(item.timeStr) - 1] = '\0';
      std::strncpy(item.plannedTimeStr, planHHMM, sizeof(item.plannedTimeStr) - 1);
      item.plannedTimeStr[sizeof(item.plannedTimeStr) - 1] = '\0';
      item.realtime = isRealtime;
      item.epochSec = effEpoch;
      item.delayMinutes = delayMin;
      item.cancelled = cancelled;

      const char* pr = j["pr"].as<const char*>();
      if (pr && pr[0]) {
        item.trainLine = normalizeTrainLine(pr);
      }
      const char* st = j["st"].as<const char*>();
      if (st && st[0]) {
        item.shortTowards = cleanDestination(st);
      }
      const char* tr = j["tr"].as<const char*>();
      if (tr && tr[0]) {
        item.platform = trimAndCollapse(decodeHtmlEntities(tr));
      }
      item.platformChanged = j["trChg"].as<bool>();

      outRow.departures.push_back(std::move(item));
    }
  }

  std::sort(outRow.departures.begin(), outRow.departures.end(),
            [](const DepartureItem& a, const DepartureItem& b) { return a.epochSec < b.epochSec; });
  if (outRow.departures.size() > maxDeps) {
    outRow.departures.resize(maxDeps);
  }
  for (const auto& d : outRow.departures) {
    if (!d.realtime) outAnyPlanned = true;
  }
  return true;
}

}  // namespace core
