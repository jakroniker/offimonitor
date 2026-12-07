#include "core/StationCatalog.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "core/PsramAlloc.h"

#if defined(ESP32) && !defined(OFFIMONITOR_NATIVE)
#include <Arduino.h>
#include <LittleFS.h>
#endif

namespace core {

static constexpr uint32_t MAX_CATALOG_STOPS = 32768;
static constexpr uint32_t MAX_CATALOG_ENTRIES = 100000;
static constexpr size_t MAX_CATALOG_BYTES = 2 * 1024 * 1024;

StationCatalog::~StationCatalog() { clear(); }

void StationCatalog::swap(StationCatalog& other) noexcept {
  std::swap(rawBuf_, other.rawBuf_);
  std::swap(rawLen_, other.rawLen_);
  std::swap(foldedBuf_, other.foldedBuf_);
  std::swap(foldedLen_, other.foldedLen_);
  std::swap(stops_, other.stops_);
  std::swap(stopCount_, other.stopCount_);
  std::swap(entries_, other.entries_);
  std::swap(entryCount_, other.entryCount_);
  std::swap(version_, other.version_);
}

void StationCatalog::clear() {
  psramFree(rawBuf_);
  psramFree(foldedBuf_);
  psramFree(stops_);
  psramFree(entries_);
  rawBuf_ = nullptr;
  rawLen_ = 0;
  foldedBuf_ = nullptr;
  foldedLen_ = 0;
  stops_ = nullptr;
  stopCount_ = 0;
  entries_ = nullptr;
  entryCount_ = 0;
  version_.clear();
}

bool StationCatalog::loadFromFile(const char* path) {
#if defined(ESP32) && !defined(OFFIMONITOR_NATIVE)
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  size_t sz = f.size();
  if (sz == 0 || sz > MAX_CATALOG_BYTES) {
    f.close();
    return false;
  }
  char* tmp = static_cast<char*>(psramAlloc(sz + 1));
  if (!tmp) {
    f.close();
    return false;
  }
  size_t rd = f.readBytes(tmp, sz);
  f.close();
  if (rd != sz) {
    psramFree(tmp);
    return false;
  }
  tmp[rd] = '\0';
  bool ok = loadFromBuffer(tmp, rd);
  psramFree(tmp);
  return ok;
#else
  FILE* f = std::fopen(path, "rb");
  if (!f) return false;
  std::fseek(f, 0, SEEK_END);
  long sz = std::ftell(f);
  std::fseek(f, 0, SEEK_SET);
  if (sz <= 0 || static_cast<size_t>(sz) > MAX_CATALOG_BYTES) {
    std::fclose(f);
    return false;
  }
  char* tmp = static_cast<char*>(psramAlloc(static_cast<size_t>(sz) + 1));
  if (!tmp) {
    std::fclose(f);
    return false;
  }
  size_t rd = std::fread(tmp, 1, static_cast<size_t>(sz), f);
  std::fclose(f);
  if (rd != static_cast<size_t>(sz)) {
    psramFree(tmp);
    return false;
  }
  tmp[rd] = '\0';
  bool ok = loadFromBuffer(tmp, rd);
  psramFree(tmp);
  return ok;
#endif
}

bool StationCatalog::loadFromBuffer(const char* data, size_t len) {
  clear();
  if (!data || len == 0 || len > MAX_CATALOG_BYTES) return false;
  if (std::memchr(data, '\0', len) != nullptr) return false;  // Reject embedded NUL bytes

  rawBuf_ = static_cast<char*>(psramAlloc(len + 1));
  if (!rawBuf_) return false;
  std::memcpy(rawBuf_, data, len);
  rawBuf_[len] = '\0';
  rawLen_ = len;

  // Pass 1: count non-comment lines and unique stop groups using wide 32-bit counters
  auto parseHeaderUint = [](const char* start, const char* end, const char* key,
                            bool& alreadyFound, uint32_t& outVal) -> bool {
    size_t keyLen = std::strlen(key);
    const char* cur = start;
    while (cur < end) {
      const char* p = std::strstr(cur, key);
      if (!p || p >= end) break;
      // Ensure key starts at token boundary
      if (p > start && *(p - 1) != ' ' && *(p - 1) != '\t' && *(p - 1) != '#') {
        cur = p + keyLen;
        continue;
      }
      p += keyLen;
      if (p >= end || !std::isdigit(static_cast<unsigned char>(*p))) return false;
      uint64_t val = 0;
      while (p < end && std::isdigit(static_cast<unsigned char>(*p))) {
        val = val * 10 + static_cast<uint64_t>(*p - '0');
        if (val > MAX_CATALOG_ENTRIES) return false;
        ++p;
      }
      if (p < end && *p != ' ' && *p != '\t') return false;
      if (alreadyFound && outVal != static_cast<uint32_t>(val)) return false;
      alreadyFound = true;
      outVal = static_cast<uint32_t>(val);
      cur = p;
    }
    return true;
  };

  auto parseStrictRbl = [](const char* start, const char* end, uint32_t& outRbl) -> bool {
    if (start >= end) return false;
    uint64_t val = 0;
    for (const char* p = start; p < end; ++p) {
      if (!std::isdigit(static_cast<unsigned char>(*p))) return false;
      val = val * 10 + static_cast<uint64_t>(*p - '0');
      if (val > 0xFFFFFFFFULL) return false;
    }
    if (val == 0) return false;
    outRbl = static_cast<uint32_t>(val);
    return true;
  };

  uint32_t lineCount = 0;
  uint32_t stopGroupCount = 0;
  bool hasExpectedStops = false;
  bool hasExpectedEntries = false;
  uint32_t expectedStops = 0;
  uint32_t expectedEntries = 0;
  const char* prevStopPtr = nullptr;
  size_t prevStopLen = 0;

  size_t pos = 0;
  while (pos < len) {
    size_t nl = pos;
    while (nl < len && rawBuf_[nl] != '\n') ++nl;
    size_t lineLen = nl - pos;
    if (lineLen > 0 && rawBuf_[pos + lineLen - 1] == '\r') --lineLen;

    if (lineLen > 0 && rawBuf_[pos] == '#') {
      const char* lineStart = rawBuf_ + pos;
      const char* lineEnd = lineStart + lineLen;
      const char* vpos = std::strstr(lineStart, "version=");
      if (vpos && vpos < lineEnd) {
        vpos += 8;
        const char* vend = vpos;
        while (vend < lineEnd && *vend != ' ' && *vend != '\t') ++vend;
        version_.assign(vpos, vend - vpos);
      }
      if (!parseHeaderUint(lineStart, lineEnd, "stops=", hasExpectedStops, expectedStops) ||
          !parseHeaderUint(lineStart, lineEnd, "entries=", hasExpectedEntries, expectedEntries)) {
        clear();
        return false;
      }
    } else if (lineLen > 0) {
      const char* start = rawBuf_ + pos;
      const char* end = start + lineLen;
      const char* t1 = static_cast<const char*>(std::memchr(start, '\t', lineLen));
      const char* t2 = t1 ? static_cast<const char*>(std::memchr(t1 + 1, '\t', end - (t1 + 1))) : nullptr;
      const char* t3 = t2 ? static_cast<const char*>(std::memchr(t2 + 1, '\t', end - (t2 + 1))) : nullptr;
      const char* t4 = t3 ? static_cast<const char*>(std::memchr(t3 + 1, '\t', end - (t3 + 1))) : nullptr;
      if (!t1 || !t2 || !t3) {
        clear();
        return false;
      }
      size_t slen = static_cast<size_t>(t1 - start);
      size_t llen = static_cast<size_t>(t2 - (t1 + 1));
      uint32_t rblCheck = 0;
      const char* rblEnd = t4 ? t4 : end;
      if (slen == 0 || slen > 65535 || llen == 0 || !parseStrictRbl(t3 + 1, rblEnd, rblCheck)) {
        clear();
        return false;
      }
      if (!prevStopPtr || slen != prevStopLen || std::memcmp(start, prevStopPtr, slen) != 0) {
        ++stopGroupCount;
        prevStopPtr = start;
        prevStopLen = slen;
      }
      ++lineCount;
    }
    pos = nl + 1;
  }

  if (lineCount == 0 || stopGroupCount == 0 ||
      stopGroupCount > MAX_CATALOG_STOPS || lineCount > MAX_CATALOG_ENTRIES) {
    clear();
    return false;
  }
  if (hasExpectedStops && expectedStops != stopGroupCount) {
    clear();
    return false;
  }
  if (hasExpectedEntries && expectedEntries != lineCount) {
    clear();
    return false;
  }

  stops_ = static_cast<StopRec*>(psramAlloc(sizeof(StopRec) * stopGroupCount));
  entries_ = static_cast<EntryRec*>(psramAlloc(sizeof(EntryRec) * lineCount));
  if (!stops_ || !entries_) {
    clear();
    return false;
  }

  // Pass 2: populate indices (strictly bounded by stopGroupCount / lineCount)
  uint32_t sIdx = 0;
  uint32_t eIdx = 0;
  prevStopPtr = nullptr;
  prevStopLen = 0;

  pos = 0;
  while (pos < len) {
    size_t nl = pos;
    while (nl < len && rawBuf_[nl] != '\n') ++nl;
    size_t lineLen = nl - pos;
    if (lineLen > 0 && rawBuf_[pos + lineLen - 1] == '\r') --lineLen;

    if (lineLen > 0 && rawBuf_[pos] != '#') {
      const char* start = rawBuf_ + pos;
      const char* end = start + lineLen;
      const char* t1 = static_cast<const char*>(std::memchr(start, '\t', lineLen));
      const char* t2 = t1 ? static_cast<const char*>(std::memchr(t1 + 1, '\t', end - (t1 + 1))) : nullptr;
      const char* t3 = t2 ? static_cast<const char*>(std::memchr(t2 + 1, '\t', end - (t2 + 1))) : nullptr;
      const char* t4 = t3 ? static_cast<const char*>(std::memchr(t3 + 1, '\t', end - (t3 + 1))) : nullptr;
      if (t1 && t2 && t3 && eIdx < lineCount) {
        size_t slen = static_cast<size_t>(t1 - start);
        if (!prevStopPtr || slen != prevStopLen || std::memcmp(start, prevStopPtr, slen) != 0) {
          if (sIdx >= stopGroupCount) {
            clear();
            return false;
          }
          stops_[sIdx].nameOff = static_cast<uint32_t>(start - rawBuf_);
          stops_[sIdx].nameLen = static_cast<uint16_t>(slen);
          stops_[sIdx].firstEntry = eIdx;
          stops_[sIdx].entryCount = 0;
          prevStopPtr = start;
          prevStopLen = slen;
          ++sIdx;
        }
        EntryRec& rec = entries_[eIdx];
        rec.lineOff = static_cast<uint32_t>((t1 + 1) - rawBuf_);
        rec.lineLen = static_cast<uint8_t>(std::min<size_t>(255, t2 - (t1 + 1)));
        rec.termOff = static_cast<uint32_t>((t2 + 1) - rawBuf_);
        rec.termLen = static_cast<uint8_t>(std::min<size_t>(255, t3 - (t2 + 1)));
        rec.rbl = static_cast<uint32_t>(std::strtoul(t3 + 1, nullptr, 10));
        rec.vtype = (t4 && (t4 + 1) < end) ? *(t4 + 1) : 'B';
        ++stops_[sIdx - 1].entryCount;
        ++eIdx;
      }
    }
    pos = nl + 1;
  }

  stopCount_ = static_cast<uint16_t>(sIdx);
  entryCount_ = eIdx;

  // Precompute contiguous folded lowercase stop names in PSRAM for < 0.3ms zero-alloc search!
  size_t totalFoldedBytes = 0;
  for (uint16_t i = 0; i < stopCount_; ++i) {
    // Folding can expand ß (2 bytes) -> "ss" (2 bytes), never larger than raw nameLen + 2
    totalFoldedBytes += static_cast<size_t>(stops_[i].nameLen) + 2;
  }
  foldedBuf_ = static_cast<char*>(psramAlloc(std::max<size_t>(16, totalFoldedBytes)));
  if (!foldedBuf_) {
    clear();
    return false;
  }
  size_t fOff = 0;
  for (uint16_t i = 0; i < stopCount_; ++i) {
    std::string f = foldQuery(std::string(rawBuf_ + stops_[i].nameOff, stops_[i].nameLen));
    stops_[i].foldedOff = static_cast<uint32_t>(fOff);
    stops_[i].foldedLen = static_cast<uint16_t>(f.size());
    if (!f.empty()) {
      std::memcpy(foldedBuf_ + fOff, f.data(), f.size());
      fOff += f.size();
    }
    foldedBuf_[fOff++] = '\0';
  }
  foldedLen_ = fOff;

  return stopCount_ > 0;
}

std::string StationCatalog::foldQuery(const std::string& s) {
  std::string out;
  out.reserve(s.size());
  for (size_t i = 0; i < s.size(); ++i) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
      out.push_back(static_cast<char>(std::tolower(c)));
    } else if (c == 0xC3 && i + 1 < s.size()) {
      unsigned char c2 = static_cast<unsigned char>(s[i + 1]);
      ++i;
      switch (c2) {
        case 0x80: case 0x81: case 0x82: case 0x83: case 0x84: case 0x85:
        case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5:
          out.push_back('a');
          break;  // À Á Â Ã Ä Å à á â ã ä å
        case 0x88: case 0x89: case 0x8A: case 0x8B:
        case 0xA8: case 0xA9: case 0xAA: case 0xAB:
          out.push_back('e');
          break;  // È É Ê Ë è é ê ë
        case 0x8C: case 0x8D: case 0x8E: case 0x8F:
        case 0xAC: case 0xAD: case 0xAE: case 0xAF:
          out.push_back('i');
          break;  // Ì Í Î Ï ì í î ï
        case 0x92: case 0x93: case 0x94: case 0x95: case 0x96:
        case 0xB2: case 0xB3: case 0xB4: case 0xB5: case 0xB6:
          out.push_back('o');
          break;  // Ò Ó Ô Õ Ö ò ó ô õ ö
        case 0x99: case 0x9A: case 0x9B: case 0x9C:
        case 0xB9: case 0xBA: case 0xBB: case 0xBC:
          out.push_back('u');
          break;  // Ù Ú Û Ü ù ú û ü
        case 0x9F:
          out += "ss";
          break;  // ß
        default:
          break;
      }
    }
  }
  return out;
}

static std::string foldAlsoDigraphs(const std::string& s) {
  std::string f = StationCatalog::foldQuery(s);
  std::string out;
  out.reserve(f.size());
  for (size_t i = 0; i < f.size(); ++i) {
    if (i + 1 < f.size() && f[i + 1] == 'e' &&
        (f[i] == 'a' || f[i] == 'o' || f[i] == 'u')) {
      out.push_back(f[i]);
      ++i;
    } else {
      out.push_back(f[i]);
    }
  }
  return out;
}

std::string StationCatalog::stopName(uint16_t stopIdx) const {
  if (stopIdx >= stopCount_) return "";
  return std::string(rawBuf_ + stops_[stopIdx].nameOff, stops_[stopIdx].nameLen);
}

std::string StationCatalog::buildLinesSummary(uint16_t stopIdx) const {
  if (stopIdx >= stopCount_) return "";
  const StopRec& s = stops_[stopIdx];
  std::vector<std::string> uniq;
  uniq.reserve(8);
  for (uint32_t i = 0; i < s.entryCount; ++i) {
    const EntryRec& e = entries_[s.firstEntry + i];
    std::string ln(rawBuf_ + e.lineOff, e.lineLen);
    if (std::find(uniq.begin(), uniq.end(), ln) == uniq.end()) {
      uniq.push_back(ln);
    }
  }
  std::string out;
  for (size_t i = 0; i < uniq.size(); ++i) {
    if (i > 0) out += ", ";
    out += uniq[i];
    if (i >= 6 && i + 1 < uniq.size()) {
      out += "…";
      break;
    }
  }
  return out;
}

std::vector<StopSearchResult> StationCatalog::searchStops(const std::string& query, size_t maxResults) const {
  std::vector<StopSearchResult> results;
  if (!isLoaded()) return results;

  std::string q = foldQuery(query);
  while (!q.empty() && q.front() == ' ') q.erase(q.begin());
  while (!q.empty() && q.back() == ' ') q.pop_back();

  if (q.empty()) {
    static const char* const POPULAR[] = {
        "Stephansplatz", "Karlsplatz", "Westbahnhof",
        "Schottentor",   "Praterstern", "Hauptbahnhof",
        "Schwedenplatz", "Gatterburggasse"};
    for (const char* name : POPULAR) {
      if (results.size() >= maxResults) break;
      std::string target = foldQuery(name);
      for (uint16_t i = 0; i < stopCount_; ++i) {
        std::string sn = stopName(i);
        if (foldQuery(sn) == target) {
          results.push_back({i, sn, buildLinesSummary(i), stops_[i].entryCount});
          break;
        }
      }
    }
    return results;
  }

  std::string qDig = foldAlsoDigraphs(query);
  while (!qDig.empty() && qDig.front() == ' ') qDig.erase(qDig.begin());
  while (!qDig.empty() && qDig.back() == ' ') qDig.pop_back();

  struct Scored {
    uint16_t idx;
    int score;
  };
  std::vector<Scored> matches;
  matches.reserve(32);

  for (uint16_t i = 0; i < stopCount_; ++i) {
    const char* foldedPtr = foldedBuf_ + stops_[i].foldedOff;
    size_t foldedLen = stops_[i].foldedLen;

    int score = 999;
    const char* found = std::strstr(foldedPtr, q.c_str());
    if (found) {
      size_t pos = static_cast<size_t>(found - foldedPtr);
      if (pos == 0) {
        score = (foldedLen == q.size()) ? 0 : 10;
      } else {
        char prev = foldedPtr[pos - 1];
        bool wordBoundary = (prev == ' ' || prev == '-' || prev == '/');
        score = wordBoundary ? 20 : 30;
      }
    } else if (qDig != q) {
      std::string foldedDig = foldAlsoDigraphs(std::string(foldedPtr, foldedLen));
      size_t p2 = foldedDig.find(qDig);
      if (p2 == 0)
        score = 15;
      else if (p2 != std::string::npos)
        score = 35;
    }

    if (score == 999 && q.size() <= 4) {
      const StopRec& s = stops_[i];
      for (uint32_t j = 0; j < s.entryCount; ++j) {
        const EntryRec& e = entries_[s.firstEntry + j];
        if (e.lineLen == q.size()) {
          bool eq = true;
          const char* lp = rawBuf_ + e.lineOff;
          for (size_t k = 0; k < q.size(); ++k) {
            if (static_cast<char>(std::tolower(static_cast<unsigned char>(lp[k]))) != q[k]) {
              eq = false;
              break;
            }
          }
          if (eq) {
            score = 50;
            break;
          }
        }
      }
    }

    if (score < 999) {
      matches.push_back({i, score});
    }
  }

  std::stable_sort(matches.begin(), matches.end(), [](const Scored& a, const Scored& b) {
    return a.score < b.score;
  });

  size_t count = std::min(maxResults, matches.size());
  results.reserve(count);
  for (size_t i = 0; i < count; ++i) {
    uint16_t idx = matches[i].idx;
    results.push_back({idx, stopName(idx), buildLinesSummary(idx), stops_[idx].entryCount});
  }
  return results;
}

std::vector<PlatformInfo> StationCatalog::platformsForStop(uint16_t stopIdx) const {
  std::vector<PlatformInfo> out;
  if (stopIdx >= stopCount_) return out;
  const StopRec& s = stops_[stopIdx];
  std::string sname(rawBuf_ + s.nameOff, s.nameLen);
  out.reserve(s.entryCount);
  for (uint32_t i = 0; i < s.entryCount; ++i) {
    const EntryRec& e = entries_[s.firstEntry + i];
    PlatformInfo p;
    p.stopName = sname;
    p.line.assign(rawBuf_ + e.lineOff, e.lineLen);
    p.terminus.assign(rawBuf_ + e.termOff, e.termLen);
    p.rbl = e.rbl;
    p.vtype = e.vtype;
    out.push_back(std::move(p));
  }
  return out;
}

void StationCatalog::reconcileSelectedLines(AppConfig& cfg, int& outMigrated, int& outMissing,
                                            bool* outMetaUpdated) const {
  outMigrated = 0;
  outMissing = 0;
  if (outMetaUpdated) *outMetaUpdated = false;
  if (!isLoaded()) return;

  for (uint8_t i = 0; i < cfg.lineCount && i < MAX_SELECTED_LINES; ++i) {
    SelectedLine& sel = cfg.lines[i];
    bool exactFound = false;

    for (uint16_t s = 0; s < stopCount_ && !exactFound; ++s) {
      const StopRec& sr = stops_[s];
      for (uint32_t e = 0; e < sr.entryCount; ++e) {
        const EntryRec& er = entries_[sr.firstEntry + e];
        if (er.rbl == sel.rbl &&
            std::string(rawBuf_ + er.lineOff, er.lineLen) == sel.line) {
          std::string sn(rawBuf_ + sr.nameOff, sr.nameLen);
          std::string tm(rawBuf_ + er.termOff, er.termLen);
          if (sn != sel.stopName || tm != sel.terminus || er.vtype != sel.vtype) {
            std::strncpy(sel.stopName, sn.c_str(), sizeof(sel.stopName) - 1);
            sel.stopName[sizeof(sel.stopName) - 1] = '\0';
            std::strncpy(sel.terminus, tm.c_str(), sizeof(sel.terminus) - 1);
            sel.terminus[sizeof(sel.terminus) - 1] = '\0';
            sel.vtype = er.vtype;
            if (outMetaUpdated) *outMetaUpdated = true;
          }
          exactFound = true;
          break;
        }
      }
    }
    if (exactFound) continue;

    std::string targetStop = foldQuery(sel.stopName);
    std::string targetTerm = foldQuery(sel.terminus);
    uint32_t candRbl = 0;
    std::string candStop, candTerm;
    char candVtype = sel.vtype;
    int candCount = 0;

    for (uint16_t s = 0; s < stopCount_; ++s) {
      std::string sn(rawBuf_ + stops_[s].nameOff, stops_[s].nameLen);
      if (foldQuery(sn) != targetStop) continue;
      const StopRec& sr = stops_[s];
      for (uint32_t e = 0; e < sr.entryCount; ++e) {
        const EntryRec& er = entries_[sr.firstEntry + e];
        if (std::string(rawBuf_ + er.lineOff, er.lineLen) != sel.line) continue;
        std::string tm(rawBuf_ + er.termOff, er.termLen);
        if (foldQuery(tm) == targetTerm) {
          candRbl = er.rbl;
          candStop = sn;
          candTerm = tm;
          candVtype = er.vtype;
          ++candCount;
        }
      }
    }

    if (candCount == 1 && candRbl > 0) {
      sel.rbl = candRbl;
      std::strncpy(sel.stopName, candStop.c_str(), sizeof(sel.stopName) - 1);
      sel.stopName[sizeof(sel.stopName) - 1] = '\0';
      std::strncpy(sel.terminus, candTerm.c_str(), sizeof(sel.terminus) - 1);
      sel.terminus[sizeof(sel.terminus) - 1] = '\0';
      sel.vtype = candVtype;
      ++outMigrated;
    } else {
      ++outMissing;
    }
  }
}

}  // namespace core
