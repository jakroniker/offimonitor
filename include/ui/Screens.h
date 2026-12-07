#pragma once

#include <string>
#include <vector>

#include "core/StationCatalog.h"
#include "core/Types.h"
#include "ui/Canvas.h"

namespace ui {

enum class Action : uint16_t {
  None = 0,
  Back,
  Next,
  Done,
  Cancel,
  Retry,
  PagePrev,
  PageNext,

  // Onboarding
  SetLangDe,
  SetLangEn,
  WifiRescan,
  WifiManual,
  WifiSelectNet,   // param = index in scan list
  AddStopSearch,
  RemoveSelectedLine,  // param = index in cfg.lines
  TogglePlatform,      // param = index in platforms list
  StartMonitor,

  // Main Screen
  OpenSettings,
  ForceRefresh,
  OpenDisruptions,
  CloseOverlay,

  // Settings Menu
  MenuWifi,
  MenuStops,
  MenuDisplay,
  MenuPower,
  MenuStatus,
  MenuAbout,
  MenuReset,

  // Display Settings
  ToggleLang,
  SetOrientLandscape,
  SetOrientPortrait,
  ToggleFooterStatus,

  // Power / Refresh Settings
  ToggleLowPower,
  CycleRefreshInterval,
  ToggleQuietHours,
  QuietStartMinus,
  QuietStartPlus,
  QuietEndMinus,
  QuietEndPlus,
  WalkMinus,
  WalkPlus,

  // Station DB update & Reset
  UpdateStationDb,
  ConfirmFactoryReset,
};

struct TapTarget {
  Rect rect;
  Action action = Action::None;
  int param = 0;
};

using TapList = std::vector<TapTarget>;

class Screens {
 public:
  // Onboarding Step 1: Welcome & Language
  static void renderWelcome(Canvas& c, const core::AppConfig& cfg, TapList& taps);

  // Wi-Fi Scan & Select (used in Onboarding Step 2 and Settings -> Wi-Fi)
  static void renderWifiList(Canvas& c, const core::AppConfig& cfg,
                             const std::vector<core::WifiNetwork>& nets, int page,
                             bool onboarding, const std::string& statusMsg, TapList& taps);

  // Status / Busy overlay screen (e.g. "Connecting to Wi-Fi...", "Updating station DB...")
  static void renderBusyStatus(Canvas& c, const core::AppConfig& cfg,
                               const std::string& title, const std::string& message,
                               bool showRetryBack, TapList& taps);

  // Selected Stops & Lines Overview (Onboarding Step 3 or Settings -> Stops)
  static void renderStopsOverview(Canvas& c, const core::AppConfig& cfg,
                                  bool onboarding, bool catalogLoaded,
                                  const std::string& statusBanner, TapList& taps);

  // Line & Direction Picker for a chosen stop
  static void renderLinePicker(Canvas& c, const core::AppConfig& cfg,
                               const std::string& stopName,
                               const std::vector<core::PlatformInfo>& platforms,
                               int page, TapList& taps);

  // Onboarding Step 4: Ready!
  static void renderOnboardingDone(Canvas& c, const core::AppConfig& cfg, TapList& taps);

  // Compute exact rows per page that fit without overlap given orientation, alert count, and power mode
  static int maxRowsPerPage(core::Orientation orient, int alertCount, bool lowPower);

  // Main Departures Screen (Normal countdown OR Low-Power clock times, Landscape & Portrait)
  static void renderDepartures(Canvas& c, const core::AppConfig& cfg,
                               const core::DepartureModel& model,
                               const core::DeviceTelemetry& tel,
                               int page, TapList& taps);

  // Disruption Detail Full-Screen Overlay (paginates long disruption text cleanly)
  static void renderDisruptionOverlay(Canvas& c, const core::AppConfig& cfg,
                                      const std::vector<core::TrafficAlert>& alerts,
                                      int page, int& outTotalPages, TapList& taps);

  // Quiet Hours / Standby Screen
  static void renderQuietScreen(Canvas& c, const core::AppConfig& cfg,
                                const core::DeviceTelemetry& tel, bool manualStandby);

  // Settings Main Menu
  static void renderSettingsMenu(Canvas& c, const core::AppConfig& cfg,
                                 const core::DeviceTelemetry& tel, TapList& taps);

  // Settings -> Display & Language
  static void renderDisplaySettings(Canvas& c, const core::AppConfig& cfg, TapList& taps);

  // Settings -> Refresh & Power (including Low-Power 30-min mode!)
  static void renderPowerSettings(Canvas& c, const core::AppConfig& cfg, TapList& taps);

  // Settings -> Device Status & Battery
  static void renderDeviceStatus(Canvas& c, const core::AppConfig& cfg,
                                 const core::DeviceTelemetry& tel, TapList& taps);

  // Settings -> About (Developer Jakob Roniger, jakob@roniger.eu, Wiener Linien OGD)
  static void renderAbout(Canvas& c, const core::AppConfig& cfg, TapList& taps);

  // Settings -> Factory Reset Confirmation
  static void renderFactoryReset(Canvas& c, const core::AppConfig& cfg, TapList& taps);

  static Action hitTest(const TapList& taps, int x, int y, int& outParam);
};

}  // namespace ui
