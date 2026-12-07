#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "core/Types.h"
#include "ui/BitmapFont.h"

namespace ui {

static constexpr int PHYS_WIDTH = 800;
static constexpr int PHYS_HEIGHT = 480;

enum class Align : uint8_t { Left, Center, Right };

struct Rect {
  int x = 0;
  int y = 0;
  int w = 0;
  int h = 0;

  bool contains(int px, int py) const {
    return px >= x && px < (x + w) && py >= y && py < (y + h);
  }
};

class Canvas {
 public:
  Canvas();
  ~Canvas();

  Canvas(const Canvas&) = delete;
  Canvas& operator=(const Canvas&) = delete;

  void setOrientation(core::Orientation orient);
  core::Orientation orientation() const { return orient_; }

  int width() const { return orient_ == core::Orientation::Landscape ? PHYS_WIDTH : PHYS_HEIGHT; }
  int height() const { return orient_ == core::Orientation::Landscape ? PHYS_HEIGHT : PHYS_WIDTH; }

  void clear(bool black = false);
  void setPixel(int x, int y, bool black);
  bool getPixel(int x, int y) const;

  // Map logical canvas pixel to physical landscape (800x480) pixel
  void mapToPhysical(int lx, int ly, int& px, int& py) const;
  Rect mapRectToPhysical(const Rect& r) const;

  // Raw physical buffer (800x480, 1 bit/pixel, MSB first, 1=white, 0=black)
  const uint8_t* physicalBuffer() const { return buf_; }
  uint8_t* physicalBuffer() { return buf_; }

  // Drawing primitives
  void drawHLine(int x, int y, int w, bool black = true);
  void drawVLine(int x, int y, int h, bool black = true);
  void fillRect(int x, int y, int w, int h, bool black = true);
  void drawRect(int x, int y, int w, int h, int thickness = 1, bool black = true);
  void fillCircle(int cx, int cy, int r, bool black = true);
  void drawCircle(int cx, int cy, int r, bool black = true);
  void fillRoundRect(int x, int y, int w, int h, int r, bool black = true);
  void drawRoundRect(int x, int y, int w, int h, int r, int thickness = 1, bool black = true);
  void invertRect(int x, int y, int w, int h);

  // Icons
  void drawAlertIcon(int cx, int cy, int radius);
  void drawBatteryIcon(int x, int y, int w, int h, int pct, bool charging);
  void drawWifiIcon(int x, int y, int size, int rssi, bool connected);
  void drawCheckBox(int x, int y, int size, bool checked);
  void drawGearIcon(int cx, int cy, int r);
  void drawRefreshIcon(int cx, int cy, int r);
  void drawLockIcon(int x, int y, int w, int h);

  // Typography (UTF-8)
  int measureText(const BitmapFont& font, const char* utf8) const;
  int measureText(const BitmapFont& font, const std::string& s) const {
    return measureText(font, s.c_str());
  }
  // y is the TOP of the line box (baseline = y + font.ascent)
  void drawText(const BitmapFont& font, int x, int y, const char* utf8,
                bool black = true, Align align = Align::Left, int boxW = 0);
  void drawText(const BitmapFont& font, int x, int y, const std::string& s,
                bool black = true, Align align = Align::Left, int boxW = 0) {
    drawText(font, x, y, s.c_str(), black, align, boxW);
  }
  void drawTextTruncated(const BitmapFont& font, int x, int y, int maxW,
                         const std::string& s, bool black = true);
  // Returns number of lines drawn
  int drawTextWrapped(const BitmapFont& font, int x, int y, int maxW,
                      int maxLines, const std::string& s, bool black = true,
                      int lineSpacing = 2);

  // Utility
  static uint32_t nextUtf8(const char*& p);
  static const Glyph* findGlyph(const BitmapFont& font, uint32_t cp);

#ifdef OFFIMONITOR_NATIVE
  bool savePbm(const char* path) const;
#endif

 private:
  void ensureBuffer();

  core::Orientation orient_ = core::Orientation::Landscape;
  // 800 * 480 / 8 = 48000 bytes (allocated in PSRAM on ESP32, 1 = white, 0 = black)
  uint8_t* buf_ = nullptr;
};

}  // namespace ui
