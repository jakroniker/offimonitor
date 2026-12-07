#pragma once

#include <cstdint>
#include <string>

#include "core/Types.h"

namespace core {

class WienerLinienParser {
 public:
  // Build the Wiener Linien realtime monitor URL for all unique RBLs in cfg
  static std::string buildMonitorUrl(const AppConfig& cfg);

  // Parse ISO8601 string like "2026-11-26T20:21:00.000+0100" into UTC epoch seconds + local HH:MM
  static bool parseIsoTime(const char* iso, int64_t& outEpochSec, char outLocalHHMM[8]);

  // Clean trailing interchange markers ("Schottentor U" -> "Schottentor")
  static std::string cleanTowards(const std::string& raw);

  // Parse full JSON response from ogd_realtime/monitor into DepartureModel
  static DepartureModel parseResponse(const char* json, size_t len, const AppConfig& cfg,
                                      int64_t nowEpochSec, const char* nowLocalHHMM);
};

}  // namespace core
