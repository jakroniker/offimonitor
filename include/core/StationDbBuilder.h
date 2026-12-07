#pragma once

#include <cstddef>
#include <functional>
#include <string>

namespace core {

class StationDbBuilder {
 public:
  // Build sorted, deduplicated stations.tsv from the three official Wiener Linien OGD CSV buffers.
  // Resolves columns by CSV header names (never hardcoded column positions), validates completeness,
  // and uses PSRAM-backed containers on ESP32-S3 with OOM protection.
  static bool buildTsv(const char* haltestellenCsv, size_t haltestellenLen,
                       const char* linienCsv, size_t linienLen,
                       const char* steigeCsv, size_t steigeLen,
                       const std::string& versionDate,
                       const std::function<bool(const std::string&)>& writeLine,
                       int* outStopCount = nullptr, int* outEntryCount = nullptr,
                       int minStops = 1500, int minEntries = 5200);
};

}  // namespace core
