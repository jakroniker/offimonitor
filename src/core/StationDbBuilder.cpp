#include "core/StationDbBuilder.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#include "core/PsramAlloc.h"
#include "core/StationCatalog.h"
#include "core/WienerLinienParser.h"

namespace core {

namespace {

using PsString = std::basic_string<char, std::char_traits<char>, PsramAllocator<char>>;
template <typename T>
using PsVector = std::vector<T, PsramAllocator<T>>;
template <typename K, typename V>
using PsMap = std::unordered_map<K, V, std::hash<K>, std::equal_to<K>,
                                 PsramAllocator<std::pair<const K, V>>>;

static constexpr size_t MAX_CSV_HEADER_BYTES = 1024;

PsString unquoteCsv(const char* s, size_t len) {
  size_t a = 0, b = len;
  if (b >= 3 && static_cast<unsigned char>(s[0]) == 0xEF &&
      static_cast<unsigned char>(s[1]) == 0xBB && static_cast<unsigned char>(s[2]) == 0xBF) {
    a = 3;
  }
  while (a < b && (s[a] == ' ' || s[a] == '\r' || s[a] == '\n')) ++a;
  while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\r' || s[b - 1] == '\n')) --b;
  if (b - a >= 2 && s[a] == '"' && s[b - 1] == '"') {
    ++a;
    --b;
  }
  PsString out(s + a, b - a);
  for (char& ch : out) {
    if (ch == '\t' || ch == '\r' || ch == '\n') ch = ' ';
  }
  return out;
}

void splitSemicolon(const char* line, size_t len, PsVector<PsString>& cols) {
  cols.clear();
  size_t start = 0;
  bool inQuotes = false;
  for (size_t i = 0; i <= len; ++i) {
    if (i < len && line[i] == '"') {
      inQuotes = !inQuotes;
    } else if (i == len || (line[i] == ';' && !inQuotes)) {
      cols.push_back(unquoteCsv(line + start, i - start));
      start = i + 1;
    }
  }
}

bool parseStrictUint32(const PsString& s, uint32_t& out) {
  if (s.empty()) return false;
  uint64_t val = 0;
  for (char ch : s) {
    if (!std::isdigit(static_cast<unsigned char>(ch))) return false;
    val = val * 10 + static_cast<uint64_t>(ch - '0');
    if (val > 0xFFFFFFFFULL) return false;
  }
  out = static_cast<uint32_t>(val);
  return true;
}

// Parse header row (bounded to MAX_CSV_HEADER_BYTES) and resolve exact column indices by name
int findColIndex(const PsVector<PsString>& hdrCols, const char* colName) {
  for (size_t i = 0; i < hdrCols.size(); ++i) {
    if (hdrCols[i] == colName) return static_cast<int>(i);
  }
  return -1;
}

bool parseCsvHeader(const char* buf, size_t len, PsVector<PsString>& outHdrCols, size_t& outDataStart) {
  size_t scanLimit = std::min(len, MAX_CSV_HEADER_BYTES);
  size_t nl = 0;
  while (nl < scanLimit && buf[nl] != '\n') ++nl;
  if (nl == 0 || nl >= scanLimit) return false;  // Header missing newline or absurdly long
  splitSemicolon(buf, nl, outHdrCols);
  outDataStart = nl + 1;
  return !outHdrCols.empty();
}

char mapVtype(const PsString& vt) {
  if (vt == "ptMetro") return 'U';
  if (vt == "ptTram" || vt == "ptTramWLB" || vt == "ptBadner_Bahn") return 'T';
  if (vt == "ptBusNight" || vt == "Pt_RufbusNacht") return 'N';
  if (vt == "ptTrainS") return 'S';
  return 'B';
}

int vtypePrio(char vt, const PsString& line) {
  if (vt == 'U' || (!line.empty() && line[0] == 'U')) return 0;
  if (vt == 'T') return 1;
  if (vt == 'B') return 2;
  return 3;
}

struct LineSortKey {
  int prio;
  PsString prefix;
  int number;
  PsString suffix;

  bool operator<(const LineSortKey& o) const {
    return std::tie(prio, prefix, number, suffix) < std::tie(o.prio, o.prefix, o.number, o.suffix);
  }
};

LineSortKey makeLineKey(const PsString& line, char vt) {
  LineSortKey k{vtypePrio(vt, line), PsString(), 0, PsString()};
  size_t i = 0;
  while (i < line.size() && !std::isdigit(static_cast<unsigned char>(line[i]))) {
    k.prefix.push_back(line[i++]);
  }
  size_t numStart = i;
  while (i < line.size() && std::isdigit(static_cast<unsigned char>(line[i]))) ++i;
  if (i > numStart) {
    k.number = std::atoi(line.substr(numStart, i - numStart).c_str());
  }
  k.suffix = line.substr(i);
  return k;
}

// Iterate all non-empty lines starting at dataStart; returns false if any row is malformed/truncated
// (fewer columns than header, unbalanced quotes, or buffer ends mid-line without newline).
template <typename Fn>
bool forEachCheckedDataLine(const char* buf, size_t len, size_t dataStart,
                            size_t expectedCols, PsVector<PsString>& cols, Fn&& fn) {
  if (len == 0 || buf[len - 1] != '\n') return false;
  size_t pos = dataStart;
  size_t rowsSeen = 0;
  while (pos < len) {
    size_t nl = pos;
    while (nl < len && buf[nl] != '\n') ++nl;
    size_t lineLen = nl - pos;
    while (lineLen > 0 && (buf[pos + lineLen - 1] == '\r' || buf[pos + lineLen - 1] == ' ')) {
      --lineLen;
    }
    if (lineLen > 0) {
      int quoteCount = 0;
      for (size_t i = 0; i < lineLen; ++i) {
        if (buf[pos + i] == '"') ++quoteCount;
      }
      if ((quoteCount & 1) != 0) return false;

      splitSemicolon(buf + pos, lineLen, cols);
      if (cols.size() != expectedCols) return false;
      fn(cols);
      ++rowsSeen;
    }
    pos = nl + 1;
  }
  return rowsSeen > 0;
}

}  // namespace

bool StationDbBuilder::buildTsv(const char* haltestellenCsv, size_t haltestellenLen,
                                const char* linienCsv, size_t linienLen,
                                const char* steigeCsv, size_t steigeLen,
                                const std::string& versionDate,
                                const std::function<bool(const std::string&)>& writeLine,
                                int* outStopCount, int* outEntryCount,
                                int minStops, int minEntries) {
  if (!haltestellenCsv || !linienCsv || !steigeCsv || haltestellenLen == 0 ||
      linienLen == 0 || steigeLen == 0) {
    return false;
  }

#if defined(__cpp_exceptions)
  try {
#endif
    PsVector<PsString> hdrCols;
    PsVector<PsString> cols;
    hdrCols.reserve(16);
    cols.reserve(16);

    // 1. Haltestellen header & column resolution
    size_t hStart = 0;
    if (!parseCsvHeader(haltestellenCsv, haltestellenLen, hdrCols, hStart)) return false;
    int hColId = findColIndex(hdrCols, "HALTESTELLEN_ID");
    int hColName = findColIndex(hdrCols, "NAME");
    if (hColId < 0 || hColName < 0) return false;
    size_t hMinCols = hdrCols.size();

    PsMap<uint32_t, PsString> stops;
    stops.reserve(2200);
    bool hOk = forEachCheckedDataLine(haltestellenCsv, haltestellenLen, hStart, hMinCols, cols,
                                      [&](const PsVector<PsString>& c) {
                                        uint32_t id = 0;
                                        if (parseStrictUint32(c[hColId], id) && id > 0 && !c[hColName].empty()) {
                                          stops[id] = c[hColName];
                                        }
                                      });
    if (!hOk || stops.empty()) return false;

    // 2. Linien header & column resolution
    size_t lStart = 0;
    if (!parseCsvHeader(linienCsv, linienLen, hdrCols, lStart)) return false;
    int lColId = findColIndex(hdrCols, "LINIEN_ID");
    int lColName = findColIndex(hdrCols, "BEZEICHNUNG");
    int lColRt = findColIndex(hdrCols, "ECHTZEIT");
    int lColType = findColIndex(hdrCols, "VERKEHRSMITTEL");
    if (lColId < 0 || lColName < 0 || lColRt < 0 || lColType < 0) return false;
    size_t lMinCols = hdrCols.size();

    struct LineMeta {
      PsString name;
      char vtype;
      bool isRufbus;
      bool isRealtime;
      bool isMetro;
    };
    PsMap<uint32_t, LineMeta> lines;
    lines.reserve(256);
    bool lOk = forEachCheckedDataLine(
        linienCsv, linienLen, lStart, lMinCols, cols, [&](const PsVector<PsString>& c) {
          uint32_t id = 0;
          if (parseStrictUint32(c[lColId], id) && id > 0 && !c[lColName].empty()) {
            lines[id] = {c[lColName], mapVtype(c[lColType]), c[lColType] == "Pt_RufbusNacht",
                         c[lColRt] == "1", c[lColType] == "ptMetro"};
          }
        });
    if (!lOk || lines.empty()) return false;

    // 3. Steige header & column resolution
    size_t sStart = 0;
    if (!parseCsvHeader(steigeCsv, steigeLen, hdrCols, sStart)) return false;
    int sColLid = findColIndex(hdrCols, "FK_LINIEN_ID");
    int sColSid = findColIndex(hdrCols, "FK_HALTESTELLEN_ID");
    int sColDir = findColIndex(hdrCols, "RICHTUNG");
    int sColSeq = findColIndex(hdrCols, "REIHENFOLGE");
    int sColRbl = findColIndex(hdrCols, "RBL_NUMMER");
    if (sColLid < 0 || sColSid < 0 || sColDir < 0 || sColSeq < 0 || sColRbl < 0) return false;
    size_t sMinCols = hdrCols.size();

    struct RawSteig {
      uint32_t sid;
      uint32_t lid;
      char dir;
      uint32_t rbl;
      uint16_t seq;
    };
    PsMap<uint64_t, std::pair<uint16_t, PsString>> minSeq;
    PsMap<uint64_t, std::pair<uint16_t, PsString>> maxSeq;
    PsVector<RawSteig> steige;
    steige.reserve(7500);

    bool sOk = forEachCheckedDataLine(
        steigeCsv, steigeLen, sStart, sMinCols, cols, [&](const PsVector<PsString>& c) {
          uint32_t lid = 0, sid = 0, seq32 = 0, rbl = 0;
          if (!parseStrictUint32(c[sColLid], lid) || !parseStrictUint32(c[sColSid], sid)) return;
          char dir = c[sColDir].empty() ? 'H' : c[sColDir][0];
          if (!parseStrictUint32(c[sColSeq], seq32)) seq32 = 0;
          uint16_t seq = static_cast<uint16_t>(std::min<uint32_t>(65535, seq32));
          uint64_t key = (static_cast<uint64_t>(lid) << 8) | static_cast<uint8_t>(dir);
          auto sit = stops.find(sid);
          if (sit != stops.end()) {
            auto itMin = minSeq.find(key);
            if (itMin == minSeq.end() || seq < itMin->second.first) minSeq[key] = {seq, sit->second};
            auto itMax = maxSeq.find(key);
            if (itMax == maxSeq.end() || seq > itMax->second.first) maxSeq[key] = {seq, sit->second};
            if (parseStrictUint32(c[sColRbl], rbl) && rbl > 0 && lines.count(lid)) {
              steige.push_back({sid, lid, dir, rbl, seq});
            }
          }
        });
    if (!sOk || steige.empty()) return false;

    // Cross-CSV referential completeness check: catches line-boundary truncations of steige.csv
    // (e.g. a 5% truncation dropping U2/U4 or several realtime lines!)
    {
      PsMap<uint32_t, uint8_t> coveredLineDirMask;  // bit 0 = H, bit 1 = R, bit 2 = any
      coveredLineDirMask.reserve(256);
      for (const auto& st : steige) {
        uint8_t bit = (st.dir == 'H') ? 1U : ((st.dir == 'R') ? 2U : 4U);
        coveredLineDirMask[st.lid] |= static_cast<uint8_t>(bit | 4U);
      }

      int totalRtLines = 0;
      int coveredRtLines = 0;
      for (const auto& kv : lines) {
        const LineMeta& lm = kv.second;
        uint8_t mask = coveredLineDirMask.count(kv.first) ? coveredLineDirMask[kv.first] : 0;
        // Every Metro (U-Bahn) line declared in linien.csv must have both H and R directions
        if (lm.isMetro && (mask & 3U) != 3U) {
          return false;
        }
        if (lm.isRealtime && lm.vtype != 'S') {
          ++totalRtLines;
          if (mask != 0) ++coveredRtLines;
        }
      }
      // Require 100% coverage of all realtime non-S-Bahn lines declared in linien.csv
      // (real Vienna OGD snapshot is 144/144 = 100.0%; catches even a 1-line truncation of steige.csv!)
      if (totalRtLines > 0 && coveredRtLines != totalRtLines) {
        return false;
      }
    }

    // 4. Group by stop name and deduplicate by (line, rbl)
    struct OutRow {
      PsString line;
      PsString term;
      uint32_t rbl;
      char vtype;
      bool isRufbus;
    };
    PsMap<PsString, PsVector<OutRow>> byStop;
    byStop.reserve(2000);

    for (const auto& st : steige) {
      const PsString& sname = stops[st.sid];
      const LineMeta& lm = lines[st.lid];
      uint64_t key = (static_cast<uint64_t>(st.lid) << 8) | static_cast<uint8_t>(st.dir);
      auto& mn = minSeq[key];
      auto& mx = maxSeq[key];
      if (st.seq == mx.first && mx.second == sname && mn.second != mx.second) continue;

      std::string cleaned = WienerLinienParser::cleanTowards(std::string(mx.second.c_str(), mx.second.size()));
      PsString term(cleaned.c_str(), cleaned.size());
      auto& vec = byStop[sname];
      bool replaced = false;
      for (auto& ex : vec) {
        if (ex.line == lm.name && ex.rbl == st.rbl) {
          if (ex.isRufbus && !lm.isRufbus) {
            ex = {lm.name, term, st.rbl, lm.vtype, lm.isRufbus};
          }
          replaced = true;
          break;
        }
      }
      if (!replaced) {
        vec.push_back({lm.name, term, st.rbl, lm.vtype, lm.isRufbus});
      }
    }

    // 5. Sort stop names (German-folded) and validate realistic Vienna coverage
    PsVector<std::pair<PsString, PsString>> sortedStops;
    sortedStops.reserve(byStop.size());
    int totalEntries = 0;
    for (const auto& kv : byStop) {
      std::string folded = StationCatalog::foldQuery(std::string(kv.first.c_str(), kv.first.size()));
      sortedStops.emplace_back(PsString(folded.c_str(), folded.size()), kv.first);
      totalEntries += static_cast<int>(kv.second.size());
    }

    if (static_cast<int>(sortedStops.size()) < minStops || totalEntries < minEntries) {
      return false;
    }

    std::sort(sortedStops.begin(), sortedStops.end());

    std::string hdr = "# version=" + versionDate + " stops=" + std::to_string(sortedStops.size()) +
                      " entries=" + std::to_string(totalEntries) + "\n";
    if (!writeLine(hdr)) return false;

    for (const auto& pair : sortedStops) {
      const PsString& sname = pair.second;
      auto& rows = byStop[sname];
      std::sort(rows.begin(), rows.end(), [](const OutRow& a, const OutRow& b) {
        auto ka = makeLineKey(a.line, a.vtype);
        auto kb = makeLineKey(b.line, b.vtype);
        if (ka < kb) return true;
        if (kb < ka) return false;
        if (a.term != b.term) return a.term < b.term;
        return a.rbl < b.rbl;
      });
      for (const auto& r : rows) {
        std::string rowLine;
        rowLine.reserve(sname.size() + r.line.size() + r.term.size() + 20);
        rowLine.append(sname.c_str(), sname.size());
        rowLine.push_back('\t');
        rowLine.append(r.line.c_str(), r.line.size());
        rowLine.push_back('\t');
        rowLine.append(r.term.c_str(), r.term.size());
        rowLine.push_back('\t');
        rowLine += std::to_string(r.rbl);
        rowLine.push_back('\t');
        rowLine.push_back(r.vtype);
        rowLine.push_back('\n');
        if (!writeLine(rowLine)) return false;
      }
    }

    if (outStopCount) *outStopCount = static_cast<int>(sortedStops.size());
    if (outEntryCount) *outEntryCount = totalEntries;
    return true;
#if defined(__cpp_exceptions)
  } catch (const std::bad_alloc&) {
    return false;
  }
#endif
}

}  // namespace core
