#pragma once

#include <string>
#include <vector>

#include "app/NetworkClient.h"
#include "core/StationCatalog.h"
#include "core/Types.h"
#include "hw/Hardware.h"
#include "ui/Canvas.h"
#include "ui/Keyboard.h"
#include "ui/Screens.h"

namespace app {

enum class State : uint8_t {
  OnboardWelcome,
  OnboardWifiScan,
  OnboardWifiManualSsid,
  OnboardWifiPassword,
  OnboardWifiConnectFail,
  OnboardStopsOverview,
  OnboardStopSearch,
  OnboardLinePicker,
  OnboardDone,

  MainDepartures,
  DisruptionOverlay,

  SettingsMenu,
  SettingsWifiScan,
  SettingsWifiManualSsid,
  SettingsWifiPassword,
  SettingsWifiConnectFail,
  SettingsStopsOverview,
  SettingsStopSearch,
  SettingsLinePicker,
  SettingsDisplay,
  SettingsPower,
  SettingsStatus,
  SettingsAbout,
  SettingsResetConfirm,
};

class AppController {
 public:
  void begin();
  void tick();

 private:
  void enterState(State next, bool fullRefresh = true);
  void renderCurrent(bool fullRefresh = true);
  void handleTouch(int x, int y);
  void handleButton(hw::ButtonEvent ev);
  void handleSerialCommands();

  void doWifiScan(bool onboarding);
  void doWifiConnect(const std::string& ssid, const std::string& pass, bool onboarding);
  void doFetchAndRenderDepartures(bool fullRefresh, bool allowReconnect = true);
  void doUpdateStationDb(bool onboarding);
  void performFactoryReset();
  bool saveConfigOrWarn();

  void addOrRemovePlatform(const core::PlatformInfo& p);
  void refreshTelemetry(bool force = false);
  bool isOnboardingState(State s) const;
  void enterStandby(bool manual);
  void maybeSleepAfterLowPower();
  uint32_t computeLowPowerSleepSeconds();

  hw::Hardware hw_;
  NetworkClient net_;
  core::StationCatalog catalog_;
  core::AppConfig cfg_;
  core::DeviceTelemetry tel_;
  core::DepartureModel departures_;

  ui::Canvas canvas_;
  ui::OnscreenKeyboard kb_;
  ui::TapList taps_;

  State state_ = State::OnboardWelcome;

  // Transient UI state
  std::vector<core::WifiNetwork> scannedNets_;
  std::string pendingSsid_;
  std::string statusBanner_;
  int listPage_ = 0;
  int mainPage_ = 0;
  int alertPage_ = 0;
  int alertTotalPages_ = 1;

  uint16_t pickedStopIdx_ = 0;
  std::string pickedStopName_;
  std::vector<core::PlatformInfo> pickedPlatforms_;

  uint32_t lastRefreshMs_ = 0;
  uint32_t lastTelemetryMs_ = 0;
  uint32_t lastInteractionMs_ = 0;
  uint32_t wifiNextRetryMs_ = 0;
  uint32_t wifiBackoffMs_ = 15000;
  bool wifiAsyncConnecting_ = false;
  bool wasWifiConnected_ = false;
  bool hasRenderedOnce_ = false;
  bool awaitingScreenDraw_ = false;
  uint32_t wifiAsyncStartMs_ = 0;
  int mainPartialUpdates_ = 0;
  bool interactiveWake_ = false;
  std::string serialBuf_;
};

}  // namespace app
