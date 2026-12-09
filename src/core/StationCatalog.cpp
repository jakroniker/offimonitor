#include "core/StationCatalog.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/PsramAlloc.h"

#if defined(ESP32) && !defined(OFFIMONITOR_NATIVE)
#include <Arduino.h>
#include <LittleFS.h>
#endif

namespace core {

namespace {

static constexpr uint32_t MAX_CATALOG_STOPS = 32768;
static constexpr uint32_t MAX_CATALOG_ENTRIES = 100000;
static constexpr size_t MAX_CATALOG_BYTES = 2 * 1024 * 1024;

using PsString = std::basic_string<char, std::char_traits<char>, PsramAllocator<char>>;
template <typename T>
using PsVector = std::vector<T, PsramAllocator<T>>;
template <typename K, typename V>
using PsMap = std::unordered_map<K, V, std::hash<K>, std::equal_to<K>,
                                 PsramAllocator<std::pair<const K, V>>>;

bool readFileToPsram(const char* path, char*& outBuf, size_t& outLen) {
  outBuf = nullptr;
  outLen = 0;
  if (!path || !path[0]) return false;
#if defined(ESP32) && !defined(OFFIMONITOR_NATIVE)
  if (!LittleFS.exists(path)) return false;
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
  outBuf = tmp;
  outLen = rd;
  return true;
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
  outBuf = tmp;
  outLen = rd;
  return true;
#endif
}

bool parseHeaderUint(const char* start, const char* end, const char* key,
                     bool& alreadyFound, uint32_t& outVal) {
  size_t keyLen = std::strlen(key);
  const char* cur = start;
  while (cur < end) {
    const char* p = std::strstr(cur, key);
    if (!p || p >= end) break;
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
}

bool parseStrictUint32(const char* start, const char* end, uint32_t& outVal, bool allowZero) {
  if (start >= end) return false;
  uint64_t val = 0;
  for (const char* p = start; p < end; ++p) {
    if (!std::isdigit(static_cast<unsigned char>(*p))) return false;
    val = val * 10 + static_cast<uint64_t>(*p - '0');
    if (val > 0xFFFFFFFFULL) return false;
  }
  if (!allowZero && val == 0) return false;
  outVal = static_cast<uint32_t>(val);
  return true;
}

bool isValidProductsMask(const char* start, const char* end) {
  size_t n = static_cast<size_t>(end - start);
  if (n == 0 || n > 15) return false;
  for (const char* p = start; p < end; ++p) {
    if (*p != '0' && *p != '1') return false;
  }
  return true;
}

int entryPriority(Provider provider, char vtype) {
  if (provider == Provider::WienerLinien) {
    if (vtype == 'U') return 0;
    if (vtype == 'S') return 1;
    if (vtype == 'T') return 3;
    if (vtype == 'B') return 4;
    return 5;  // Night bus etc.
  }
  // ÖBB: S-Bahn/REX directly after U-Bahn, followed by ÖBB Alle Züge
  return (vtype == 'Z') ? 2 : 1;
}

std::string foldAlsoDigraphs(const std::string& s) {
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

}  // namespace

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
  std::swap(wlStopCount_, other.wlStopCount_);
  std::swap(wlEntryCount_, other.wlEntryCount_);
  std::swap(oebbStopCount_, other.oebbStopCount_);
  std::swap(oebbEntryCount_, other.oebbEntryCount_);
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
  wlStopCount_ = 0;
  wlEntryCount_ = 0;
  oebbStopCount_ = 0;
  oebbEntryCount_ = 0;
  version_.clear();
}

bool StationCatalog::loadFromFile(const char* path) {
  return loadMergedFromFiles(path, nullptr);
}

bool StationCatalog::loadFromBuffer(const char* data, size_t len) {
  return loadMergedFromBuffers(data, len, nullptr, 0);
}

bool StationCatalog::loadMergedFromFiles(const char* wlPath, const char* oebbPath) {
  char* wlBuf = nullptr;
  size_t wlLen = 0;
  char* oebbBuf = nullptr;
  size_t oebbLen = 0;

  if (wlPath && wlPath[0]) {
    readFileToPsram(wlPath, wlBuf, wlLen);
  }
  if (oebbPath && oebbPath[0]) {
    readFileToPsram(oebbPath, oebbBuf, oebbLen);
  }

  if (!wlBuf && !oebbBuf) {
    clear();
    return false;
  }

  bool ok = loadMergedFromBuffers(wlBuf, wlLen, oebbBuf, oebbLen);
  if (!ok && wlBuf && oebbBuf) {
    // Graceful degradation: one corrupt catalog file must not wipe out the other valid source at boot
    ok = loadMergedFromBuffers(wlBuf, wlLen, nullptr, 0);
    if (!ok) {
      ok = loadMergedFromBuffers(nullptr, 0, oebbBuf, oebbLen);
    }
  }
  psramFree(wlBuf);
  psramFree(oebbBuf);
  return ok;
}

bool StationCatalog::loadMergedFromBuffers(const char* wlData, size_t wlLen,
                                           const char* oebbData, size_t oebbLen) {
  clear();
  const bool hasWl = (wlData != nullptr && wlLen > 0);
  const bool hasOebb = (oebbData != nullptr && oebbLen > 0);
  if (!hasWl && !hasOebb) return false;
  if (wlLen + oebbLen + 2 > MAX_CATALOG_BYTES) return false;
  if (hasWl && std::memchr(wlData, '\0', wlLen) != nullptr) return false;
  if (hasOebb && std::memchr(oebbData, '\0', oebbLen) != nullptr) return false;

  // Store both raw buffers contiguously inside rawBuf_ so all offsets stay simple 32-bit indices
  size_t totalRaw = (hasWl ? wlLen : 0) + (hasWl && hasOebb ? 1 : 0) + (hasOebb ? oebbLen : 0);
  rawBuf_ = static_cast<char*>(psramAlloc(totalRaw + 1));
  if (!rawBuf_) return false;

  size_t wlOffset = 0;
  size_t oebbOffset = 0;
  size_t curOff = 0;
  if (hasWl) {
    std::memcpy(rawBuf_ + curOff, wlData, wlLen);
    wlOffset = curOff;
    curOff += wlLen;
    if (hasOebb) rawBuf_[curOff++] = '\n';
  }
  if (hasOebb) {
    std::memcpy(rawBuf_ + curOff, oebbData, oebbLen);
    oebbOffset = curOff;
    curOff += oebbLen;
  }
  rawBuf_[curOff] = '\0';
  rawLen_ = curOff;

  struct ParsedEntry {
    uint32_t stopOff;
    uint16_t stopLen;
    EntryRec rec;
  };

  struct StopBucket {
    uint32_t nameOff = 0;
    uint16_t nameLen = 0;
    PsString folded;
    PsVector<EntryRec> entries;
  };

  PsVector<StopBucket> buckets;
  PsMap<PsString, size_t> foldedToBucket;

  auto addEntryToBucket = [&](uint32_t stopOff, uint16_t stopLen, const EntryRec& rec) {
    std::string foldedStd = foldQuery(std::string(rawBuf_ + stopOff, stopLen));
    PsString foldedKey(foldedStd.data(), foldedStd.size());
    auto it = foldedToBucket.find(foldedKey);
    if (it == foldedToBucket.end()) {
      size_t idx = buckets.size();
      StopBucket b;
      b.nameOff = stopOff;
      b.nameLen = stopLen;
      b.folded = foldedKey;
      b.entries.push_back(rec);
      buckets.push_back(std::move(b));
      foldedToBucket.emplace(std::move(foldedKey), idx);
    } else {
      buckets[it->second].entries.push_back(rec);
    }
  };

  // Parse and validate Wiener Linien TSV section
  std::string wlVersion;
  std::string oebbVersion;
  uint32_t parsedWlStops = 0;
  uint32_t parsedWlEntries = 0;
  uint32_t parsedOebbStops = 0;
  uint32_t parsedOebbEntries = 0;

  if (hasWl) {
    bool hasExpStops = false, hasExpEntries = false;
    uint32_t expStops = 0, expEntries = 0;
    const char* prevStopPtr = nullptr;
    size_t prevStopLen = 0;

    size_t pos = wlOffset;
    const size_t endLimit = wlOffset + wlLen;
    while (pos < endLimit) {
      size_t nl = pos;
      while (nl < endLimit && rawBuf_[nl] != '\n') ++nl;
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
          wlVersion.assign(vpos, vend - vpos);
        }
        if (!parseHeaderUint(lineStart, lineEnd, "stops=", hasExpStops, expStops) ||
            !parseHeaderUint(lineStart, lineEnd, "entries=", hasExpEntries, expEntries)) {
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
        uint32_t rbl = 0;
        const char* rblEnd = t4 ? t4 : end;
        if (slen == 0 || slen > 65535 || llen == 0 || !parseStrictUint32(t3 + 1, rblEnd, rbl, false)) {
          clear();
          return false;
        }
        if (!prevStopPtr || slen != prevStopLen || std::memcmp(start, prevStopPtr, slen) != 0) {
          ++parsedWlStops;
          prevStopPtr = start;
          prevStopLen = slen;
        }
        ++parsedWlEntries;

        char vtype = (t4 && (t4 + 1) < end) ? *(t4 + 1) : 'B';
        // When the real ÖBB catalog is also loaded, drop dead Wiener Linien ptTrainS entries
        // (WL OGD returns empty monitors for S45/S50).
        if (!(hasOebb && vtype == 'S')) {
          EntryRec rec{};
          rec.lineOff = static_cast<uint32_t>((t1 + 1) - rawBuf_);
          rec.lineLen = static_cast<uint8_t>(std::min<size_t>(255, t2 - (t1 + 1)));
          rec.termOff = static_cast<uint32_t>((t2 + 1) - rawBuf_);
          rec.termLen = static_cast<uint8_t>(std::min<size_t>(255, t3 - (t2 + 1)));
          rec.maskOff = 0;
          rec.maskLen = 0;
          rec.rbl = rbl;
          rec.dirEva = 0;
          rec.vtype = vtype;
          rec.provider = Provider::WienerLinien;
          addEntryToBucket(static_cast<uint32_t>(start - rawBuf_), static_cast<uint16_t>(slen), rec);
        }
      }
      pos = nl + 1;
    }

    if (parsedWlEntries == 0 || parsedWlStops == 0 ||
        parsedWlStops > MAX_CATALOG_STOPS || parsedWlEntries > MAX_CATALOG_ENTRIES) {
      clear();
      return false;
    }
    if ((hasExpStops && expStops != parsedWlStops) ||
        (hasExpEntries && expEntries != parsedWlEntries)) {
      clear();
      return false;
    }
  }

  // Parse and validate ÖBB TSV section (7 columns: stop\tline\tdirection\teva\tdirEva\tmask\tvtype)
  if (hasOebb) {
    bool hasExpStops = false, hasExpEntries = false;
    uint32_t expStops = 0, expEntries = 0;
    const char* prevStopPtr = nullptr;
    size_t prevStopLen = 0;

    size_t pos = oebbOffset;
    const size_t endLimit = oebbOffset + oebbLen;
    while (pos < endLimit) {
      size_t nl = pos;
      while (nl < endLimit && rawBuf_[nl] != '\n') ++nl;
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
          oebbVersion.assign(vpos, vend - vpos);
        }
        if (!parseHeaderUint(lineStart, lineEnd, "stops=", hasExpStops, expStops) ||
            !parseHeaderUint(lineStart, lineEnd, "entries=", hasExpEntries, expEntries)) {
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
        const char* t5 = t4 ? static_cast<const char*>(std::memchr(t4 + 1, '\t', end - (t4 + 1))) : nullptr;
        const char* t6 = t5 ? static_cast<const char*>(std::memchr(t5 + 1, '\t', end - (t5 + 1))) : nullptr;
        if (!t1 || !t2 || !t3 || !t4 || !t5 || !t6) {
          clear();
          return false;
        }
        size_t slen = static_cast<size_t>(t1 - start);
        size_t llen = static_cast<size_t>(t2 - (t1 + 1));
        uint32_t eva = 0;
        uint32_t dirEva = 0;
        if (slen == 0 || slen > 65535 || llen == 0 ||
            !parseStrictUint32(t3 + 1, t4, eva, false) ||
            !parseStrictUint32(t4 + 1, t5, dirEva, true) ||
            !isValidProductsMask(t5 + 1, t6)) {
          clear();
          return false;
        }
        if (!prevStopPtr || slen != prevStopLen || std::memcmp(start, prevStopPtr, slen) != 0) {
          ++parsedOebbStops;
          prevStopPtr = start;
          prevStopLen = slen;
        }
        ++parsedOebbEntries;

        EntryRec rec{};
        rec.lineOff = static_cast<uint32_t>((t1 + 1) - rawBuf_);
        rec.lineLen = static_cast<uint8_t>(std::min<size_t>(255, t2 - (t1 + 1)));
        rec.termOff = static_cast<uint32_t>((t2 + 1) - rawBuf_);
        rec.termLen = static_cast<uint8_t>(std::min<size_t>(255, t3 - (t2 + 1)));
        rec.maskOff = static_cast<uint32_t>((t5 + 1) - rawBuf_);
        rec.maskLen = static_cast<uint8_t>(std::min<size_t>(15, t6 - (t5 + 1)));
        rec.rbl = eva;
        rec.dirEva = dirEva;
        rec.vtype = ((t6 + 1) < end) ? *(t6 + 1) : 'S';
        rec.provider = Provider::Oebb;
        addEntryToBucket(static_cast<uint32_t>(start - rawBuf_), static_cast<uint16_t>(slen), rec);
      }
      pos = nl + 1;
    }

    if (parsedOebbEntries == 0 || parsedOebbStops == 0 ||
        parsedOebbStops > MAX_CATALOG_STOPS || parsedOebbEntries > MAX_CATALOG_ENTRIES) {
      clear();
      return false;
    }
    if ((hasExpStops && expStops != parsedOebbStops) ||
        (hasExpEntries && expEntries != parsedOebbEntries)) {
      clear();
      return false;
    }
  }

  if (buckets.empty() || buckets.size() > MAX_CATALOG_STOPS) {
    clear();
    return false;
  }

  // Sort merged stops German-alphabetically
  std::sort(buckets.begin(), buckets.end(), [this](const StopBucket& a, const StopBucket& b) {
    if (a.folded != b.folded) return a.folded < b.folded;
    size_t minL = std::min(a.nameLen, b.nameLen);
    int cmp = std::memcmp(rawBuf_ + a.nameOff, rawBuf_ + b.nameOff, minL);
    return cmp != 0 ? (cmp < 0) : (a.nameLen < b.nameLen);
  });

  // Sort entries within each stop: U-Bahn -> ÖBB S-Bahn/REX -> ÖBB Alle Züge -> Tram -> Bus -> Night
  uint32_t totalEntries = 0;
  size_t totalFoldedBytes = 0;
  for (auto& b : buckets) {
    std::stable_sort(b.entries.begin(), b.entries.end(), [](const EntryRec& a, const EntryRec& b) {
      return entryPriority(a.provider, a.vtype) < entryPriority(b.provider, b.vtype);
    });
    totalEntries += static_cast<uint32_t>(b.entries.size());
    totalFoldedBytes += b.folded.size() + 1;
  }

  if (totalEntries == 0 || totalEntries > MAX_CATALOG_ENTRIES) {
    clear();
    return false;
  }

  stops_ = static_cast<StopRec*>(psramAlloc(sizeof(StopRec) * buckets.size()));
  entries_ = static_cast<EntryRec*>(psramAlloc(sizeof(EntryRec) * totalEntries));
  foldedBuf_ = static_cast<char*>(psramAlloc(std::max<size_t>(16, totalFoldedBytes)));
  if (!stops_ || !entries_ || !foldedBuf_) {
    clear();
    return false;
  }

  uint32_t eIdx = 0;
  size_t fOff = 0;
  for (size_t s = 0; s < buckets.size(); ++s) {
    const auto& b = buckets[s];
    stops_[s].nameOff = b.nameOff;
    stops_[s].nameLen = b.nameLen;
    stops_[s].foldedOff = static_cast<uint32_t>(fOff);
    stops_[s].foldedLen = static_cast<uint16_t>(b.folded.size());
    stops_[s].firstEntry = eIdx;
    stops_[s].entryCount = static_cast<uint32_t>(b.entries.size());

    if (!b.folded.empty()) {
      std::memcpy(foldedBuf_ + fOff, b.folded.data(), b.folded.size());
      fOff += b.folded.size();
    }
    foldedBuf_[fOff++] = '\0';

    for (const auto& rec : b.entries) {
      entries_[eIdx++] = rec;
    }
  }

  stopCount_ = static_cast<uint16_t>(buckets.size());
  entryCount_ = eIdx;
  foldedLen_ = fOff;
  wlStopCount_ = static_cast<uint16_t>(parsedWlStops);
  wlEntryCount_ = parsedWlEntries;
  oebbStopCount_ = static_cast<uint16_t>(parsedOebbStops);
  oebbEntryCount_ = parsedOebbEntries;
  version_ = !wlVersion.empty() ? wlVersion : oebbVersion;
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
        "Meidling",      "Liesing"};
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
        std::string lineFold = foldQuery(std::string(rawBuf_ + e.lineOff, e.lineLen));
        if (lineFold == q || (qDig != q && foldAlsoDigraphs(lineFold) == qDig)) {
          score = 50;
          break;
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
    p.provider = e.provider;
    p.dirEva = e.dirEva;
    if (e.maskLen > 0) {
      p.productsMask.assign(rawBuf_ + e.maskOff, e.maskLen);
    }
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
        std::string erLine(rawBuf_ + er.lineOff, er.lineLen);
        std::string erMask = (er.maskLen > 0) ? std::string(rawBuf_ + er.maskOff, er.maskLen) : "";
        if (isSameSelectionKey(sel, er.provider, er.rbl, erLine, er.dirEva, erMask)) {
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

    // Fallback reconciliation by (provider, stopName, line, terminus)
    std::string targetStop = foldQuery(sel.stopName);
    std::string targetTerm = foldQuery(sel.terminus);
    uint32_t candRbl = 0;
    uint32_t candDirEva = 0;
    std::string candStop, candTerm, candMask;
    char candVtype = sel.vtype;
    int candCount = 0;

    for (uint16_t s = 0; s < stopCount_; ++s) {
      std::string sn(rawBuf_ + stops_[s].nameOff, stops_[s].nameLen);
      if (foldQuery(sn) != targetStop) continue;
      const StopRec& sr = stops_[s];
      for (uint32_t e = 0; e < sr.entryCount; ++e) {
        const EntryRec& er = entries_[sr.firstEntry + e];
        if (er.provider != sel.provider) continue;
        if (std::string(rawBuf_ + er.lineOff, er.lineLen) != sel.line) continue;
        std::string tm(rawBuf_ + er.termOff, er.termLen);
        if (foldQuery(tm) == targetTerm) {
          candRbl = er.rbl;
          candDirEva = er.dirEva;
          candStop = sn;
          candTerm = tm;
          candVtype = er.vtype;
          candMask = (er.maskLen > 0) ? std::string(rawBuf_ + er.maskOff, er.maskLen) : "";
          ++candCount;
        }
      }
    }

    if (candCount == 1 && candRbl > 0) {
      sel.rbl = candRbl;
      sel.dirEva = candDirEva;
      std::strncpy(sel.stopName, candStop.c_str(), sizeof(sel.stopName) - 1);
      sel.stopName[sizeof(sel.stopName) - 1] = '\0';
      std::strncpy(sel.terminus, candTerm.c_str(), sizeof(sel.terminus) - 1);
      sel.terminus[sizeof(sel.terminus) - 1] = '\0';
      std::strncpy(sel.productsMask, candMask.c_str(), sizeof(sel.productsMask) - 1);
      sel.productsMask[sizeof(sel.productsMask) - 1] = '\0';
      sel.vtype = candVtype;
      ++outMigrated;
    } else {
      ++outMissing;
    }
  }
}

}  // namespace core
