#include "app/AppController.h"

#include <Arduino.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "app/ConfigStore.h"
#include "core/I18n.h"

namespace app {

namespace {
constexpr uint32_t LOW_POWER_REFRESH_SEC = 1800;  // 30 minutes
constexpr uint32_t LOW_POWER_IDLE_SLEEP_MS = 45000;
constexpr int FULL_REFRESH_EVERY_N_PARTIALS = 10;
}  // namespace

bool AppController::isOnboardingState(State s) const {
  return s >= State::OnboardWelcome && s <= State::OnboardDone;
}

void AppController::refreshTelemetry(bool force) {
  uint32_t now = millis();
  if (force || lastTelemetryMs_ == 0 || (now - lastTelemetryMs_ >= 10000)) {
    hw_.readTelemetry(tel_);
    lastTelemetryMs_ = now;
  } else {
    // Always read GPIO9 USB power live (< 1 us) so USB plug/unplug is never stale in Settings!
    tel_.usbPower = hw_.isUsbPowered();
  }
  net_.fillTelemetry(tel_);
  tel_.dbVersion = catalog_.version();
  tel_.dbStops = catalog_.stopCount();
  tel_.dbEntries = catalog_.entryCount();
  tel_.dbOebbEntries = catalog_.oebbEntryCount();
}

bool AppController::saveConfigOrWarn() {
  if (ConfigStore::save(cfg_)) {
    return true;
  }
  hw::Hardware::log("[CFG] ERROR: ConfigStore::save() failed!");
  statusBanner_ = core::tr(cfg_.lang, core::Str::SaveFailed);
  return false;
}

uint32_t AppController::computeLowPowerSleepSeconds() {
  int64_t ep = 0;
  char hhmm[8] = {0};
  int minOfDay = -1;
  if (!net_.getLocalTime(hw_, ep, hhmm, minOfDay)) {
    return LOW_POWER_REFRESH_SEC;
  }
  if (cfg_.quietEnabled) {
    uint32_t untilBoundary = core::secondsUntilQuietChange(cfg_, ep);
    if (core::isQuietNow(cfg_, minOfDay)) {
      return std::max<uint32_t>(5, untilBoundary);
    }
    // Always clamp 30-min wake timer if quiet hours start sooner (even if <= 60s away!)
    if (untilBoundary > 0 && untilBoundary < LOW_POWER_REFRESH_SEC) {
      return std::max<uint32_t>(5, untilBoundary);
    }
  }
  return LOW_POWER_REFRESH_SEC;
}

void AppController::performFactoryReset() {
  hw::Hardware::log("[SYS] Performing factory reset (NVS + SDK Wi-Fi)...");
  bool cfgOk = ConfigStore::factoryReset();
  bool wifiOk = net_.eraseSdkWifiCredentials();
  if (!cfgOk || !wifiOk) {
    hw::Hardware::log("[SYS] Factory reset partial error (cfg=%d, wifi=%d)",
                      cfgOk ? 1 : 0, wifiOk ? 1 : 0);
    statusBanner_ = core::tr(cfg_.lang, core::Str::SaveFailed);
    enterState(State::SettingsMenu, true);
    return;
  }
  hw_.waitDisplayIdle(10000);
  delay(80);
  ESP.restart();
}

void AppController::begin() {
  hw_.begin();
  net_.begin();

  ConfigStore::load(cfg_);
  canvas_.setOrientation(cfg_.orientation);

  if (hw_.littleFsOk() && catalog_.loadMergedFromFiles("/stations.tsv", "/oebb_stations.tsv")) {
    hw::Hardware::log("[APP] Station catalog loaded: %u stops, %u entries (oebb=%u, v=%s)",
                      catalog_.stopCount(), catalog_.entryCount(), catalog_.oebbEntryCount(),
                      catalog_.version().c_str());
    // Reconcile selected lines on boot too (self-heals after power loss between OTA rename & NVS save)
    if (cfg_.lineCount > 0) {
      int migrated = 0, missing = 0;
      bool metaUpdated = false;
      catalog_.reconcileSelectedLines(cfg_, migrated, missing, &metaUpdated);
      if (migrated > 0 || metaUpdated) {
        saveConfigOrWarn();
      }
    }
  } else {
    hw::Hardware::log("[APP] WARNING: /stations.tsv missing or unreadable!");
  }

  refreshTelemetry(true);
  hw::Hardware::log("[APP] Onboarded=%d | SSID='%s' | Lines=%u | LowPower=%d | Batt=%d%% (%dmV) USB=%d",
                    cfg_.onboarded ? 1 : 0, cfg_.wifiSsid, cfg_.lineCount, cfg_.lowPowerMode ? 1 : 0,
                    tel_.batteryPct, tel_.voltageMv, tel_.usbPower ? 1 : 0);

  lastInteractionMs_ = millis();

  if (!cfg_.onboarded || cfg_.lineCount == 0) {
    enterState(State::OnboardWelcome, true);
    return;
  }

  state_ = State::MainDepartures;
  interactiveWake_ = (hw_.wakeReason() == hw::WakeReason::ButtonAi);

  // Check if we woke into quiet hours on timer
  if (cfg_.quietEnabled && !interactiveWake_) {
    int64_t ep = 0;
    char hhmm[8] = {0};
    int minOfDay = -1;
    if (net_.getLocalTime(hw_, ep, hhmm, minOfDay) && core::isQuietNow(cfg_, minOfDay)) {
      uint32_t sleepSec = std::max<uint32_t>(5, core::secondsUntilQuietChange(cfg_, ep));
      hw::Hardware::log("[APP] Quiet hours active (%s), sleeping %u s", hhmm, sleepSec);
      ui::Screens::renderQuietScreen(canvas_, cfg_, tel_, false);
      hw_.flushFull(canvas_);
      if (hw_.enterDeepSleep(sleepSec)) {
        return;
      }
      // Deep sleep aborted (AI button held) -> fall through into interactive MainDepartures!
      interactiveWake_ = true;
    }
  }

  // Single Wi-Fi connect attempt at boot (for timer wakes we wait briefly; interactive wakes can also run async)
  if (cfg_.wifiSsid[0]) {
    if (net_.connect(cfg_.wifiSsid, cfg_.wifiPass, 8000)) {
      wasWifiConnected_ = true;
      net_.syncTime(hw_);
      wifiBackoffMs_ = 15000;
      wifiNextRetryMs_ = 0;
    } else {
      wasWifiConnected_ = false;
      wifiNextRetryMs_ = millis() + wifiBackoffMs_;
    }
  }
  doFetchAndRenderDepartures(true, false);

  if (cfg_.lowPowerMode && !interactiveWake_) {
    int64_t ep = 0;
    char hhmm[8] = {0};
    int minOfDay = -1;
    uint32_t sleepSec = computeLowPowerSleepSeconds();
    if (cfg_.quietEnabled && net_.getLocalTime(hw_, ep, hhmm, minOfDay) &&
        core::isQuietNow(cfg_, minOfDay)) {
      ui::Screens::renderQuietScreen(canvas_, cfg_, tel_, false);
      hw_.flushFull(canvas_);
    }
    net_.disconnect();
    hw_.enterDeepSleep(sleepSec);
  }
}

void AppController::enterState(State next, bool fullRefresh) {
  state_ = next;
  lastInteractionMs_ = millis();
  awaitingScreenDraw_ = true;

  if (next == State::OnboardStopSearch || next == State::SettingsStopSearch) {
    kb_.begin(ui::KbMode::StationSearch, cfg_.lang, "", "", "");
    kb_.setSearchResults(catalog_.searchStops("", 6));
  } else if (next == State::OnboardWifiManualSsid || next == State::SettingsWifiManualSsid) {
    kb_.begin(ui::KbMode::Text, cfg_.lang, core::tr(cfg_.lang, core::Str::WifiEnterSsid), "", "",
              core::tr(cfg_.lang, core::Str::Next));
  } else if (next == State::OnboardWifiPassword || next == State::SettingsWifiPassword) {
    std::string sub = std::string("SSID: ") + pendingSsid_;
    kb_.begin(ui::KbMode::Password, cfg_.lang, core::tr(cfg_.lang, core::Str::WifiEnterPass), sub,
              "", core::tr(cfg_.lang, core::Str::Done));
  }

  renderCurrent(fullRefresh);
  hw_.flushTouchBuffer();
}

void AppController::renderCurrent(bool fullRefresh) {
  canvas_.setOrientation(cfg_.orientation);
  refreshTelemetry(state_ == State::SettingsStatus || state_ == State::MainDepartures);

  // First draw after cold boot/wake is always a crisp full refresh
  if (!hasRenderedOnce_) {
    fullRefresh = true;
    hasRenderedOnce_ = true;
  }

  switch (state_) {
    case State::OnboardWelcome:
      ui::Screens::renderWelcome(canvas_, cfg_, taps_);
      break;
    case State::OnboardWifiScan:
      ui::Screens::renderWifiList(canvas_, cfg_, scannedNets_, listPage_, true, statusBanner_, taps_);
      break;
    case State::SettingsWifiScan:
      ui::Screens::renderWifiList(canvas_, cfg_, scannedNets_, listPage_, false, statusBanner_, taps_);
      break;
    case State::OnboardWifiManualSsid:
    case State::SettingsWifiManualSsid:
    case State::OnboardWifiPassword:
    case State::SettingsWifiPassword:
    case State::OnboardStopSearch:
    case State::SettingsStopSearch:
      kb_.render(canvas_);
      break;
    case State::OnboardWifiConnectFail:
    case State::SettingsWifiConnectFail:
      ui::Screens::renderBusyStatus(canvas_, cfg_, pendingSsid_,
                                    core::tr(cfg_.lang, core::Str::WifiFailed), true, taps_);
      break;
    case State::OnboardStopsOverview:
      ui::Screens::renderStopsOverview(canvas_, cfg_, true, catalog_.isLoaded(), statusBanner_, taps_);
      break;
    case State::SettingsStopsOverview:
      ui::Screens::renderStopsOverview(canvas_, cfg_, false, catalog_.isLoaded(), statusBanner_, taps_);
      break;
    case State::OnboardLinePicker:
    case State::SettingsLinePicker:
      ui::Screens::renderLinePicker(canvas_, cfg_, pickedStopName_, pickedPlatforms_, listPage_, taps_);
      break;
    case State::OnboardDone:
      ui::Screens::renderOnboardingDone(canvas_, cfg_, taps_);
      break;
    case State::MainDepartures:
      ui::Screens::renderDepartures(canvas_, cfg_, departures_, tel_, mainPage_, taps_);
      break;
    case State::DisruptionOverlay:
      ui::Screens::renderDisruptionOverlay(canvas_, cfg_, departures_.alerts, alertPage_,
                                           alertTotalPages_, taps_);
      break;
    case State::SettingsMenu:
      ui::Screens::renderSettingsMenu(canvas_, cfg_, tel_, taps_);
      break;
    case State::SettingsDisplay:
      ui::Screens::renderDisplaySettings(canvas_, cfg_, taps_);
      break;
    case State::SettingsPower:
      ui::Screens::renderPowerSettings(canvas_, cfg_, taps_);
      break;
    case State::SettingsStatus:
      ui::Screens::renderDeviceStatus(canvas_, cfg_, tel_, taps_);
      break;
    case State::SettingsAbout:
      ui::Screens::renderAbout(canvas_, cfg_, taps_);
      break;
    case State::SettingsResetConfirm:
      ui::Screens::renderFactoryReset(canvas_, cfg_, taps_);
      break;
  }

  if (fullRefresh) {
    hw_.flushFull(canvas_);
  } else {
    hw_.flushPartial(canvas_, {0, 0, canvas_.width(), canvas_.height()});
  }
}

void AppController::doWifiScan(bool onboarding) {
  statusBanner_.clear();
  listPage_ = 0;
  ui::Screens::renderBusyStatus(canvas_, cfg_, core::tr(cfg_.lang, core::Str::WifiTitle),
                                core::tr(cfg_.lang, core::Str::WifiScanning), false, taps_);
  hw_.flushPartial(canvas_, {0, 0, canvas_.width(), canvas_.height()}, false);
  hw_.waitDisplayIdle(2500);

  scannedNets_ = net_.scanNetworks();
  enterState(onboarding ? State::OnboardWifiScan : State::SettingsWifiScan, false);
}

void AppController::doWifiConnect(const std::string& ssid, const std::string& pass, bool onboarding) {
  pendingSsid_ = ssid;
  ui::Screens::renderBusyStatus(canvas_, cfg_, ssid,
                                core::tr(cfg_.lang, core::Str::WifiConnecting), false, taps_);
  hw_.flushPartial(canvas_, {0, 0, canvas_.width(), canvas_.height()}, false);
  hw_.waitDisplayIdle(2500);

  if (net_.connect(ssid.c_str(), pass.c_str(), 12000)) {
    std::strncpy(cfg_.wifiSsid, ssid.c_str(), sizeof(cfg_.wifiSsid) - 1);
    cfg_.wifiSsid[sizeof(cfg_.wifiSsid) - 1] = '\0';
    std::strncpy(cfg_.wifiPass, pass.c_str(), sizeof(cfg_.wifiPass) - 1);
    cfg_.wifiPass[sizeof(cfg_.wifiPass) - 1] = '\0';
    bool saved = saveConfigOrWarn();
    wasWifiConnected_ = true;
    net_.startTimeSyncAsync();
    wifiBackoffMs_ = 15000;
    wifiNextRetryMs_ = 0;

    if (saved) statusBanner_.clear();
    if (onboarding) {
      if (!catalog_.isLoaded() || cfg_.lineCount > 0) {
        enterState(State::OnboardStopsOverview, false);
      } else {
        enterState(State::OnboardStopSearch, false);
      }
    } else {
      enterState(State::SettingsMenu, false);
    }
  } else {
    enterState(onboarding ? State::OnboardWifiConnectFail : State::SettingsWifiConnectFail, false);
  }
}

void AppController::doFetchAndRenderDepartures(bool fullRefresh, bool allowReconnect) {
  if (allowReconnect && !net_.isConnected() && cfg_.wifiSsid[0]) {
    if (!wifiAsyncConnecting_ && millis() >= wifiNextRetryMs_) {
      net_.startConnectAsync(cfg_.wifiSsid, cfg_.wifiPass);
      wifiAsyncConnecting_ = true;
      wifiAsyncStartMs_ = millis();
    }
    // Non-blocking: render offline state immediately without blocking UI input!
    if (!net_.isConnected()) {
      departures_ = net_.fetchDepartures(cfg_, hw_);
      lastRefreshMs_ = millis();
      renderCurrent(fullRefresh);
      return;
    }
  }
  departures_ = net_.fetchDepartures(cfg_, hw_);
  lastRefreshMs_ = millis();

  if (fullRefresh || mainPartialUpdates_ >= FULL_REFRESH_EVERY_N_PARTIALS) {
    mainPartialUpdates_ = 0;
    renderCurrent(true);
  } else {
    ++mainPartialUpdates_;
    renderCurrent(false);
  }
}

void AppController::doUpdateStationDb(bool onboarding) {
  ui::Screens::renderBusyStatus(canvas_, cfg_, core::tr(cfg_.lang, core::Str::StopsTitle),
                                core::tr(cfg_.lang, core::Str::StopsUpdatingDb), false, taps_);
  hw_.flushPartial(canvas_, {0, 0, canvas_.width(), canvas_.height()}, false);
  hw_.waitDisplayIdle(2500);

  if (!net_.isConnected() && cfg_.wifiSsid[0]) {
    net_.connect(cfg_.wifiSsid, cfg_.wifiPass, 10000);
  }
  bool ok = net_.updateStationDatabase(hw_, catalog_);
  if (ok) {
    int migrated = 0, missing = 0;
    bool metaUpdated = false;
    catalog_.reconcileSelectedLines(cfg_, migrated, missing, &metaUpdated);
    bool saveOk = true;
    if (migrated > 0 || metaUpdated) {
      saveOk = saveConfigOrWarn();
    }
    if (saveOk) {
      if (missing > 0) {
        statusBanner_ = core::tr(cfg_.lang, core::Str::RblMissingHint);
      } else if (migrated > 0) {
        statusBanner_ = core::tr(cfg_.lang, core::Str::RblUpdatedHint);
      } else {
        statusBanner_ = core::tr(cfg_.lang, core::Str::StopsUpdateOk);
      }
    }
  } else {
    statusBanner_ = core::tr(cfg_.lang, core::Str::StopsUpdateFail);
  }
  enterState(onboarding ? State::OnboardStopsOverview : State::SettingsStopsOverview, false);
}

void AppController::addOrRemovePlatform(const core::PlatformInfo& p) {
  for (uint8_t i = 0; i < cfg_.lineCount; ++i) {
    if (core::isSameSelectionKey(cfg_.lines[i], p.provider, p.rbl, p.line, p.dirEva, p.productsMask)) {
      for (uint8_t j = i; j + 1 < cfg_.lineCount; ++j) {
        cfg_.lines[j] = cfg_.lines[j + 1];
      }
      --cfg_.lineCount;
      saveConfigOrWarn();
      return;
    }
  }
  if (cfg_.lineCount < core::MAX_SELECTED_LINES) {
    core::SelectedLine& dst = cfg_.lines[cfg_.lineCount];
    dst = core::SelectedLine{};
    dst.rbl = p.rbl;
    std::strncpy(dst.stopName, p.stopName.c_str(), sizeof(dst.stopName) - 1);
    std::strncpy(dst.line, p.line.c_str(), sizeof(dst.line) - 1);
    std::strncpy(dst.terminus, p.terminus.c_str(), sizeof(dst.terminus) - 1);
    dst.vtype = p.vtype;
    dst.provider = p.provider;
    dst.dirEva = p.dirEva;
    std::strncpy(dst.productsMask, p.productsMask.c_str(), sizeof(dst.productsMask) - 1);
    ++cfg_.lineCount;
    saveConfigOrWarn();
  }
}

void AppController::enterStandby(bool manual) {
  refreshTelemetry(true);
  ui::Screens::renderQuietScreen(canvas_, cfg_, tel_, manual);
  hw_.flushFull(canvas_);
  net_.disconnect();
  if (!hw_.enterDeepSleep(0)) {
    renderCurrent(true);
  }
}

void AppController::handleTouch(int x, int y) {
  lastInteractionMs_ = millis();

  // Wait until a brand-new screen has finished its initial render before accepting any tap on it
  if (awaitingScreenDraw_) {
    if (hw_.isDisplayBusy()) return;
    awaitingScreenDraw_ = false;
  }

  if (state_ == State::OnboardWifiManualSsid || state_ == State::SettingsWifiManualSsid ||
      state_ == State::OnboardWifiPassword || state_ == State::SettingsWifiPassword ||
      state_ == State::OnboardStopSearch || state_ == State::SettingsStopSearch) {
    // Never select a not-yet-rendered station search result while async refresh is still drawing it!
    if (kb_.isResultArea(x, y) && hw_.isDisplayBusy()) {
      return;
    }

    uint16_t stopIdx = 0;
    ui::KbResult res = kb_.handleTap(x, y, stopIdx);
    const bool onboarding = isOnboardingState(state_);

    if (res == ui::KbResult::Changed) {
      if (kb_.mode() == ui::KbMode::StationSearch) {
        kb_.setSearchResults(catalog_.searchStops(kb_.text(), 6));
      }
      kb_.renderTopOnly(canvas_);
      hw_.flushPartial(canvas_, kb_.topDirtyRect(canvas_), false);
    } else if (res == ui::KbResult::LayerChanged) {
      if (kb_.mode() == ui::KbMode::StationSearch) {
        kb_.setSearchResults(catalog_.searchStops(kb_.text(), 6));
      }
      kb_.render(canvas_);
      hw_.flushPartial(canvas_, {0, 0, canvas_.width(), canvas_.height()}, false);
      // Wait for new keyboard layer (e.g. ABC <-> 123 <-> #+=) to appear so user never hits stale keys
      hw_.waitDisplayIdle(1500);
    } else if (res == ui::KbResult::StopSelected) {
      pickedStopIdx_ = stopIdx;
      pickedStopName_ = catalog_.stopName(stopIdx);
      pickedPlatforms_ = catalog_.platformsForStop(stopIdx);
      listPage_ = 0;
      enterState(onboarding ? State::OnboardLinePicker : State::SettingsLinePicker, false);
    } else if (res == ui::KbResult::Cancel) {
      if (state_ == State::OnboardStopSearch) {
        enterState(cfg_.lineCount > 0 ? State::OnboardStopsOverview : State::OnboardWifiScan, false);
      } else if (state_ == State::SettingsStopSearch) {
        enterState(State::SettingsStopsOverview, false);
      } else {
        enterState(onboarding ? State::OnboardWifiScan : State::SettingsWifiScan, false);
      }
    } else if (res == ui::KbResult::Confirm) {
      if (state_ == State::OnboardWifiManualSsid || state_ == State::SettingsWifiManualSsid) {
        if (!kb_.text().empty()) {
          pendingSsid_ = kb_.text();
          enterState(onboarding ? State::OnboardWifiPassword : State::SettingsWifiPassword, false);
        }
      } else if (state_ == State::OnboardWifiPassword || state_ == State::SettingsWifiPassword) {
        doWifiConnect(pendingSsid_, kb_.text(), onboarding);
      }
    }
    return;
  }

  // Non-keyboard screens: ignore taps while a screen transition refresh is still drawing
  if (hw_.isDisplayBusy()) return;

  int param = 0;
  ui::Action act = ui::Screens::hitTest(taps_, x, y, param);
  if (act == ui::Action::None) return;

  const bool onboarding = isOnboardingState(state_);

  switch (act) {
    case ui::Action::SetLangDe:
      cfg_.lang = core::Language::DE;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::SetLangEn:
      cfg_.lang = core::Language::EN;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::Next:
      if (state_ == State::OnboardWelcome) {
        doWifiScan(true);
      } else if (state_ == State::OnboardStopsOverview && cfg_.lineCount > 0) {
        enterState(State::OnboardDone, false);
      }
      break;
    case ui::Action::Back:
      switch (state_) {
        case State::OnboardWifiScan:
          enterState(State::OnboardWelcome, false);
          break;
        case State::OnboardWifiConnectFail:
          enterState(State::OnboardWifiScan, false);
          break;
        case State::OnboardStopsOverview:
          enterState(State::OnboardWifiScan, false);
          break;
        case State::OnboardLinePicker:
          enterState(State::OnboardStopSearch, false);
          break;
        case State::SettingsMenu:
          state_ = State::MainDepartures;
          doFetchAndRenderDepartures(true);
          break;
        case State::SettingsWifiScan:
        case State::SettingsStopsOverview:
        case State::SettingsDisplay:
        case State::SettingsPower:
        case State::SettingsStatus:
        case State::SettingsAbout:
        case State::SettingsResetConfirm:
          statusBanner_.clear();
          enterState(State::SettingsMenu, false);
          break;
        case State::SettingsWifiConnectFail:
          enterState(State::SettingsWifiScan, false);
          break;
        case State::SettingsLinePicker:
          enterState(State::SettingsStopSearch, false);
          break;
        default:
          break;
      }
      break;
    case ui::Action::Retry:
      if (state_ == State::OnboardWifiConnectFail || state_ == State::SettingsWifiConnectFail) {
        enterState(onboarding ? State::OnboardWifiPassword : State::SettingsWifiPassword, false);
      }
      break;
    case ui::Action::WifiRescan:
      doWifiScan(onboarding);
      break;
    case ui::Action::WifiManual:
      enterState(onboarding ? State::OnboardWifiManualSsid : State::SettingsWifiManualSsid, false);
      break;
    case ui::Action::WifiSelectNet:
      if (param >= 0 && static_cast<size_t>(param) < scannedNets_.size()) {
        pendingSsid_ = scannedNets_[param].ssid;
        if (!scannedNets_[param].encrypted) {
          doWifiConnect(pendingSsid_, "", onboarding);
        } else {
          enterState(onboarding ? State::OnboardWifiPassword : State::SettingsWifiPassword, false);
        }
      }
      break;
    case ui::Action::AddStopSearch:
      statusBanner_.clear();
      enterState(onboarding ? State::OnboardStopSearch : State::SettingsStopSearch, false);
      break;
    case ui::Action::RemoveSelectedLine:
      if (param >= 0 && param < cfg_.lineCount) {
        for (int j = param; j + 1 < cfg_.lineCount; ++j) {
          cfg_.lines[j] = cfg_.lines[j + 1];
        }
        --cfg_.lineCount;
        saveConfigOrWarn();
        renderCurrent(false);
      }
      break;
    case ui::Action::TogglePlatform:
      if (param >= 0 && static_cast<size_t>(param) < pickedPlatforms_.size()) {
        addOrRemovePlatform(pickedPlatforms_[param]);
        renderCurrent(false);
      }
      break;
    case ui::Action::Done:
      if (state_ == State::OnboardLinePicker) {
        enterState(State::OnboardStopsOverview, false);
      } else if (state_ == State::SettingsLinePicker) {
        enterState(State::SettingsStopsOverview, false);
      }
      break;
    case ui::Action::StartMonitor:
      cfg_.onboarded = true;
      if (!saveConfigOrWarn()) {
        enterState(State::OnboardStopsOverview, false);
        break;
      }
      state_ = State::MainDepartures;
      mainPage_ = 0;
      doFetchAndRenderDepartures(true);
      break;
    case ui::Action::PagePrev:
      if (state_ == State::DisruptionOverlay) {
        if (alertPage_ > 0) --alertPage_;
      } else if (state_ == State::MainDepartures) {
        if (mainPage_ > 0) --mainPage_;
      } else {
        if (listPage_ > 0) --listPage_;
      }
      renderCurrent(false);
      break;
    case ui::Action::PageNext:
      if (state_ == State::DisruptionOverlay) {
        if (alertPage_ + 1 < alertTotalPages_) ++alertPage_;
      } else if (state_ == State::MainDepartures) {
        const int maxPerPage = ui::Screens::maxRowsPerPage(
            cfg_.orientation, static_cast<int>(departures_.alerts.size()), cfg_.lowPowerMode);
        int totalPages = std::max(1, (static_cast<int>(departures_.rows.size()) + maxPerPage - 1) / maxPerPage);
        mainPage_ = (mainPage_ + 1) % totalPages;
      } else {
        ++listPage_;
      }
      renderCurrent(false);
      break;
    case ui::Action::OpenSettings:
      enterState(State::SettingsMenu, false);
      break;
    case ui::Action::ForceRefresh:
      wifiNextRetryMs_ = 0;
      doFetchAndRenderDepartures(false);
      break;
    case ui::Action::OpenDisruptions:
      alertPage_ = 0;
      enterState(State::DisruptionOverlay, false);
      break;
    case ui::Action::CloseOverlay:
      enterState(State::MainDepartures, false);
      break;

    case ui::Action::MenuWifi:
      doWifiScan(false);
      break;
    case ui::Action::MenuStops:
      statusBanner_.clear();
      enterState(State::SettingsStopsOverview, false);
      break;
    case ui::Action::MenuDisplay:
      enterState(State::SettingsDisplay, false);
      break;
    case ui::Action::MenuPower:
      enterState(State::SettingsPower, false);
      break;
    case ui::Action::MenuStatus:
      enterState(State::SettingsStatus, false);
      break;
    case ui::Action::MenuAbout:
      enterState(State::SettingsAbout, false);
      break;
    case ui::Action::MenuReset:
      enterState(State::SettingsResetConfirm, false);
      break;

    case ui::Action::SetOrientLandscape:
      cfg_.orientation = core::Orientation::Landscape;
      saveConfigOrWarn();
      renderCurrent(true);
      break;
    case ui::Action::SetOrientPortrait:
      cfg_.orientation = core::Orientation::Portrait;
      saveConfigOrWarn();
      renderCurrent(true);
      break;
    case ui::Action::ToggleFooterStatus:
      cfg_.footerStatus = (cfg_.footerStatus == core::FooterStatusMode::Always)
                              ? core::FooterStatusMode::Minimal
                              : core::FooterStatusMode::Always;
      saveConfigOrWarn();
      renderCurrent(false);
      break;

    case ui::Action::ToggleLowPower:
      cfg_.lowPowerMode = !cfg_.lowPowerMode;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::CycleRefreshInterval:
      if (cfg_.refreshSec == 30)
        cfg_.refreshSec = 60;
      else if (cfg_.refreshSec == 60)
        cfg_.refreshSec = 120;
      else if (cfg_.refreshSec == 120)
        cfg_.refreshSec = 300;
      else
        cfg_.refreshSec = 30;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::ToggleQuietHours:
      cfg_.quietEnabled = !cfg_.quietEnabled;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::QuietStartMinus:
      cfg_.quietStartMin = (cfg_.quietStartMin + 1440 - 30) % 1440;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::QuietStartPlus:
      cfg_.quietStartMin = (cfg_.quietStartMin + 30) % 1440;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::QuietEndMinus:
      cfg_.quietEndMin = (cfg_.quietEndMin + 1440 - 30) % 1440;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::QuietEndPlus:
      cfg_.quietEndMin = (cfg_.quietEndMin + 30) % 1440;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::WalkMinus:
      if (cfg_.walkMinutes > 0) --cfg_.walkMinutes;
      saveConfigOrWarn();
      renderCurrent(false);
      break;
    case ui::Action::WalkPlus:
      if (cfg_.walkMinutes < 15) ++cfg_.walkMinutes;
      saveConfigOrWarn();
      renderCurrent(false);
      break;

    case ui::Action::UpdateStationDb:
      doUpdateStationDb(onboarding);
      break;
    case ui::Action::ConfirmFactoryReset:
      performFactoryReset();
      break;
    default:
      break;
  }
}

void AppController::handleButton(hw::ButtonEvent ev) {
  if (ev == hw::ButtonEvent::None) return;
  lastInteractionMs_ = millis();

  if (ev == hw::ButtonEvent::AiLong) {
    enterStandby(true);
    return;
  }

  if (state_ == State::MainDepartures) {
    if (ev == hw::ButtonEvent::AiShort) {
      enterState(State::SettingsMenu, false);
    } else if (ev == hw::ButtonEvent::UpShort) {
      const int maxPerPage = ui::Screens::maxRowsPerPage(
          cfg_.orientation, static_cast<int>(departures_.alerts.size()), cfg_.lowPowerMode);
      int totalPages = std::max(1, (static_cast<int>(departures_.rows.size()) + maxPerPage - 1) / maxPerPage);
      if (totalPages > 1) {
        mainPage_ = (mainPage_ + totalPages - 1) % totalPages;
        renderCurrent(false);
      } else {
        enterState(State::SettingsMenu, false);
      }
    } else if (ev == hw::ButtonEvent::DownShort) {
      wifiNextRetryMs_ = 0;
      doFetchAndRenderDepartures(false);
    }
    return;
  }

  if (state_ == State::DisruptionOverlay) {
    if (ev == hw::ButtonEvent::AiShort) {
      enterState(State::MainDepartures, false);
    } else if (ev == hw::ButtonEvent::UpShort && alertPage_ > 0) {
      --alertPage_;
      renderCurrent(false);
    } else if (ev == hw::ButtonEvent::DownShort && alertPage_ + 1 < alertTotalPages_) {
      ++alertPage_;
      renderCurrent(false);
    }
    return;
  }

  if (!isOnboardingState(state_)) {
    if (ev == hw::ButtonEvent::AiShort) {
      state_ = State::MainDepartures;
      doFetchAndRenderDepartures(true);
    } else if (ev == hw::ButtonEvent::UpShort && listPage_ > 0) {
      --listPage_;
      renderCurrent(false);
    } else if (ev == hw::ButtonEvent::DownShort) {
      ++listPage_;
      renderCurrent(false);
    }
  }
}

void AppController::maybeSleepAfterLowPower() {
  if (state_ != State::MainDepartures || !cfg_.onboarded) return;

  int64_t ep = 0;
  char hhmm[8] = {0};
  int minOfDay = -1;
  if (cfg_.quietEnabled && net_.getLocalTime(hw_, ep, hhmm, minOfDay) &&
      core::isQuietNow(cfg_, minOfDay)) {
    if (millis() - lastInteractionMs_ > 30000) {
      uint32_t sleepSec = std::max<uint32_t>(5, core::secondsUntilQuietChange(cfg_, ep));
      hw::Hardware::log("[PWR] Entering quiet hours sleep (%u s)", sleepSec);
      ui::Screens::renderQuietScreen(canvas_, cfg_, tel_, false);
      hw_.flushFull(canvas_);
      net_.disconnect();
      if (!hw_.enterDeepSleep(sleepSec)) {
        renderCurrent(true);
      }
    }
  }

  if (cfg_.lowPowerMode && (millis() - lastInteractionMs_ >= LOW_POWER_IDLE_SLEEP_MS)) {
    uint32_t sleepSec = computeLowPowerSleepSeconds();
    hw::Hardware::log("[PWR] Low-power idle -> sleeping %u s", sleepSec);
    net_.disconnect();
    if (!hw_.enterDeepSleep(sleepSec)) {
      lastInteractionMs_ = millis();
    }
  }
}

void AppController::handleSerialCommands() {
  while (Serial1.available() > 0) {
    char ch = static_cast<char>(Serial1.read());
    if (ch == '\r' || ch == '\n') {
      if (!serialBuf_.empty()) {
        if (serialBuf_ == "status" || serialBuf_ == "info") {
          refreshTelemetry(true);
          hw::Hardware::log(
              "[STATUS] state=%d onboarded=%d batt=%d%% (%dmV,%dmA,curOk=%d) usb=%d temp=%.1fC rh=%.0f%%(ok=%d) "
              "wifi=%d ssid='%s' rssi=%d db=%d/%d heap=%u minHeap=%u psram=%u",
              static_cast<int>(state_), cfg_.onboarded ? 1 : 0, tel_.batteryPct, tel_.voltageMv,
              tel_.currentMa, tel_.currentValid ? 1 : 0, tel_.usbPower ? 1 : 0, tel_.tempC,
              tel_.humidityPct, tel_.envValid ? 1 : 0, tel_.wifiConnected ? 1 : 0, cfg_.wifiSsid,
              tel_.wifiRssi, tel_.dbStops, tel_.dbEntries,
              static_cast<unsigned>(ESP.getFreeHeap()),
              static_cast<unsigned>(ESP.getMinFreeHeap()),
              static_cast<unsigned>(ESP.getFreePsram()));
        } else if (serialBuf_ == "scan") {
          auto nets = net_.scanNetworks();
          for (const auto& n : nets) {
            hw::Hardware::log("  SSID='%s' rssi=%d enc=%d", n.ssid.c_str(), n.rssi, n.encrypted ? 1 : 0);
          }
        } else if (serialBuf_ == "reset") {
          performFactoryReset();
        }
        serialBuf_.clear();
      }
    } else if (serialBuf_.size() < 64) {
      serialBuf_.push_back(ch);
    }
  }
}

void AppController::tick() {
  handleSerialCommands();

  // Once a newly entered screen finishes drawing, flush any queued stale touch events before accepting taps
  if (awaitingScreenDraw_) {
    if (!hw_.isDisplayBusy()) {
      awaitingScreenDraw_ = false;
      hw_.flushTouchBuffer();
    }
  }

  hw::ButtonEvent btn = hw_.pollButtons();
  if (btn != hw::ButtonEvent::None) {
    handleButton(btn);
  }

  hw::TouchPoint pt = hw_.pollTouch(cfg_.orientation);
  if (pt.pressed) {
    handleTouch(pt.x, pt.y);
  }

  // Poll non-blocking SNTP completion so PCF8563 RTC updates without stalling UI input
  net_.pollTimeSync(hw_);

  // Non-blocking background Wi-Fi reconnect & periodic refresh in MainDepartures
  if (state_ == State::MainDepartures && cfg_.onboarded) {
    bool nowConnected = net_.isConnected();
    if (nowConnected && !wasWifiConnected_) {
      // Rising edge (handles both in-window AND late-arriving DHCP connections!)
      wasWifiConnected_ = true;
      wifiAsyncConnecting_ = false;
      wifiBackoffMs_ = 15000;
      wifiNextRetryMs_ = 0;
      net_.startTimeSyncAsync();
      doFetchAndRenderDepartures(true, false);
    } else if (!nowConnected) {
      wasWifiConnected_ = false;
      if (wifiAsyncConnecting_) {
        if (millis() - wifiAsyncStartMs_ >= 8000) {
          wifiAsyncConnecting_ = false;
          wifiNextRetryMs_ = millis() + wifiBackoffMs_;
          wifiBackoffMs_ = std::min<uint32_t>(60000, wifiBackoffMs_ * 2);
        }
      } else if (cfg_.wifiSsid[0] && millis() >= wifiNextRetryMs_) {
        net_.startConnectAsync(cfg_.wifiSsid, cfg_.wifiPass);
        wifiAsyncConnecting_ = true;
        wifiAsyncStartMs_ = millis();
      }
    }

    uint32_t intervalMs = cfg_.lowPowerMode ? (LOW_POWER_REFRESH_SEC * 1000U)
                                            : (static_cast<uint32_t>(cfg_.refreshSec) * 1000U);
    if (millis() - lastRefreshMs_ >= intervalMs) {
      doFetchAndRenderDepartures(false, true);
    }
    maybeSleepAfterLowPower();
  }

  delay(4);  // ~250 Hz touch & button polling on Core 1 while Core 0 handles EPD SPI!
}

}  // namespace app
