#include "app/NetworkClient.h"

#include <Arduino.h>
#include <HTTPClient.h>
#include <LittleFS.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_sntp.h>
#include <esp_wifi.h>
#include <mbedtls/x509_crt.h>
#include <sys/time.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>

#include "app/RootCerts.h"
#include "core/I18n.h"
#include "core/OebbParser.h"
#include "core/PsramAlloc.h"
#include "core/StationDbBuilder.h"
#include "core/WienerLinienParser.h"

namespace app {

namespace {

constexpr const char* TZ_VIENNA = "CET-1CEST,M3.5.0,M10.5.0/3";
constexpr size_t MAX_MONITOR_JSON_BYTES = 512 * 1024;
constexpr size_t MAX_OEBB_JSON_BYTES = 128 * 1024;
constexpr size_t MAX_HALTESTELLEN_CSV_BYTES = 512 * 1024;
constexpr size_t MAX_LINIEN_CSV_BYTES = 128 * 1024;
constexpr size_t MAX_STEIGE_CSV_BYTES = 1536 * 1024;

// Stream sink for HTTPClient::writeToStream() storing decoded body (incl. chunked) in PSRAM
class PsramStreamSink : public Stream {
 public:
  explicit PsramStreamSink(size_t maxBytes, size_t initialCap = 32768)
      : maxBytes_(maxBytes), cap_(std::min(maxBytes + 1, std::max<size_t>(4096, initialCap))) {
    buf_ = static_cast<char*>(core::psramAlloc(cap_));
  }

  ~PsramStreamSink() override { core::psramFree(buf_); }

  size_t write(uint8_t b) override { return write(&b, 1); }

  size_t write(const uint8_t* data, size_t len) override {
    if (!buf_ || overflowed_) return 0;
    if (len == 0) return 0;
    if (len_ + len > maxBytes_) {
      overflowed_ = true;
      return 0;
    }
    if (len_ + len + 1 > cap_) {
      size_t newCap = std::min(maxBytes_ + 1, std::max(cap_ * 2, len_ + len + 4096));
      char* nb = static_cast<char*>(core::psramAlloc(newCap));
      if (!nb) {
        overflowed_ = true;
        return 0;
      }
      std::memcpy(nb, buf_, len_);
      core::psramFree(buf_);
      buf_ = nb;
      cap_ = newCap;
    }
    std::memcpy(buf_ + len_, data, len);
    len_ += len;
    buf_[len_] = '\0';
    return len;
  }

  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }

  bool overflowed() const { return overflowed_ || !buf_; }
  size_t size() const { return len_; }

  char* releaseBuffer() {
    char* p = buf_;
    if (p) p[len_] = '\0';
    buf_ = nullptr;
    return p;
  }

 private:
  size_t maxBytes_;
  size_t cap_;
  char* buf_ = nullptr;
  size_t len_ = 0;
  bool overflowed_ = false;
};

int cmpX509TimeToUtcTm(const mbedtls_x509_time& xt, const struct tm& utc) {
  int y = utc.tm_year + 1900;
  int m = utc.tm_mon + 1;
  if (xt.year != y) return (xt.year < y) ? -1 : 1;
  if (xt.mon != m) return (xt.mon < m) ? -1 : 1;
  if (xt.day != utc.tm_mday) return (xt.day < utc.tm_mday) ? -1 : 1;
  if (xt.hour != utc.tm_hour) return (xt.hour < utc.tm_hour) ? -1 : 1;
  if (xt.min != utc.tm_min) return (xt.min < utc.tm_min) ? -1 : 1;
  if (xt.sec != utc.tm_sec) return (xt.sec < utc.tm_sec) ? -1 : 1;
  return 0;
}

// Explicitly verify peer certificate validity window even when SDK disables MBEDTLS_HAVE_TIME_DATE
bool verifyPeerCertValidityWindow(WiFiClientSecure& client) {
  time_t nowSec = time(nullptr);
  if (nowSec < 1735689600L) {
    // System time not yet synced (e.g. cold boot before SNTP): chain & hostname still verified
    return true;
  }
  const mbedtls_x509_crt* crt = client.getPeerCertificate();
  if (!crt) return false;
  struct tm utc = {};
  gmtime_r(&nowSec, &utc);
  if (cmpX509TimeToUtcTm(crt->valid_from, utc) > 0) {
    hw::Hardware::log("[TLS] Peer cert not yet valid!");
    return false;
  }
  if (cmpX509TimeToUtcTm(crt->valid_to, utc) < 0) {
    hw::Hardware::log("[TLS] Peer cert expired!");
    return false;
  }
  return true;
}

}  // namespace

void NetworkClient::begin() {
  setenv("TZ", TZ_VIENNA, 1);
  tzset();
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(false);
}

std::vector<core::WifiNetwork> NetworkClient::scanNetworks() {
  hw::Hardware::log("[NET] Scanning Wi-Fi...");
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  int n = WiFi.scanNetworks(false, false);
  std::vector<core::WifiNetwork> out;
  if (n <= 0) {
    WiFi.scanDelete();
    return out;
  }
  std::map<std::string, core::WifiNetwork> best;
  for (int i = 0; i < n; ++i) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) continue;
    std::string ssid(s.c_str());
    int rssi = WiFi.RSSI(i);
    bool enc = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
    auto it = best.find(ssid);
    if (it == best.end() || rssi > it->second.rssi) {
      best[ssid] = {ssid, rssi, enc};
    }
  }
  WiFi.scanDelete();

  out.reserve(best.size());
  for (const auto& kv : best) out.push_back(kv.second);
  std::sort(out.begin(), out.end(),
            [](const core::WifiNetwork& a, const core::WifiNetwork& b) { return a.rssi > b.rssi; });
  hw::Hardware::log("[NET] Found %u unique SSIDs", static_cast<unsigned>(out.size()));
  return out;
}

void NetworkClient::startConnectAsync(const char* ssid, const char* pass) {
  if (!ssid || !ssid[0]) return;
  hw::Hardware::log("[NET] Async connect to '%s'...", ssid);
  WiFi.persistent(false);
  WiFi.mode(WIFI_STA);
  WiFi.disconnect(false, false);
  WiFi.begin(ssid, (pass && pass[0]) ? pass : nullptr);
}

bool NetworkClient::connect(const char* ssid, const char* pass, uint32_t timeoutMs) {
  if (!ssid || !ssid[0]) return false;
  startConnectAsync(ssid, pass);

  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && (millis() - start < timeoutMs)) {
    delay(80);
  }
  bool ok = (WiFi.status() == WL_CONNECTED);
  if (ok) {
    hw::Hardware::log("[NET] Connected! IP=%s RSSI=%d", WiFi.localIP().toString().c_str(), WiFi.RSSI());
  } else {
    hw::Hardware::log("[NET] Connect failed (status=%d)", static_cast<int>(WiFi.status()));
  }
  return ok;
}

void NetworkClient::disconnect() {
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
}

bool NetworkClient::eraseSdkWifiCredentials() {
  // Ensure Wi-Fi driver is initialized FIRST, switch to FLASH storage, and call esp_wifi_restore()
  // so any credentials previously stored in the ESP-IDF Wi-Fi NVS partition are provably erased!
  if (!WiFi.mode(WIFI_STA)) {
    hw::Hardware::log("[NET] Failed to init STA mode for Wi-Fi NVS erase");
    return false;
  }
  esp_err_t stErr = esp_wifi_set_storage(WIFI_STORAGE_FLASH);
  esp_err_t rstErr = esp_wifi_restore();
  esp_wifi_set_storage(WIFI_STORAGE_RAM);
  WiFi.persistent(false);
  WiFi.disconnect(true, false);
  WiFi.mode(WIFI_OFF);
  hw::Hardware::log("[NET] Erased SDK Wi-Fi NVS (setStorage=%d, restore=%d)",
                    static_cast<int>(stErr), static_cast<int>(rstErr));
  return (stErr == ESP_OK && rstErr == ESP_OK);
}

bool NetworkClient::isConnected() const { return WiFi.status() == WL_CONNECTED; }

void NetworkClient::fillTelemetry(core::DeviceTelemetry& tel) const {
  tel.wifiConnected = isConnected();
  tel.wifiRssi = tel.wifiConnected ? WiFi.RSSI() : -100;
  tel.ipAddr = tel.wifiConnected ? std::string(WiFi.localIP().toString().c_str()) : "";
  tel.macAddr = std::string(WiFi.macAddress().c_str());
}

void NetworkClient::startTimeSyncAsync() {
  if (!isConnected()) return;
  sntp_set_sync_status(SNTP_SYNC_STATUS_RESET);
  configTzTime(TZ_VIENNA, "at.pool.ntp.org", "pool.ntp.org", "time.cloudflare.com");
}

bool NetworkClient::pollTimeSync(hw::Hardware& hw) {
  if (sntp_get_sync_status() != SNTP_SYNC_STATUS_COMPLETED) return false;
  time_t nowSec = time(nullptr);
  if (nowSec < 1735689600L) return false;
  hw.writeRtcEpoch(static_cast<int64_t>(nowSec));
  timeSynced_ = true;
  struct tm tmNow = {};
  localtime_r(&nowSec, &tmNow);
  hw::Hardware::log("[NET] SNTP verified & RTC synced: %04d-%02d-%02d %02d:%02d",
                    tmNow.tm_year + 1900, tmNow.tm_mon + 1, tmNow.tm_mday,
                    tmNow.tm_hour, tmNow.tm_min);
  return true;
}

bool NetworkClient::syncTime(hw::Hardware& hw) {
  if (!isConnected()) return false;
  startTimeSyncAsync();

  uint32_t start = millis();
  while (millis() - start < 5000) {
    if (pollTimeSync(hw)) return true;
    delay(100);
  }
  hw::Hardware::log("[NET] SNTP sync did not complete in time");
  return false;
}

bool NetworkClient::getLocalTime(hw::Hardware& hw, int64_t& outEpochSec, char outHHMM[8],
                                 int& outMinutesFromMidnight) {
  time_t nowSec = time(nullptr);
  if (nowSec < 1735689600L) {
    int64_t rtcEp = 0;
    if (hw.readRtcEpoch(rtcEp) && rtcEp >= 1735689600LL) {
      struct timeval tv = {static_cast<time_t>(rtcEp), 0};
      settimeofday(&tv, nullptr);
      nowSec = static_cast<time_t>(rtcEp);
    } else {
      outEpochSec = 0;
      std::strcpy(outHHMM, "--:--");
      outMinutesFromMidnight = -1;
      return false;
    }
  }
  struct tm tmLocal = {};
  localtime_r(&nowSec, &tmLocal);
  outEpochSec = static_cast<int64_t>(nowSec);
  std::snprintf(outHHMM, 8, "%02d:%02d", tmLocal.tm_hour, tmLocal.tm_min);
  outMinutesFromMidnight = tmLocal.tm_hour * 60 + tmLocal.tm_min;
  return true;
}

bool NetworkClient::isAllowedHttpsUrl(const std::string& url) {
  return url.rfind("https://www.wienerlinien.at/", 0) == 0 ||
         url.rfind("https://data.wien.gv.at/", 0) == 0 ||
         url.rfind("https://fahrplan.oebb.at/", 0) == 0;
}

std::string NetworkClient::resolveRedirectUrl(const std::string& baseUrl, const std::string& location) {
  if (location.rfind("https://", 0) == 0 || location.rfind("http://", 0) == 0) {
    return location;
  }
  size_t schemeEnd = baseUrl.find("://");
  if (schemeEnd == std::string::npos || location.empty()) return location;

  size_t pathStart = baseUrl.find('/', schemeEnd + 3);
  std::string origin = (pathStart == std::string::npos) ? baseUrl : baseUrl.substr(0, pathStart);
  if (location[0] == '/') {
    return origin + location;
  }
  // Path-relative redirect (e.g. "next.csv") resolved against baseUrl's directory
  size_t qPos = baseUrl.find('?', schemeEnd + 3);
  std::string noQuery = (qPos == std::string::npos) ? baseUrl : baseUrl.substr(0, qPos);
  size_t lastSlash = noQuery.rfind('/');
  if (lastSlash != std::string::npos && lastSlash >= schemeEnd + 3) {
    return noQuery.substr(0, lastSlash + 1) + location;
  }
  return origin + "/" + location;
}

bool NetworkClient::downloadToPsram(const char* url, size_t maxBytes, char*& outBuf, size_t& outLen,
                                    uint32_t timeoutMs, int64_t* outServerEpoch) {
  outBuf = nullptr;
  outLen = 0;
  if (outServerEpoch) *outServerEpoch = 0;
  if (!url) return false;

  std::string currentUrl(url);
  for (int hop = 0; hop < 3; ++hop) {
    if (!isAllowedHttpsUrl(currentUrl)) {
      hw::Hardware::log("[NET] Blocked disallowed URL: %s", currentUrl.c_str());
      return false;
    }

    WiFiClientSecure client;
    client.setCACert(ROOT_CA_BUNDLE_PEM);
    client.setTimeout(std::max<uint32_t>(3, timeoutMs / 1000));

    HTTPClient http;
    http.setConnectTimeout(static_cast<int32_t>(std::min<uint32_t>(timeoutMs, 4000)));
    http.setTimeout(static_cast<uint16_t>(std::min<uint32_t>(timeoutMs, 60000)));
    http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
    if (!http.begin(client, currentUrl.c_str())) {
      hw::Hardware::log("[NET] HTTP begin failed: %s", currentUrl.c_str());
      return false;
    }
    http.addHeader("Accept", "application/json, text/csv, */*");
    http.addHeader("User-Agent", "Offimonitor/1.1");
    if (outServerEpoch) {
      static const char* DATE_HDRS[] = {"Date"};
      http.collectHeaders(DATE_HDRS, 1);
    }

    int code = http.GET();
    if (!verifyPeerCertValidityWindow(client)) {
      http.end();
      return false;
    }

    if (outServerEpoch && http.hasHeader("Date")) {
      String dateHdr = http.header("Date");
      int64_t srvEp = 0;
      if (core::OebbParser::parseHttpDate(dateHdr.c_str(), srvEp) && srvEp >= 1735689600LL) {
        *outServerEpoch = srvEp;
      }
    }

    if (code == HTTP_CODE_MOVED_PERMANENTLY || code == HTTP_CODE_FOUND ||
        code == HTTP_CODE_SEE_OTHER || code == HTTP_CODE_TEMPORARY_REDIRECT ||
        code == HTTP_CODE_PERMANENT_REDIRECT) {
      String loc = http.getLocation();
      http.end();
      if (loc.length() == 0) return false;
      currentUrl = resolveRedirectUrl(currentUrl, std::string(loc.c_str()));
      continue;
    }

    if (code != HTTP_CODE_OK) {
      hw::Hardware::log("[NET] HTTP GET %d for %s", code, currentUrl.c_str());
      http.end();
      return false;
    }

    int contentLen = http.getSize();
    if (contentLen > 0 && static_cast<size_t>(contentLen) > maxBytes) {
      hw::Hardware::log("[NET] Response too large: %d > %u", contentLen, static_cast<unsigned>(maxBytes));
      http.end();
      return false;
    }

    size_t initialCap = (contentLen > 0) ? (static_cast<size_t>(contentLen) + 64) : 32768;
    PsramStreamSink sink(maxBytes, initialCap);
    int written = http.writeToStream(&sink);
    http.end();

    if (written <= 0 || sink.overflowed() || sink.size() == 0) {
      hw::Hardware::log("[NET] HTTP body read failed (written=%d, size=%u)",
                        written, static_cast<unsigned>(sink.size()));
      return false;
    }
    if (contentLen > 0 && sink.size() != static_cast<size_t>(contentLen)) {
      hw::Hardware::log("[NET] Truncated HTTP body: got %u / expected %d",
                        static_cast<unsigned>(sink.size()), contentLen);
      return false;
    }

    outLen = sink.size();
    outBuf = sink.releaseBuffer();
    return outBuf != nullptr;
  }

  hw::Hardware::log("[NET] Too many redirects");
  return false;
}

core::DepartureModel NetworkClient::fetchDepartures(const core::AppConfig& cfg, hw::Hardware& hw) {
  core::DepartureModel model;
  int64_t nowEpoch = 0;
  char nowHHMM[8] = "--:--";
  int minOfDay = -1;
  getLocalTime(hw, nowEpoch, nowHHMM, minOfDay);
  model.updatedStr = nowHHMM;

  if (!isConnected()) {
    model.error = core::tr(cfg.lang, core::Str::WifiOffline);
    return model;
  }
  if (cfg.lineCount == 0) {
    model.error = core::tr(cfg.lang, core::Str::StopsNeedOne);
    return model;
  }

  const uint8_t nLines = std::min<uint8_t>(cfg.lineCount, core::MAX_SELECTED_LINES);
  bool hasWl = false;
  bool hasOebb = false;
  for (uint8_t i = 0; i < nLines; ++i) {
    if (cfg.lines[i].provider == core::Provider::Oebb) {
      hasOebb = true;
    } else {
      hasWl = true;
    }
  }

  // 1. Fetch Wiener Linien (single batched HTTPS GET)
  core::DepartureModel wlModel;
  bool wlOk = false;
  int64_t refEpoch = nowEpoch;
  if (hasWl) {
    std::string url = core::WienerLinienParser::buildMonitorUrl(cfg);
    if (!url.empty()) {
      hw::Hardware::log("[API] GET %s (freeHeap=%u KB)", url.c_str(),
                        static_cast<unsigned>(ESP.getFreeHeap() / 1024));
      char* json = nullptr;
      size_t len = 0;
      int64_t wlServerEpoch = 0;
      if (downloadToPsram(url.c_str(), MAX_MONITOR_JSON_BYTES, json, len, 5000, &wlServerEpoch)) {
        hw::Hardware::log("[API] WL received %u bytes", static_cast<unsigned>(len));
        if (wlServerEpoch >= 1735689600LL) {
          refEpoch = wlServerEpoch;
        }
        wlModel = core::WienerLinienParser::parseResponse(json, len, cfg, refEpoch,
                                                          (refEpoch > 0) ? nowHHMM : nullptr);
        core::psramFree(json);
        wlOk = wlModel.ok;
      } else {
        wlModel.error = core::tr(cfg.lang, core::Str::NoData);
      }
    }
  }

  // 2. Fetch ÖBB Scotty boards (deduplicated by exact URL, bounded by overall 12s time budget)
  struct OebbFetchResult {
    bool ok = false;
    bool anyPlanned = false;
    core::DepartureRow row;
  };
  std::vector<OebbFetchResult> oebbResults(nLines);
  bool anyOebbOk = false;

  if (hasOebb) {
    struct CachedBody {
      std::string url;
      char* buf = nullptr;
      size_t len = 0;
      int64_t serverEpoch = 0;
      bool ok = false;
    };
    std::vector<CachedBody> cache;
    cache.reserve(nLines);

    constexpr uint32_t OEBB_TOTAL_BUDGET_MS = 12000;
    const uint32_t oebbStartMs = millis();
    const int maxJ = cfg.lowPowerMode ? 24 : 20;
    for (uint8_t i = 0; i < nLines; ++i) {
      const auto& sel = cfg.lines[i];
      if (sel.provider != core::Provider::Oebb) continue;

      std::string url = core::OebbParser::buildBoardUrl(sel, maxJ);
      if (url.empty()) continue;

      CachedBody* entry = nullptr;
      for (auto& c : cache) {
        if (c.url == url) {
          entry = &c;
          break;
        }
      }
      if (!entry) {
        CachedBody cb;
        cb.url = url;
        uint32_t elapsed = millis() - oebbStartMs;
        if (elapsed < OEBB_TOTAL_BUDGET_MS) {
          uint32_t remMs = OEBB_TOTAL_BUDGET_MS - elapsed;
          uint32_t reqTimeout = std::min<uint32_t>(7000, std::max<uint32_t>(2500, remMs));
          hw::Hardware::log("[API] GET %s", url.c_str());
          cb.ok = downloadToPsram(url.c_str(), MAX_OEBB_JSON_BYTES, cb.buf, cb.len,
                                  reqTimeout, &cb.serverEpoch);
          if (cb.ok) {
            hw::Hardware::log("[API] ÖBB received %u bytes", static_cast<unsigned>(cb.len));
          }
        } else {
          hw::Hardware::log("[API] ÖBB time budget exceeded, skipping %s", url.c_str());
        }
        cache.push_back(std::move(cb));
        entry = &cache.back();
      }

      if (entry->ok && entry->buf) {
        // Prefer server-authoritative clock (WL or ÖBB HTTP Date) so RTC drift or cold boot
        // without NTP cannot skew countdowns or break walkMinutes filtering.
        int64_t oebbRef = (refEpoch >= 1735689600LL) ? refEpoch : 0;
        if (entry->serverEpoch >= 1735689600LL) {
          oebbRef = entry->serverEpoch;
          if (refEpoch < 1735689600LL) {
            refEpoch = entry->serverEpoch;
          }
        }
        bool planned = false;
        if (core::OebbParser::parseBoard(entry->buf, entry->len, sel, cfg, oebbRef,
                                         oebbResults[i].row, planned)) {
          oebbResults[i].ok = true;
          oebbResults[i].anyPlanned = planned;
          anyOebbOk = true;
        }
      }
    }

    for (auto& c : cache) {
      core::psramFree(c.buf);
    }
  }

  // 3. Merge rows in exact user-configured order
  if (!wlOk && !anyOebbOk) {
    model.error = !wlModel.error.empty() ? wlModel.error : core::tr(cfg.lang, core::Str::NoData);
    return model;
  }

  if (wlOk && !wlModel.updatedStr.empty() && wlModel.updatedStr != "--:--") {
    model.updatedStr = wlModel.updatedStr;
  } else if (refEpoch >= 1735689600LL) {
    char srvHHMM[8] = {0};
    core::OebbParser::formatViennaHHMM(refEpoch, srvHHMM);
    model.updatedStr = srvHHMM;
  }
  model.alerts = std::move(wlModel.alerts);
  model.anyPlanned = wlModel.anyPlanned;
  model.rows.reserve(nLines);

  size_t wlIdx = 0;
  for (uint8_t i = 0; i < nLines; ++i) {
    const auto& sel = cfg.lines[i];
    if (sel.provider == core::Provider::Oebb) {
      if (oebbResults[i].ok) {
        if (oebbResults[i].anyPlanned) model.anyPlanned = true;
        model.rows.push_back(std::move(oebbResults[i].row));
      } else {
        core::DepartureRow failRow;
        failRow.provider = core::Provider::Oebb;
        failRow.rbl = sel.rbl;
        failRow.dirEva = sel.dirEva;
        failRow.line = sel.line[0] ? sel.line : "S";
        failRow.stopName = sel.stopName;
        failRow.towards = sel.terminus;
        failRow.fetchFailed = true;
        model.rows.push_back(std::move(failRow));
      }
    } else {
      if (wlOk && wlIdx < wlModel.rows.size()) {
        model.rows.push_back(std::move(wlModel.rows[wlIdx++]));
      } else {
        core::DepartureRow failRow;
        failRow.provider = core::Provider::WienerLinien;
        failRow.rbl = sel.rbl;
        failRow.line = sel.line;
        failRow.stopName = sel.stopName;
        failRow.towards = core::WienerLinienParser::cleanTowards(sel.terminus);
        failRow.fetchFailed = true;
        model.rows.push_back(std::move(failRow));
      }
    }
  }

  model.ok = true;
  return model;
}

bool NetworkClient::updateStationDatabase(hw::Hardware& hw, core::StationCatalog& catalog) {
  if (!isConnected()) return false;

  hw::Hardware::log("[DB] Downloading Wiener Linien OGD CSVs (OTA, freeHeap=%u KB, freePsram=%u KB)...",
                    static_cast<unsigned>(ESP.getFreeHeap() / 1024),
                    static_cast<unsigned>(ESP.getFreePsram() / 1024));

  // Download ALL 3 CSVs FIRST before ever touching LittleFS (so a failed download never formats!)
  char *hBuf = nullptr, *lBuf = nullptr, *sBuf = nullptr;
  size_t hLen = 0, lLen = 0, sLen = 0;

  if (!downloadToPsram("https://data.wien.gv.at/csv/wienerlinien-ogd-haltestellen.csv",
                       MAX_HALTESTELLEN_CSV_BYTES, hBuf, hLen) ||
      !downloadToPsram("https://data.wien.gv.at/csv/wienerlinien-ogd-linien.csv",
                       MAX_LINIEN_CSV_BYTES, lBuf, lLen) ||
      !downloadToPsram("https://data.wien.gv.at/csv/wienerlinien-ogd-steige.csv",
                       MAX_STEIGE_CSV_BYTES, sBuf, sLen)) {
    core::psramFree(hBuf);
    core::psramFree(lBuf);
    core::psramFree(sBuf);
    return false;
  }

  time_t nowSec = time(nullptr);
  struct tm tml = {};
  localtime_r(&nowSec, &tml);
  char dateBuf[16];
  if (nowSec >= 1735689600L) {
    std::snprintf(dateBuf, sizeof(dateBuf), "%04d-%02d-%02d",
                  tml.tm_year + 1900, tml.tm_mon + 1, tml.tm_mday);
  } else {
    std::strcpy(dateBuf, "ota");
  }

  // Require at least 95% of current WL catalog if already loaded, or 1500 stops / 5200 entries baseline
  int minStops = std::max(1500, static_cast<int>(catalog.wlStopCount() * 95 / 100));
  int minEntries = std::max(5200, static_cast<int>(catalog.wlEntryCount() * 95 / 100));

  // Build TSV into PSRAM sink FIRST so even a corrupt/partial CSV never touches flash
  PsramStreamSink tsvSink(1024 * 1024, 300 * 1024);
  int builtStops = 0, builtEntries = 0;
  bool built = core::StationDbBuilder::buildTsv(
      hBuf, hLen, lBuf, lLen, sBuf, sLen, dateBuf,
      [&](const std::string& line) -> bool {
        return tsvSink.write(reinterpret_cast<const uint8_t*>(line.data()), line.size()) == line.size();
      },
      &builtStops, &builtEntries, minStops, minEntries);

  core::psramFree(hBuf);
  core::psramFree(lBuf);
  core::psramFree(sBuf);

  if (!built || tsvSink.overflowed() || tsvSink.size() == 0) {
    hw::Hardware::log("[DB] OTA build validation failed (stops=%d, entries=%d)",
                      builtStops, builtEntries);
    return false;
  }

  char* tsvData = tsvSink.releaseBuffer();
  size_t tsvLen = tsvSink.size();

  // Validate parsed candidate catalog directly from PSRAM BEFORE touching LittleFS!
  uint16_t expectedWlStops = 0;
  uint32_t expectedWlEntries = 0;
  {
    core::StationCatalog candidate;
    if (!candidate.loadFromBuffer(tsvData, tsvLen) ||
        candidate.stopCount() < static_cast<uint16_t>(minStops) ||
        candidate.entryCount() < static_cast<uint32_t>(minEntries)) {
      core::psramFree(tsvData);
      hw::Hardware::log("[DB] Candidate catalog validation failed — flash untouched");
      return false;
    }
    expectedWlStops = candidate.stopCount();
    expectedWlEntries = candidate.entryCount();
  }  // Free candidate PSRAM before flash write & readback

  // Only NOW ensure LittleFS is writable and perform atomic write + rename
  if (!hw.ensureLittleFsWritable()) {
    core::psramFree(tsvData);
    return false;
  }

  File f = LittleFS.open("/stations.tmp", "w");
  if (!f) {
    core::psramFree(tsvData);
    return false;
  }
  size_t written = f.write(reinterpret_cast<const uint8_t*>(tsvData), tsvLen);
  f.flush();
  f.close();
  core::psramFree(tsvData);

  if (written != tsvLen) {
    LittleFS.remove("/stations.tmp");
    hw::Hardware::log("[DB] Short flash write (%u / %u)",
                      static_cast<unsigned>(written), static_cast<unsigned>(tsvLen));
    return false;
  }

  // Verify on-flash file integrity before atomic rename
  {
    core::StationCatalog flashCheck;
    if (!flashCheck.loadFromFile("/stations.tmp") ||
        flashCheck.stopCount() != expectedWlStops ||
        flashCheck.entryCount() != expectedWlEntries) {
      LittleFS.remove("/stations.tmp");
      hw::Hardware::log("[DB] Flash readback check failed — keeping old /stations.tsv");
      return false;
    }
  }  // Free flashCheck PSRAM before loading final merged catalog

  if (!LittleFS.rename("/stations.tmp", "/stations.tsv")) {
    LittleFS.remove("/stations.tmp");
    hw::Hardware::log("[DB] Atomic rename /stations.tmp -> /stations.tsv failed!");
    return false;
  }

  // Reload merged catalog so /oebb_stations.tsv stays merged after a Wiener Linien OTA DB update
  core::StationCatalog merged;
  if (merged.loadMergedFromFiles("/stations.tsv", "/oebb_stations.tsv")) {
    catalog.swap(merged);
  } else if (merged.loadFromFile("/stations.tsv")) {
    catalog.swap(merged);
  }
  hw::Hardware::log("[DB] OTA updated station DB: OK (%u stops, %u entries, oebb=%u, v=%s, minHeap=%u KB)",
                    catalog.stopCount(), catalog.entryCount(), catalog.oebbEntryCount(),
                    catalog.version().c_str(), static_cast<unsigned>(ESP.getMinFreeHeap() / 1024));
  return true;
}

}  // namespace app
