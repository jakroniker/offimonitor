#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "core/StationCatalog.h"
#include "core/Types.h"
#include "hw/Hardware.h"

namespace app {

class NetworkClient {
 public:
  void begin();

  std::vector<core::WifiNetwork> scanNetworks();
  // Blocking connect (used during explicit onboarding/settings connect with busy screen)
  bool connect(const char* ssid, const char* pass, uint32_t timeoutMs = 10000);
  // Non-blocking async connect (used for background reconnects so UI stays 100% responsive!)
  void startConnectAsync(const char* ssid, const char* pass);
  void disconnect();
  bool eraseSdkWifiCredentials();
  bool isConnected() const;

  void fillTelemetry(core::DeviceTelemetry& tel) const;

  // Sync NTP (Europe/Vienna POSIX TZ): blocking (boot) or non-blocking (interactive tick)
  bool syncTime(hw::Hardware& hw);
  void startTimeSyncAsync();
  bool pollTimeSync(hw::Hardware& hw);

  // Get current Vienna local time (from system clock synced via NTP or PCF8563 RTC)
  bool getLocalTime(hw::Hardware& hw, int64_t& outEpochSec, char outHHMM[8], int& outMinutesFromMidnight);

  // Fetch real-time departures from Wiener Linien OGD API (TLS + peer cert date verified)
  core::DepartureModel fetchDepartures(const core::AppConfig& cfg, hw::Hardware& hw);

  // Atomic OTA update of /stations.tsv directly from data.wien.gv.at OGD CSVs (TLS verified)
  bool updateStationDatabase(hw::Hardware& hw, core::StationCatalog& catalog);

 private:
  static bool isAllowedHttpsUrl(const std::string& url);
  static std::string resolveRedirectUrl(const std::string& baseUrl, const std::string& location);
  bool downloadToPsram(const char* url, size_t maxBytes, char*& outBuf, size_t& outLen,
                       uint32_t timeoutMs = 15000, int64_t* outServerEpoch = nullptr);
  bool timeSynced_ = false;
};

}  // namespace app
