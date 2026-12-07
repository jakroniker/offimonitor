#include "hw/Hardware.h"

#include <Arduino.h>
#include <LittleFS.h>
#include <RTClib.h>
#include <Seeed_GFX.h>
#include <panel/Panel_EPaper.h>
#include <SensirionI2cSht4x.h>
#include <Wire.h>
#include <bb_captouch.h>
#include <driver/gpio.h>
#include <esp_sleep.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "core/PsramAlloc.h"

namespace hw {

namespace {

// Verified reTerminal Sticky pin assignments
constexpr int PIN_SERIAL_RX = 44;
constexpr int PIN_SERIAL_TX = 43;

constexpr int PIN_POWER_HOLD = 45;
constexpr int PIN_POWER_LOCK = 46;
constexpr int PIN_CHARGER_EN = 39;      // active LOW
constexpr int PIN_EXTERNAL_POWER = 9;   // HIGH when USB power present

constexpr int PIN_BTN_AI = 4;    // active LOW
constexpr int PIN_BTN_UP = 5;    // active LOW
constexpr int PIN_BTN_DOWN = 6;  // active LOW
constexpr int BTN_PINS[3] = {PIN_BTN_AI, PIN_BTN_UP, PIN_BTN_DOWN};

constexpr int PIN_TOUCH_SCL = 2;
constexpr int PIN_TOUCH_SDA = 3;
constexpr int PIN_TOUCH_INT = 21;
constexpr int PIN_TOUCH_RST = 41;
constexpr int PIN_TOUCH_EN = 42;

constexpr int PIN_SENSOR_SCL = 0;
constexpr int PIN_SENSOR_SDA = 1;

constexpr int PIN_EPD_EN = 47;
constexpr int PIN_MIC_EN = 38;
constexpr int PIN_SD_EN = 10;
constexpr int PIN_BUZZER = 48;

constexpr uint8_t BQ27220_ADDR = 0x55;
constexpr uint8_t PCF8563_ADDR = 0x51;
constexpr uint8_t REG_VOLTAGE = 0x08;
constexpr uint8_t REG_CURRENT = 0x0C;
constexpr uint8_t REG_SOC = 0x2C;

constexpr uint16_t GT911_REG_POINT_INFO = 0x814E;
constexpr uint16_t GT911_REG_POINT_1 = 0x814F;

constexpr uint32_t DEBOUNCE_MS = 25;
constexpr uint32_t LONG_PRESS_MS = 2500;
constexpr uint32_t TAP_COOLDOWN_MS = 35;  // Fast hardware finger-up allows rapid typing!
constexpr int MAX_PARTIALS_BEFORE_FULL = 24;
constexpr size_t PHYS_BUF_BYTES = ui::PHYS_WIDTH * ui::PHYS_HEIGHT / 8;

// 256-entry bit-reversal lookup table for < 0.4 ms direct 180-deg framebuffer blit!
static const uint8_t BIT_REV_LUT[256] = {
    0x00, 0x80, 0x40, 0xC0, 0x20, 0xA0, 0x60, 0xE0, 0x10, 0x90, 0x50, 0xD0, 0x30, 0xB0, 0x70, 0xF0,
    0x08, 0x88, 0x48, 0xC8, 0x28, 0xA8, 0x68, 0xE8, 0x18, 0x98, 0x58, 0xD8, 0x38, 0xB8, 0x78, 0xF8,
    0x04, 0x84, 0x44, 0xC4, 0x24, 0xA4, 0x64, 0xE4, 0x14, 0x94, 0x54, 0xD4, 0x34, 0xB4, 0x74, 0xF4,
    0x0C, 0x8C, 0x4C, 0xCC, 0x2C, 0xAC, 0x6C, 0xEC, 0x1C, 0x9C, 0x5C, 0xDC, 0x3C, 0xBC, 0x7C, 0xFC,
    0x02, 0x82, 0x42, 0xC2, 0x22, 0xA2, 0x62, 0xE2, 0x12, 0x92, 0x52, 0xD2, 0x32, 0xB2, 0x72, 0xF2,
    0x0A, 0x8A, 0x4A, 0xCA, 0x2A, 0xAA, 0x6A, 0xEA, 0x1A, 0x9A, 0x5A, 0xDA, 0x3A, 0xBA, 0x7A, 0xFA,
    0x06, 0x86, 0x46, 0xC6, 0x26, 0xA6, 0x66, 0xE6, 0x16, 0x96, 0x56, 0xD6, 0x36, 0xB6, 0x76, 0xF6,
    0x0E, 0x8E, 0x4E, 0xCE, 0x2E, 0xAE, 0x6E, 0xEE, 0x1E, 0x9E, 0x5E, 0xDE, 0x3E, 0xBE, 0x7E, 0xFE,
    0x01, 0x81, 0x41, 0xC1, 0x21, 0xA1, 0x61, 0xE1, 0x11, 0x91, 0x51, 0xD1, 0x31, 0xB1, 0x71, 0xF1,
    0x09, 0x89, 0x49, 0xC9, 0x29, 0xA9, 0x69, 0xE9, 0x19, 0x99, 0x59, 0xD9, 0x39, 0xB9, 0x79, 0xF9,
    0x05, 0x85, 0x45, 0xC5, 0x25, 0xA5, 0x65, 0xE5, 0x15, 0x95, 0x55, 0xD5, 0x35, 0xB5, 0x75, 0xF5,
    0x0D, 0x8D, 0x4D, 0xCD, 0x2D, 0xAD, 0x6D, 0xED, 0x1D, 0x9D, 0x5D, 0xDD, 0x3D, 0xBD, 0x7D, 0xFD,
    0x03, 0x83, 0x43, 0xC3, 0x23, 0xA3, 0x63, 0xE3, 0x13, 0x93, 0x53, 0xD3, 0x33, 0xB3, 0x73, 0xF3,
    0x0B, 0x8B, 0x4B, 0xCB, 0x2B, 0xAB, 0x6B, 0xEB, 0x1B, 0x9B, 0x5B, 0xDB, 0x3B, 0xBB, 0x7B, 0xFB,
    0x07, 0x87, 0x47, 0xC7, 0x27, 0xA7, 0x67, 0xE7, 0x17, 0x97, 0x57, 0xD7, 0x37, 0xB7, 0x77, 0xF7,
    0x0F, 0x8F, 0x4F, 0xCF, 0x2F, 0xAF, 0x6F, 0xEF, 0x1F, 0x9F, 0x5F, 0xDF, 0x3F, 0xBF, 0x7F, 0xFF,
};

Seeed_GFX g_display(Seeed_Product::reTerminal_Sticky);
BBCapTouch g_touch;
RTC_PCF8563 g_rtc;
SensirionI2cSht4x g_sht4x;

int scaleCoord(int val, int inMax, int outMax) {
  val = constrain(val, 0, inMax);
  return static_cast<int>((static_cast<int32_t>(val) * outMax + inMax / 2) / inMax);
}

void releaseSleepHolds() {
  const int holdPins[] = {PIN_POWER_HOLD, PIN_POWER_LOCK, PIN_EPD_EN, PIN_TOUCH_EN,
                          PIN_TOUCH_RST,  PIN_MIC_EN,     PIN_SD_EN,  PIN_BUZZER,
                          PIN_BTN_AI};
  for (int p : holdPins) {
    gpio_hold_dis(static_cast<gpio_num_t>(p));
  }
  gpio_deep_sleep_hold_dis();
}

void setAndHold(int pin, int level) {
  gpio_hold_dis(static_cast<gpio_num_t>(pin));
  pinMode(pin, OUTPUT);
  digitalWrite(pin, level);
  gpio_hold_en(static_cast<gpio_num_t>(pin));
}

bool i2cDevicePresent(TwoWire& bus, uint8_t addr) {
  bus.beginTransmission(addr);
  return bus.endTransmission() == 0;
}

ui::Rect unionRect(const ui::Rect& a, const ui::Rect& b) {
  if (a.w <= 0 || a.h <= 0) return b;
  if (b.w <= 0 || b.h <= 0) return a;
  int x0 = std::min(a.x, b.x);
  int y0 = std::min(a.y, b.y);
  int x1 = std::max(a.x + a.w, b.x + b.w);
  int y1 = std::max(a.y + a.h, b.y + b.h);
  return {x0, y0, x1 - x0, y1 - y0};
}

}  // namespace

void Hardware::log(const char* fmt, ...) {
  char buf[260];
  va_list ap;
  va_start(ap, fmt);
  int n = std::vsnprintf(buf, sizeof(buf) - 2, fmt, ap);
  va_end(ap);
  if (n < 0) return;
  size_t len = std::min<size_t>(static_cast<size_t>(n), sizeof(buf) - 3);
  buf[len++] = '\r';
  buf[len++] = '\n';
  // Single atomic write so Core 0 and Core 1 log lines never interleave
  Serial1.write(reinterpret_cast<const uint8_t*>(buf), len);
}

void Hardware::initPinsAndPower() {
  // Drive POWER_HOLD (45) and POWER_LOCK (46) HIGH BEFORE releasing sleep holds
  pinMode(PIN_POWER_HOLD, OUTPUT);
  pinMode(PIN_POWER_LOCK, OUTPUT);
  digitalWrite(PIN_POWER_HOLD, HIGH);
  digitalWrite(PIN_POWER_LOCK, HIGH);

  releaseSleepHolds();

  pinMode(PIN_POWER_HOLD, OUTPUT);
  pinMode(PIN_POWER_LOCK, OUTPUT);
  digitalWrite(PIN_POWER_HOLD, HIGH);
  digitalWrite(PIN_POWER_LOCK, HIGH);

  pinMode(PIN_CHARGER_EN, OUTPUT);
  digitalWrite(PIN_CHARGER_EN, LOW);
  pinMode(PIN_EXTERNAL_POWER, INPUT);

  pinMode(PIN_MIC_EN, OUTPUT);
  digitalWrite(PIN_MIC_EN, LOW);
  pinMode(PIN_BUZZER, OUTPUT);
  digitalWrite(PIN_BUZZER, LOW);

  for (int i = 0; i < 3; ++i) {
    pinMode(BTN_PINS[i], INPUT_PULLUP);
    btnLastRaw_[i] = digitalRead(BTN_PINS[i]);
    btnStable_[i] = btnLastRaw_[i];
    btnChangeMs_[i] = millis();
    btnDownMs_[i] = btnChangeMs_[i];
    btnLongFired_[i] = false;
    btnIgnoreUntilRelease_[i] = (btnStable_[i] == LOW);
  }
}

void Hardware::initSensors() {
  Wire1.begin(PIN_SENSOR_SDA, PIN_SENSOR_SCL, 400000);
  delay(20);

  rtcOk_ = i2cDevicePresent(Wire1, PCF8563_ADDR) && g_rtc.begin(&Wire1);
  log("[HW] PCF8563 RTC: %s (lostPower=%d)", rtcOk_ ? "OK" : "FAIL",
      (rtcOk_ && g_rtc.lostPower()) ? 1 : 0);

  g_sht4x.begin(Wire1, SHT40_I2C_ADDR_44);
  uint32_t serialNum = 0;
  shtOk_ = (g_sht4x.serialNumber(serialNum) == 0);
  log("[HW] SHT40 env sensor: %s (sn=%u)", shtOk_ ? "OK" : "FAIL", serialNum);
}

bool Hardware::ensureLittleFsWritable() {
  if (littleFsOk_) return true;
  littleFsOk_ = LittleFS.begin(true);
  log("[HW] LittleFS explicit format/mount: %s", littleFsOk_ ? "OK" : "FAIL");
  return littleFsOk_;
}

void Hardware::startDisplayWorker() {
  stagingBuf_ = static_cast<uint8_t*>(core::psramAlloc(PHYS_BUF_BYTES));
  workBuf_ = static_cast<uint8_t*>(core::psramAlloc(PHYS_BUF_BYTES));
  epdMutex_ = xSemaphoreCreateMutex();
  if (stagingBuf_ && workBuf_ && epdMutex_) {
    std::memset(stagingBuf_, 0xFF, PHYS_BUF_BYTES);
    std::memset(workBuf_, 0xFF, PHYS_BUF_BYTES);
    TaskHandle_t h = nullptr;
    xTaskCreatePinnedToCore(epdWorkerTrampoline, "epd_worker", 6144, this, 2, &h, 0);
    epdTask_ = h;
    log("[HW] Core 0 async EPD worker started");
  } else {
    log("[HW] WARNING: EPD worker fallback to synchronous mode");
  }
}

void Hardware::epdWorkerTrampoline(void* arg) {
  static_cast<Hardware*>(arg)->epdWorkerLoop();
}

void Hardware::epdWorkerLoop() {
  auto mtx = static_cast<SemaphoreHandle_t>(epdMutex_);
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

    for (;;) {
      bool doFull = false;
      bool allowAutoFull = true;
      ui::Rect pr = {0, 0, 0, 0};

      xSemaphoreTake(mtx, portMAX_DELAY);
      if (!pendingWork_ || epdPaused_) {
        workerBusy_ = false;
        xSemaphoreGive(mtx);
        break;
      }
      std::memcpy(workBuf_, stagingBuf_, PHYS_BUF_BYTES);
      doFull = pendingFull_ || needsFullRefresh_;
      allowAutoFull = pendingAllowAutoFull_;
      pr = pendingPhysRect_;
      pendingWork_ = false;
      pendingFull_ = false;
      pendingPhysRect_ = {0, 0, 0, 0};
      workerBusy_ = true;
      xSemaphoreGive(mtx);

      if (!doFull && allowAutoFull && partialCounter_ >= MAX_PARTIALS_BEFORE_FULL) {
        doFull = true;
      }

      uint32_t t0 = millis();
      if (doFull) {
        blitPhysBufferToDisplay(workBuf_, {0, 0, ui::PHYS_WIDTH, ui::PHYS_HEIGHT});
        uint32_t tBlit = millis() - t0;
        GfxResult res = g_display.refresh();
        uint32_t tRef = millis() - t0 - tBlit;
        if (res) {
          partialCounter_ = 0;
          needsFullRefresh_ = false;
        } else {
          needsFullRefresh_ = true;
        }
        log("[EPD] FULL blit=%ums refresh=%ums %s", tBlit, tRef, res ? "OK" : res.message);
      } else {
        int x0 = std::max(0, pr.x & ~7);
        int x1 = std::min(ui::PHYS_WIDTH, (pr.x + pr.w + 7) & ~7);
        int y0 = std::max(0, pr.y);
        int y1 = std::min(ui::PHYS_HEIGHT, pr.y + pr.h);
        if (x1 > x0 && y1 > y0) {
          ui::Rect aligned = {x0, y0, x1 - x0, y1 - y0};
          blitPhysBufferToDisplay(workBuf_, aligned);
          uint32_t tBlit = millis() - t0;
          GfxResult res = g_display.refreshPartial(
              static_cast<uint16_t>(aligned.x), static_cast<uint16_t>(aligned.y),
              static_cast<uint16_t>(aligned.w), static_cast<uint16_t>(aligned.h));
          uint32_t tRef = millis() - t0 - tBlit;
          if (res) {
            ++partialCounter_;
          } else {
            blitPhysBufferToDisplay(workBuf_, {0, 0, ui::PHYS_WIDTH, ui::PHYS_HEIGHT});
            GfxResult fullRes = g_display.refresh();
            if (fullRes) {
              partialCounter_ = 0;
              needsFullRefresh_ = false;
            } else {
              needsFullRefresh_ = true;
            }
          }
          log("[EPD] PARTIAL %dx%d blit=%ums refresh=%ums (#%d) %s",
              aligned.w, aligned.h, tBlit, tRef, partialCounter_, res ? "OK" : res.message);
        }
      }
    }
  }
}

bool Hardware::begin() {
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  if (cause == ESP_SLEEP_WAKEUP_TIMER) {
    wakeReason_ = WakeReason::Timer;
  } else if (cause == ESP_SLEEP_WAKEUP_EXT1 || cause == ESP_SLEEP_WAKEUP_EXT0) {
    wakeReason_ = WakeReason::ButtonAi;
  } else {
    wakeReason_ = WakeReason::ColdBoot;
  }

  initPinsAndPower();

  Serial1.begin(115200, SERIAL_8N1, PIN_SERIAL_RX, PIN_SERIAL_TX);
  delay(120);

  log("");
  log("============================================");
  log("  Oeffimonitor v%s (reTerminal Sticky)", OFFIMONITOR_VERSION);
  log("  Wake reason: %d | PSRAM: %u KB | Heap: %u KB",
      static_cast<int>(wakeReason_), static_cast<unsigned>(ESP.getPsramSize() / 1024),
      static_cast<unsigned>(ESP.getFreeHeap() / 1024));
  log("============================================");

  littleFsOk_ = LittleFS.begin(false);
  log("[HW] LittleFS: %s (total=%u KB, used=%u KB)", littleFsOk_ ? "OK" : "FAIL",
      littleFsOk_ ? static_cast<unsigned>(LittleFS.totalBytes() / 1024) : 0U,
      littleFsOk_ ? static_cast<unsigned>(LittleFS.usedBytes() / 1024) : 0U);

  pinMode(PIN_TOUCH_EN, OUTPUT);
  digitalWrite(PIN_TOUCH_EN, HIGH);
  delay(180);

  if (g_display.begin()) {
    displayOk_ = true;
    log("[HW] Display: OK (%dx%d, rot=%d, bpp=%d)",
        g_display.width(), g_display.height(),
        g_display.panelPtr() ? g_display.panelPtr()->rotation() : -1,
        g_display.panelPtr() ? g_display.panelPtr()->colorDepth() : -1);
    startDisplayWorker();
  } else {
    displayOk_ = false;
    log("[HW] Display: FAIL (%s)", g_display.lastResult().message);
  }

  // Initialize GT911 on I2C0 (Wire), then detect its active I2C address for direct register reads
  if (g_touch.init(PIN_TOUCH_SDA, PIN_TOUCH_SCL, PIN_TOUCH_RST, PIN_TOUCH_INT, 400000, &Wire) ==
          CT_SUCCESS &&
      g_touch.sensorType() == CT_TYPE_GT911) {
    if (i2cDevicePresent(Wire, 0x5D)) {
      gt911Addr_ = 0x5D;
    } else if (i2cDevicePresent(Wire, 0x14)) {
      gt911Addr_ = 0x14;
    }
    touchOk_ = (gt911Addr_ != 0);
    if (touchOk_) {
      gt911WriteReg(GT911_REG_POINT_INFO, 0);
    }
    log("[HW] GT911 Touch: %s (addr=0x%02X)", touchOk_ ? "OK" : "FAIL", gt911Addr_);
  } else {
    touchOk_ = false;
    log("[HW] GT911 Touch: FAIL");
  }

  initSensors();
  return displayOk_;
}

void Hardware::blitPhysBufferToDisplay(const uint8_t* srcPhysBuf, const ui::Rect& physRect) {
  if (!displayOk_ || !srcPhysBuf) return;

  // Fast direct 1bpp packed framebuffer blit (< 0.4 ms vs ~80 ms for 384,000 drawPixel calls!)
  IPanel* panel = g_display.panelPtr();
  Panel_EPaper* epd = (panel && panel->capabilities().technology == DisplayTechnology::EInk)
                          ? static_cast<Panel_EPaper*>(panel)
                          : nullptr;
  if (epd && epd->colorDepth() == 1 && epd->rotation() == 2 && epd->frameBuffer() != nullptr) {
    uint8_t* dst = epd->frameBuffer();
    constexpr int STRIDE = ui::PHYS_WIDTH / 8;  // 100 bytes per row
    int y0 = std::max(0, physRect.y);
    int y1 = std::min(ui::PHYS_HEIGHT, physRect.y + physRect.h);
    int bx0 = std::max(0, physRect.x >> 3);
    int bx1 = std::min(STRIDE, (physRect.x + physRect.w + 7) >> 3);

    for (int y = y0; y < y1; ++y) {
      const uint8_t* sRow = srcPhysBuf + y * STRIDE;
      uint8_t* dRow = dst + (ui::PHYS_HEIGHT - 1 - y) * STRIDE;
      for (int bx = bx0; bx < bx1; ++bx) {
        dRow[STRIDE - 1 - bx] = BIT_REV_LUT[sRow[bx]];
      }
    }
    return;
  }

  // Fallback for any non-standard rotation/bpp
  int x0 = std::max(0, physRect.x);
  int y0 = std::max(0, physRect.y);
  int x1 = std::min(ui::PHYS_WIDTH, physRect.x + physRect.w);
  int y1 = std::min(ui::PHYS_HEIGHT, physRect.y + physRect.h);
  for (int y = y0; y < y1; ++y) {
    const uint8_t* row = srcPhysBuf + y * (ui::PHYS_WIDTH / 8);
    for (int x = x0; x < x1; ++x) {
      bool isWhite = (row[x >> 3] & (0x80U >> (x & 7))) != 0;
      g_display.drawPixel(x, y, isWhite ? TFT_WHITE : TFT_BLACK);
    }
  }
}

void Hardware::flushFull(const ui::Canvas& canvas) {
  if (!displayOk_ || !canvas.physicalBuffer()) return;
  if (epdTask_ && epdMutex_ && stagingBuf_) {
    auto mtx = static_cast<SemaphoreHandle_t>(epdMutex_);
    xSemaphoreTake(mtx, portMAX_DELAY);
    std::memcpy(stagingBuf_, canvas.physicalBuffer(), PHYS_BUF_BYTES);
    pendingWork_ = true;
    pendingFull_ = true;
    pendingAllowAutoFull_ = true;
    pendingPhysRect_ = {0, 0, ui::PHYS_WIDTH, ui::PHYS_HEIGHT};
    xSemaphoreGive(mtx);
    xTaskNotifyGive(static_cast<TaskHandle_t>(epdTask_));
    return;
  }
  blitPhysBufferToDisplay(canvas.physicalBuffer(), {0, 0, ui::PHYS_WIDTH, ui::PHYS_HEIGHT});
  g_display.refresh();
  partialCounter_ = 0;
}

void Hardware::flushPartial(const ui::Canvas& canvas, const ui::Rect& logicalRect,
                            bool allowAutoFull) {
  if (!displayOk_ || !canvas.physicalBuffer()) return;
  ui::Rect pr = canvas.mapRectToPhysical(logicalRect);
  if (pr.w <= 0 || pr.h <= 0) return;

  if (epdTask_ && epdMutex_ && stagingBuf_) {
    auto mtx = static_cast<SemaphoreHandle_t>(epdMutex_);
    xSemaphoreTake(mtx, portMAX_DELAY);
    std::memcpy(stagingBuf_, canvas.physicalBuffer(), PHYS_BUF_BYTES);
    pendingPhysRect_ = pendingWork_ ? unionRect(pendingPhysRect_, pr) : pr;
    pendingWork_ = true;
    // If a full refresh wasn't already queued, honor allowAutoFull
    if (!pendingFull_) {
      pendingAllowAutoFull_ = allowAutoFull;
    }
    xSemaphoreGive(mtx);
    xTaskNotifyGive(static_cast<TaskHandle_t>(epdTask_));
    return;
  }

  // Synchronous fallback
  if (allowAutoFull && partialCounter_ >= MAX_PARTIALS_BEFORE_FULL) {
    flushFull(canvas);
    return;
  }
  int x0 = std::max(0, pr.x & ~7);
  int x1 = std::min(ui::PHYS_WIDTH, (pr.x + pr.w + 7) & ~7);
  pr.x = x0;
  pr.w = x1 - x0;
  blitPhysBufferToDisplay(canvas.physicalBuffer(), pr);
  if (!g_display.refreshPartial(pr.x, pr.y, pr.w, pr.h)) {
    flushFull(canvas);
  } else {
    ++partialCounter_;
  }
}

bool Hardware::isDisplayBusy() const {
  if (!epdTask_ || !epdMutex_) return false;
  auto mtx = static_cast<SemaphoreHandle_t>(epdMutex_);
  xSemaphoreTake(mtx, portMAX_DELAY);
  bool busy = pendingWork_ || workerBusy_;
  xSemaphoreGive(mtx);
  return busy;
}

bool Hardware::waitDisplayIdle(uint32_t timeoutMs) {
  if (!epdTask_ || !epdMutex_) return true;
  auto mtx = static_cast<SemaphoreHandle_t>(epdMutex_);
  uint32_t start = millis();
  while (millis() - start < timeoutMs) {
    xSemaphoreTake(mtx, portMAX_DELAY);
    bool idle = !pendingWork_ && !workerBusy_;
    xSemaphoreGive(mtx);
    if (idle) return true;
    delay(10);
  }
  return false;
}

bool Hardware::gt911ReadReg(uint16_t reg, uint8_t* out, size_t len) {
  Wire.beginTransmission(gt911Addr_);
  Wire.write(static_cast<uint8_t>(reg >> 8));
  Wire.write(static_cast<uint8_t>(reg & 0xFF));
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(gt911Addr_, static_cast<uint8_t>(len)) != len) return false;
  for (size_t i = 0; i < len; ++i) out[i] = Wire.read();
  return true;
}

bool Hardware::gt911WriteReg(uint16_t reg, uint8_t val) {
  Wire.beginTransmission(gt911Addr_);
  Wire.write(static_cast<uint8_t>(reg >> 8));
  Wire.write(static_cast<uint8_t>(reg & 0xFF));
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

void Hardware::flushTouchBuffer() {
  if (!touchOk_ || gt911Addr_ == 0) return;
  for (int i = 0; i < 6; ++i) {
    uint8_t st = 0;
    if (!gt911ReadReg(GT911_REG_POINT_INFO, &st, 1)) break;
    if ((st & 0x80U) == 0) break;
    (void)gt911WriteReg(GT911_REG_POINT_INFO, 0);
    delay(5);
  }
  lastTapMs_ = millis();
  lastTouchReportMs_ = lastTapMs_;
}

TouchPoint Hardware::pollTouch(core::Orientation orient) {
  TouchPoint pt;
  if (!touchOk_ || gt911Addr_ == 0) return pt;

  uint32_t now = millis();
  // Failsafe: if GT911 dropped a release packet and went silent for > 1.2s, clear stuck active mask
  if (activeTrackMask_ != 0 && (now - lastTouchReportMs_ >= 1200)) {
    activeTrackMask_ = 0;
  }

  uint8_t status = 0;
  if (!gt911ReadReg(GT911_REG_POINT_INFO, &status, 1)) return pt;

  // Bit 7 == 0 means GT911 has no new scan report yet -> preserve activeTrackMask_
  if ((status & 0x80U) == 0) return pt;

  lastTouchReportMs_ = now;
  uint8_t count = status & 0x0FU;
  if (count == 0) {
    // Explicit hardware FINGER-UP report -> instant release with zero artificial delay!
    (void)gt911WriteReg(GT911_REG_POINT_INFO, 0);
    activeTrackMask_ = 0;
    return pt;
  }

  if (count > 5) {
    (void)gt911WriteReg(GT911_REG_POINT_INFO, 0);
    return pt;
  }

  // Read ALL active touch slots so lifting finger #1 while finger #2 stays down never falsely triggers!
  uint8_t rawSlots[5 * 8] = {0};
  bool readOk = gt911ReadReg(GT911_REG_POINT_1, rawSlots, static_cast<size_t>(count) * 8);
  bool ackOk = gt911WriteReg(GT911_REG_POINT_INFO, 0);
  if (!readOk || !ackOk) return pt;

  uint16_t newMask = 0;
  int foundX = 0, foundY = 0;
  uint8_t foundTrackId = 0;
  bool foundNewContact = false;

  for (uint8_t i = 0; i < count; ++i) {
    const uint8_t* slot = rawSlots + i * 8;
    uint8_t tid = slot[0] & 0x0FU;
    uint16_t bit = static_cast<uint16_t>(1U << tid);
    newMask |= bit;
    if (!foundNewContact && (activeTrackMask_ & bit) == 0) {
      foundNewContact = true;
      foundTrackId = tid;
      foundX = static_cast<int>(slot[1]) | (static_cast<int>(slot[2]) << 8);
      foundY = static_cast<int>(slot[3]) | (static_cast<int>(slot[4]) << 8);
    }
  }

  if (foundNewContact && (now - lastTapMs_ >= TAP_COOLDOWN_MS)) {
    int lx = ui::PHYS_WIDTH - 1 - scaleCoord(foundY, 800, ui::PHYS_WIDTH - 1);
    int ly = ui::PHYS_HEIGHT - 1 - scaleCoord(foundX, 480, ui::PHYS_HEIGHT - 1);

    if (orient == core::Orientation::Landscape) {
      pt.x = lx;
      pt.y = ly;
    } else {
      pt.x = (ui::PHYS_HEIGHT - 1) - ly;
      pt.y = lx;
    }
    pt.pressed = true;
    lastTapMs_ = now;
    activeTrackMask_ = newMask;
    log("[TOUCH] tap (%d, %d) id=%u", pt.x, pt.y, foundTrackId);
  } else if (!foundNewContact) {
    // Only update mask for existing contacts (don't swallow a new contact blocked by cooldown!)
    activeTrackMask_ = newMask;
  }
  return pt;
}

ButtonEvent Hardware::pollButtons() {
  uint32_t now = millis();
  for (int i = 0; i < 3; ++i) {
    bool raw = digitalRead(BTN_PINS[i]);
    if (raw != btnLastRaw_[i]) {
      btnLastRaw_[i] = raw;
      btnChangeMs_[i] = now;
    }
    if (now - btnChangeMs_[i] >= DEBOUNCE_MS && raw != btnStable_[i]) {
      btnStable_[i] = raw;
      if (raw == LOW) {
        btnDownMs_[i] = now;
        btnLongFired_[i] = false;
      } else {
        if (btnIgnoreUntilRelease_[i]) {
          btnIgnoreUntilRelease_[i] = false;
          continue;
        }
        if (!btnLongFired_[i]) {
          if (i == 0) {
            log("[BTN] AI short");
            return ButtonEvent::AiShort;
          }
          if (i == 1) {
            log("[BTN] UP short");
            return ButtonEvent::UpShort;
          }
          if (i == 2) {
            log("[BTN] DOWN short");
            return ButtonEvent::DownShort;
          }
        }
      }
    }
    if (i == 0 && btnStable_[0] == LOW && !btnIgnoreUntilRelease_[0] && !btnLongFired_[0] &&
        (now - btnDownMs_[0] >= LONG_PRESS_MS)) {
      btnLongFired_[0] = true;
      log("[BTN] AI long");
      return ButtonEvent::AiLong;
    }
  }
  return ButtonEvent::None;
}

bool Hardware::readBq27220Word(uint8_t reg, uint16_t& val) {
  Wire1.beginTransmission(BQ27220_ADDR);
  Wire1.write(reg);
  if (Wire1.endTransmission(false) != 0) return false;
  if (Wire1.requestFrom(BQ27220_ADDR, static_cast<uint8_t>(2)) != 2) return false;
  uint8_t lo = Wire1.read();
  uint8_t hi = Wire1.read();
  val = static_cast<uint16_t>(lo) | (static_cast<uint16_t>(hi) << 8);
  return true;
}

bool Hardware::isUsbPowered() const { return digitalRead(PIN_EXTERNAL_POWER) == HIGH; }

void Hardware::readTelemetry(core::DeviceTelemetry& tel) {
  tel.usbPower = isUsbPowered();

  uint16_t soc = 0, volt = 0, curRaw = 0;
  bool socOk = readBq27220Word(REG_SOC, soc);
  bool voltOk = readBq27220Word(REG_VOLTAGE, volt);
  bool curOk = readBq27220Word(REG_CURRENT, curRaw);

  if (socOk && voltOk) {
    tel.batteryValid = true;
    tel.batteryPct = std::min<int>(100, static_cast<int>(soc));
    tel.voltageMv = static_cast<int>(volt);
  } else {
    tel.batteryValid = false;
  }

  if (curOk) {
    tel.currentValid = true;
    tel.currentMa = static_cast<int>(static_cast<int16_t>(curRaw)) * 10 / 100;
  } else {
    tel.currentValid = false;
  }

  if (shtOk_) {
    float t = 0.0f, h = 0.0f;
    if (g_sht4x.measureHighPrecision(t, h) == 0) {
      tel.envValid = true;
      tel.tempC = t;
      tel.humidityPct = h;
    } else {
      tel.envValid = false;
    }
  } else {
    tel.envValid = false;
  }
}

bool Hardware::readRtcEpoch(int64_t& outEpochSec) {
  if (!rtcOk_) return false;
  if (!i2cDevicePresent(Wire1, PCF8563_ADDR)) return false;
  if (g_rtc.lostPower()) return false;

  DateTime dt = g_rtc.now();
  if (!core::isValidCivilDate(dt.year(), dt.month(), dt.day()) ||
      dt.year() < 2025 || dt.hour() > 23 || dt.minute() > 59 || dt.second() > 59) {
    return false;
  }
  outEpochSec = static_cast<int64_t>(dt.unixtime());
  return outEpochSec >= 1735689600LL;
}

void Hardware::writeRtcEpoch(int64_t epochSec) {
  if (!rtcOk_ || epochSec < 1735689600LL) return;
  g_rtc.adjust(DateTime(static_cast<uint32_t>(epochSec)));
}

bool Hardware::enterDeepSleep(uint32_t sleepSeconds) {
  log("[PWR] Preparing deep sleep (%u s, wake on AI button)", sleepSeconds);

  // Wait up to 35s (> 30s driver BUSY timeout) for Core 0 EPD worker to finish cleanly!
  if (!waitDisplayIdle(35000)) {
    log("[PWR] Deep sleep aborted: EPD worker still busy");
    return false;
  }

  // Pause EPD worker under mutex so Core 0 cannot touch SPI while we put panel to sleep
  if (epdMutex_) {
    auto mtx = static_cast<SemaphoreHandle_t>(epdMutex_);
    xSemaphoreTake(mtx, portMAX_DELAY);
    if (pendingWork_ || workerBusy_) {
      xSemaphoreGive(mtx);
      return false;
    }
    epdPaused_ = true;
    xSemaphoreGive(mtx);
  }

  uint32_t waitStart = millis();
  while (digitalRead(PIN_BTN_AI) == LOW && (millis() - waitStart < 3000)) {
    delay(20);
  }
  if (digitalRead(PIN_BTN_AI) == LOW) {
    if (epdMutex_) {
      auto mtx = static_cast<SemaphoreHandle_t>(epdMutex_);
      xSemaphoreTake(mtx, portMAX_DELAY);
      epdPaused_ = false;
      xSemaphoreGive(mtx);
    }
    log("[PWR] Deep sleep aborted: AI button still held");
    return false;
  }

  if (displayOk_ && g_display.panelPtr()) {
    g_display.panelPtr()->sleep();
  }

  setAndHold(PIN_POWER_HOLD, HIGH);
  setAndHold(PIN_POWER_LOCK, HIGH);
  setAndHold(PIN_EPD_EN, LOW);
  setAndHold(PIN_TOUCH_EN, LOW);
  setAndHold(PIN_TOUCH_RST, LOW);
  setAndHold(PIN_MIC_EN, LOW);
  setAndHold(PIN_SD_EN, LOW);
  setAndHold(PIN_BUZZER, LOW);

  pinMode(PIN_BTN_AI, INPUT_PULLUP);
  gpio_hold_en(static_cast<gpio_num_t>(PIN_BTN_AI));
  esp_sleep_enable_ext1_wakeup_io(1ULL << PIN_BTN_AI, ESP_EXT1_WAKEUP_ANY_LOW);

  if (sleepSeconds > 0) {
    esp_sleep_enable_timer_wakeup(static_cast<uint64_t>(sleepSeconds) * 1000000ULL);
  }

  gpio_deep_sleep_hold_en();
  Serial1.flush();
  delay(30);
  esp_deep_sleep_start();
  return true;
}

}  // namespace hw
