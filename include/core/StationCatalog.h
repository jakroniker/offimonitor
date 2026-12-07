#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/Types.h"

namespace core {

struct PlatformInfo {
  std::string stopName;
  std::string line;
  std::string terminus;
  uint32_t rbl = 0;
  char vtype = 'B';
};

struct StopSearchResult {
  uint16_t stopIdx = 0;
  std::string stopName;
  std::string linesSummary;  // e.g. "38, 10A, 35A"
  uint32_t platformCount = 0;
};

class StationCatalog {
 public:
  StationCatalog() = default;
  ~StationCatalog();

  StationCatalog(const StationCatalog&) = delete;
  StationCatalog& operator=(const StationCatalog&) = delete;
  void swap(StationCatalog& other) noexcept;

  // Load TSV buffer (takes ownership of copied buffer in PSRAM on ESP32)
  bool loadFromBuffer(const char* data, size_t len);
  bool loadFromFile(const char* path);
  void clear();

  bool isLoaded() const { return stopCount_ > 0; }
  uint16_t stopCount() const { return stopCount_; }
  uint32_t entryCount() const { return entryCount_; }
  const std::string& version() const { return version_; }

  // German-aware case-insensitive & umlaut/accent-folded search
  std::vector<StopSearchResult> searchStops(const std::string& query, size_t maxResults = 8) const;
  std::string stopName(uint16_t stopIdx) const;
  std::vector<PlatformInfo> platformsForStop(uint16_t stopIdx) const;

  // Reconcile user's selected lines after an OTA catalog update (migrate unambiguous changed RBLs)
  void reconcileSelectedLines(AppConfig& cfg, int& outMigrated, int& outMissing,
                              bool* outMetaUpdated = nullptr) const;

  // Helper: fold German & accented characters (Ä/ä/Á/á->a, Ö/ö/Ó/ó->o, Ü/ü/Ú/ú->u, É/é->e, ß->ss)
  static std::string foldQuery(const std::string& s);

 private:
  struct StopRec {
    uint32_t nameOff;
    uint16_t nameLen;
    uint32_t foldedOff;
    uint16_t foldedLen;
    uint32_t firstEntry;
    uint32_t entryCount;
  };
  struct EntryRec {
    uint32_t lineOff;
    uint8_t lineLen;
    uint32_t termOff;
    uint8_t termLen;
    uint32_t rbl;
    char vtype;
  };

  std::string buildLinesSummary(uint16_t stopIdx) const;

  char* rawBuf_ = nullptr;
  size_t rawLen_ = 0;
  char* foldedBuf_ = nullptr;
  size_t foldedLen_ = 0;
  StopRec* stops_ = nullptr;
  uint16_t stopCount_ = 0;
  EntryRec* entries_ = nullptr;
  uint32_t entryCount_ = 0;
  std::string version_;
};

}  // namespace core
