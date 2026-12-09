#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "core/Types.h"

namespace core {

class OebbParser {
 public:
  // Build the ÖBB Scotty station board URL (tickerDataOnly JSON) for one SelectedLine
  static std::string buildBoardUrl(const SelectedLine& sel, int maxJourneys = 20);

  // Decode HTML numeric & common named entities (e.g. "M&#246;dling" -> "Mödling") to UTF-8
  static std::string decodeHtmlEntities(const std::string& raw);

  // Normalize ÖBB product string ("S 1" -> "S1", "REX 1" -> "REX1", "Bus CAT" -> "CAT")
  static std::string normalizeTrainLine(const std::string& raw);

  // Clean ÖBB destination string (decode entities, tidy "Wr.Neustadt" -> "Wr. Neustadt")
  static std::string cleanDestination(const std::string& raw);

  // Convert Vienna local date/time ("DD.MM.YYYY", "HH:MM") to UTC epoch seconds using EU DST rules
  static bool parseViennaDateTime(const char* dateStr, const char* timeStr,
                                  int64_t refEpochSec, int64_t& outEpochSec, char outHHMM[8]);

  // Parse RFC-1123 HTTP Date header ("Tue, 08 Dec 2026 14:24:10 GMT") into UTC epoch seconds
  static bool parseHttpDate(const char* httpDate, int64_t& outEpochSec);

  // Format UTC epoch seconds as Europe/Vienna local "HH:MM" using EU DST rules
  static void formatViennaHHMM(int64_t utcEpochSec, char outHHMM[8]);

  // Parse ÖBB Scotty tickerDataOnly response into a single DepartureRow for `sel`
  static bool parseBoard(const char* body, size_t len, const SelectedLine& sel,
                         const AppConfig& cfg, int64_t nowEpochSec,
                         DepartureRow& outRow, bool& outAnyPlanned);
};

}  // namespace core
