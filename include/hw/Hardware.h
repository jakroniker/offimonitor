#pragma once

#include <cstdint>
#include <string>

#include "core/Types.h"
#include "ui/Canvas.h"

namespace hw {

enum class ButtonEvent : uint8_t {
  None = 0,
  AiShort,
  AiLong,
  UpShort,
  DownShort,
};

struct TouchPoint {
  bool pressed = false;
  int x = 0;
  int y = 0;
};

enum class WakeReason : uint8_t {
  ColdBoot = 0,
  Timer = 1,
  ButtonAi = 2,
};

class Hardware {
 public:
  bool begin();

  WakeReason wakeReason() const { return wakeReason_; }
  bool displayOk() const { return displayOk_; }
  bool touchOk() const { return touchOk_; }
  bool rtcOk() const { return rtcOk_; }
  bool shtOk() const { return shtOk_; }
  bool littleFsOk() const { return littleFsOk_; }
  bool ensureLittleFsWritable();

  // Asynchronous non-blocking display flushing (Core 0 worker with dirty-rect coalescing!)
  // Returns in < 0.5 ms so Core 1 keeps polling touch & buttons at 250 Hz!
  void flushFull(const ui::Canvas& canvas);
  void flushPartial(const ui::Canvas& canvas, const ui::Rect& logicalRect,
                    bool allowAutoFull = true);

  // Wait until any in-flight Core 0 e-paper refresh finishes (returns true if idle)
  bool waitDisplayIdle(uint32_t timeoutMs = 6000);
  bool isDisplayBusy() const;

  // Input polling (direct GT911 hardware register reader with instant finger-up & track_id)
  TouchPoint pollTouch(core::Orientation orient);
  void flushTouchBuffer();
  ButtonEvent pollButtons();

  // Telemetry & sensors
  void readTelemetry(core::DeviceTelemetry& tel);
  bool readRtcEpoch(int64_t& outEpochSec);
  void writeRtcEpoch(int64_t epochSec);

  // Power management
  bool isUsbPowered() const;
  bool enterDeepSleep(uint32_t sleepSeconds);

  // Logging helper (CH343P UART on Serial1)
  static void log(const char* fmt, ...);

 private:
  void initPinsAndPower();
  void initSensors();
  void startDisplayWorker();
  static void epdWorkerTrampoline(void* arg);
  void epdWorkerLoop();
  bool readBq27220Word(uint8_t reg, uint16_t& val);
  bool gt911ReadReg(uint16_t reg, uint8_t* out, size_t len);
  bool gt911WriteReg(uint16_t reg, uint8_t val);
  void blitPhysBufferToDisplay(const uint8_t* srcPhysBuf, const ui::Rect& physRect);

  WakeReason wakeReason_ = WakeReason::ColdBoot;
  bool displayOk_ = false;
  bool touchOk_ = false;
  uint8_t gt911Addr_ = 0;
  bool rtcOk_ = false;
  bool shtOk_ = false;
  bool littleFsOk_ = false;

  // Dual-core display worker state
  uint8_t* stagingBuf_ = nullptr;
  uint8_t* workBuf_ = nullptr;
  void* epdMutex_ = nullptr;  // SemaphoreHandle_t
  void* epdTask_ = nullptr;   // TaskHandle_t
  bool pendingWork_ = false;
  bool pendingFull_ = false;
  bool pendingAllowAutoFull_ = true;
  bool needsFullRefresh_ = false;
  bool epdPaused_ = false;
  ui::Rect pendingPhysRect_ = {0, 0, 0, 0};
  bool workerBusy_ = false;
  int partialCounter_ = 0;

  // Direct GT911 multi-touch tracking (bitmask per hardware track_id 0..15)
  uint16_t activeTrackMask_ = 0;
  uint32_t lastTouchReportMs_ = 0;
  uint32_t lastTapMs_ = 0;

  // Button debouncing
  bool btnLastRaw_[3] = {true, true, true};
  bool btnStable_[3] = {true, true, true};
  uint32_t btnChangeMs_[3] = {0, 0, 0};
  uint32_t btnDownMs_[3] = {0, 0, 0};
  bool btnLongFired_[3] = {false, false, false};
  bool btnIgnoreUntilRelease_[3] = {false, false, false};
};

}  // namespace hw
