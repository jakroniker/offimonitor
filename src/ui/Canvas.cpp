#include "ui/Canvas.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "core/PsramAlloc.h"

#ifdef OFFIMONITOR_NATIVE
#include <cstdio>
#endif

namespace ui {

static constexpr size_t BUF_BYTES = PHYS_WIDTH * PHYS_HEIGHT / 8;

Canvas::Canvas() = default;

Canvas::~Canvas() {
  core::psramFree(buf_);
  buf_ = nullptr;
}

void Canvas::ensureBuffer() {
  if (!buf_) {
    buf_ = static_cast<uint8_t*>(core::psramAlloc(BUF_BYTES));
    if (buf_) std::memset(buf_, 0xFF, BUF_BYTES);
  }
}

void Canvas::setOrientation(core::Orientation orient) { orient_ = orient; }

void Canvas::clear(bool black) {
  ensureBuffer();
  if (!buf_) return;
  std::memset(buf_, black ? 0x00 : 0xFF, BUF_BYTES);
}

void Canvas::mapToPhysical(int lx, int ly, int& px, int& py) const {
  if (orient_ == core::Orientation::Landscape) {
    px = lx;
    py = ly;
  } else {
    // Portrait 480x800 rotated 90 deg CW: buttons on right edge
    px = ly;
    py = (PHYS_HEIGHT - 1) - lx;
  }
}

Rect Canvas::mapRectToPhysical(const Rect& r) const {
  if (orient_ == core::Orientation::Landscape) {
    int x0 = std::max(0, r.x);
    int y0 = std::max(0, r.y);
    int x1 = std::min(PHYS_WIDTH, r.x + r.w);
    int y1 = std::min(PHYS_HEIGHT, r.y + r.h);
    return {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
  }
  // Portrait (r.x, r.y, r.w, r.h) -> Landscape (px = r.y, py = 480 - (r.x + r.w), pw = r.h, ph = r.w)
  int x0 = std::max(0, r.y);
  int y0 = std::max(0, PHYS_HEIGHT - (r.x + r.w));
  int x1 = std::min(PHYS_WIDTH, r.y + r.h);
  int y1 = std::min(PHYS_HEIGHT, PHYS_HEIGHT - r.x);
  return {x0, y0, std::max(0, x1 - x0), std::max(0, y1 - y0)};
}

void Canvas::setPixel(int x, int y, bool black) {
  ensureBuffer();
  if (!buf_ || x < 0 || y < 0 || x >= width() || y >= height()) return;
  int px = 0, py = 0;
  mapToPhysical(x, y, px, py);
  if (px < 0 || py < 0 || px >= PHYS_WIDTH || py >= PHYS_HEIGHT) return;
  size_t idx = static_cast<size_t>(py) * (PHYS_WIDTH / 8) + static_cast<size_t>(px >> 3);
  uint8_t mask = static_cast<uint8_t>(0x80U >> (px & 7));
  if (black) {
    buf_[idx] &= static_cast<uint8_t>(~mask);
  } else {
    buf_[idx] |= mask;
  }
}

bool Canvas::getPixel(int x, int y) const {
  if (!buf_ || x < 0 || y < 0 || x >= width() || y >= height()) return false;
  int px = 0, py = 0;
  mapToPhysical(x, y, px, py);
  size_t idx = static_cast<size_t>(py) * (PHYS_WIDTH / 8) + static_cast<size_t>(px >> 3);
  uint8_t mask = static_cast<uint8_t>(0x80U >> (px & 7));
  return (buf_[idx] & mask) == 0;  // true = black
}

void Canvas::drawHLine(int x, int y, int w, bool black) {
  for (int i = 0; i < w; ++i) setPixel(x + i, y, black);
}

void Canvas::drawVLine(int x, int y, int h, bool black) {
  for (int i = 0; i < h; ++i) setPixel(x, y + i, black);
}

void Canvas::fillRect(int x, int y, int w, int h, bool black) {
  int x0 = std::max(0, x);
  int y0 = std::max(0, y);
  int x1 = std::min(width(), x + w);
  int y1 = std::min(height(), y + h);
  for (int yy = y0; yy < y1; ++yy) {
    for (int xx = x0; xx < x1; ++xx) {
      setPixel(xx, yy, black);
    }
  }
}

void Canvas::drawRect(int x, int y, int w, int h, int thickness, bool black) {
  if (w <= 0 || h <= 0) return;
  for (int t = 0; t < thickness; ++t) {
    drawHLine(x + t, y + t, w - 2 * t, black);
    drawHLine(x + t, y + h - 1 - t, w - 2 * t, black);
    drawVLine(x + t, y + t, h - 2 * t, black);
    drawVLine(x + w - 1 - t, y + t, h - 2 * t, black);
  }
}

void Canvas::fillCircle(int cx, int cy, int r, bool black) {
  int r2 = r * r;
  for (int dy = -r; dy <= r; ++dy) {
    for (int dx = -r; dx <= r; ++dx) {
      if (dx * dx + dy * dy <= r2) {
        setPixel(cx + dx, cy + dy, black);
      }
    }
  }
}

void Canvas::drawCircle(int cx, int cy, int r, bool black) {
  int x = r, y = 0, err = 1 - r;
  while (x >= y) {
    setPixel(cx + x, cy + y, black);
    setPixel(cx + y, cy + x, black);
    setPixel(cx - y, cy + x, black);
    setPixel(cx - x, cy + y, black);
    setPixel(cx - x, cy - y, black);
    setPixel(cx - y, cy - x, black);
    setPixel(cx + y, cy - x, black);
    setPixel(cx + x, cy - y, black);
    ++y;
    if (err < 0) {
      err += 2 * y + 1;
    } else {
      --x;
      err += 2 * (y - x + 1);
    }
  }
}

void Canvas::fillRoundRect(int x, int y, int w, int h, int r, bool black) {
  if (w <= 0 || h <= 0) return;
  r = std::min(r, std::min(w / 2, h / 2));
  if (r <= 0) {
    fillRect(x, y, w, h, black);
    return;
  }
  fillRect(x + r, y, w - 2 * r, h, black);
  fillRect(x, y + r, r, h - 2 * r, black);
  fillRect(x + w - r, y + r, r, h - 2 * r, black);
  int r2 = r * r;
  for (int dy = 0; dy <= r; ++dy) {
    for (int dx = 0; dx <= r; ++dx) {
      if (dx * dx + dy * dy <= r2) {
        setPixel(x + r - dx, y + r - dy, black);
        setPixel(x + w - 1 - r + dx, y + r - dy, black);
        setPixel(x + r - dx, y + h - 1 - r + dy, black);
        setPixel(x + w - 1 - r + dx, y + h - 1 - r + dy, black);
      }
    }
  }
}

void Canvas::drawRoundRect(int x, int y, int w, int h, int r, int thickness, bool black) {
  if (w <= 0 || h <= 0) return;
  r = std::min(r, std::min(w / 2, h / 2));
  if (r <= 0) {
    drawRect(x, y, w, h, thickness, black);
    return;
  }
  // Draw outer rounded rect then carve inner rounded rect if thickness > 0
  int rOuter = r;
  int rInner = std::max(0, r - thickness);
  int ro2 = rOuter * rOuter;
  int ri2 = rInner * rInner;
  for (int t = 0; t < thickness; ++t) {
    drawHLine(x + r, y + t, w - 2 * r, black);
    drawHLine(x + r, y + h - 1 - t, w - 2 * r, black);
    drawVLine(x + t, y + r, h - 2 * r, black);
    drawVLine(x + w - 1 - t, y + r, h - 2 * r, black);
  }
  for (int dy = 0; dy <= rOuter; ++dy) {
    for (int dx = 0; dx <= rOuter; ++dx) {
      int d2 = dx * dx + dy * dy;
      if (d2 <= ro2 && d2 >= ri2) {
        setPixel(x + rOuter - dx, y + rOuter - dy, black);
        setPixel(x + w - 1 - rOuter + dx, y + rOuter - dy, black);
        setPixel(x + rOuter - dx, y + h - 1 - rOuter + dy, black);
        setPixel(x + w - 1 - rOuter + dx, y + h - 1 - rOuter + dy, black);
      }
    }
  }
}

void Canvas::invertRect(int x, int y, int w, int h) {
  int x0 = std::max(0, x);
  int y0 = std::max(0, y);
  int x1 = std::min(width(), x + w);
  int y1 = std::min(height(), y + h);
  for (int yy = y0; yy < y1; ++yy) {
    for (int xx = x0; xx < x1; ++xx) {
      setPixel(xx, yy, !getPixel(xx, yy));
    }
  }
}

void Canvas::drawAlertIcon(int cx, int cy, int radius) {
  fillCircle(cx, cy, radius, true);
  int barW = std::max(2, radius / 3);
  int barH = std::max(4, (radius * 9) / 11);
  fillRect(cx - barW / 2, cy - (radius * 6) / 10, barW, barH, false);
  int dotR = std::max(1, radius / 6);
  fillCircle(cx, cy + (radius * 5) / 10, dotR, false);
}

void Canvas::drawBatteryIcon(int x, int y, int w, int h, int pct, bool charging) {
  int bodyW = w - 3;
  drawRect(x, y, bodyW, h, 1, true);
  fillRect(x + bodyW, y + h / 4, 3, h - (h / 2), true);
  int clamped = std::max(0, std::min(100, pct));
  int innerW = std::max(0, bodyW - 4);
  int fillW = (innerW * clamped + 50) / 100;
  if (fillW > 0) {
    fillRect(x + 2, y + 2, fillW, h - 4, true);
  }
  if (charging) {
    // Simple high-contrast lightning bolt slash in center
    int mx = x + bodyW / 2;
    int my = y + h / 2;
    for (int d = -2; d <= 2; ++d) {
      setPixel(mx - d, my + d, !getPixel(mx - d, my + d));
      setPixel(mx - d + 1, my + d, !getPixel(mx - d + 1, my + d));
    }
  }
}

void Canvas::drawWifiIcon(int x, int y, int size, int rssi, bool connected) {
  int bars = 0;
  if (connected) {
    if (rssi >= -60)
      bars = 4;
    else if (rssi >= -72)
      bars = 3;
    else if (rssi >= -82)
      bars = 2;
    else
      bars = 1;
  }
  int barW = std::max(2, (size - 6) / 4);
  int gap = 2;
  for (int i = 0; i < 4; ++i) {
    int bh = ((i + 1) * size) / 4;
    int bx = x + i * (barW + gap);
    int by = y + size - bh;
    if (i < bars) {
      fillRect(bx, by, barW, bh, true);
    } else {
      drawRect(bx, by, barW, bh, 1, true);
    }
  }
  if (!connected) {
    // Diagonal slash
    for (int i = 0; i < size; ++i) {
      setPixel(x + i, y + size - 1 - i, true);
      setPixel(x + i, y + size - 2 - i, true);
    }
  }
}

void Canvas::drawCheckBox(int x, int y, int size, bool checked) {
  drawRoundRect(x, y, size, size, 4, 2, true);
  if (checked) {
    fillRoundRect(x + 3, y + 3, size - 6, size - 6, 2, true);
    // White checkmark inside
    int x1 = x + size / 4;
    int y1 = y + size / 2;
    int x2 = x + (size * 45) / 100;
    int y2 = y + (size * 72) / 100;
    int x3 = x + (size * 78) / 100;
    int y3 = y + (size * 28) / 100;
    for (int t = 0; t <= 10; ++t) {
      int px = x1 + (x2 - x1) * t / 10;
      int py = y1 + (y2 - y1) * t / 10;
      fillRect(px - 1, py - 1, 3, 3, false);
    }
    for (int t = 0; t <= 12; ++t) {
      int px = x2 + (x3 - x2) * t / 12;
      int py = y2 + (y3 - y2) * t / 12;
      fillRect(px - 1, py - 1, 3, 3, false);
    }
  }
}

void Canvas::drawGearIcon(int cx, int cy, int r) {
  fillCircle(cx, cy, r - 2, true);
  for (int i = 0; i < 8; ++i) {
    float a = static_cast<float>(i) * 3.14159265f / 4.0f;
    int tx = cx + static_cast<int>(std::round(std::cos(a) * r));
    int ty = cy + static_cast<int>(std::round(std::sin(a) * r));
    fillRect(tx - 1, ty - 1, 3, 3, true);
  }
  fillCircle(cx, cy, std::max(2, r / 3), false);
}

void Canvas::drawRefreshIcon(int cx, int cy, int r) {
  drawCircle(cx, cy, r, true);
  drawCircle(cx, cy, r - 1, true);
  fillRect(cx + 1, cy - r - 2, r + 2, r, false);
  // Arrowhead at top-right
  fillRect(cx + r - 3, cy - 3, 5, 5, true);
}

void Canvas::drawLockIcon(int x, int y, int w, int h) {
  int shackleH = h / 2;
  int bodyY = y + shackleH;
  int bodyH = h - shackleH;
  drawRoundRect(x + 2, y, w - 4, shackleH + 3, (w - 4) / 2, 2, true);
  fillRoundRect(x, bodyY, w, bodyH, 2, true);
}

uint32_t Canvas::nextUtf8(const char*& p) {
  unsigned char c = static_cast<unsigned char>(*p);
  if (c == 0) return 0;
  if (c < 0x80) {
    ++p;
    return c;
  }
  if ((c & 0xE0) == 0xC0 && p[1]) {
    uint32_t cp = ((c & 0x1FU) << 6) | (static_cast<unsigned char>(p[1]) & 0x3FU);
    p += 2;
    return cp;
  }
  if ((c & 0xF0) == 0xE0 && p[1] && p[2]) {
    uint32_t cp = ((c & 0x0FU) << 12) |
                  ((static_cast<unsigned char>(p[1]) & 0x3FU) << 6) |
                  (static_cast<unsigned char>(p[2]) & 0x3FU);
    p += 3;
    return cp;
  }
  if ((c & 0xF8) == 0xF0 && p[1] && p[2] && p[3]) {
    uint32_t cp = ((c & 0x07U) << 18) |
                  ((static_cast<unsigned char>(p[1]) & 0x3FU) << 12) |
                  ((static_cast<unsigned char>(p[2]) & 0x3FU) << 6) |
                  (static_cast<unsigned char>(p[3]) & 0x3FU);
    p += 4;
    return cp;
  }
  ++p;
  return '?';
}

const Glyph* Canvas::findGlyph(const BitmapFont& font, uint32_t cp) {
  int lo = 0;
  int hi = static_cast<int>(font.glyphCount) - 1;
  while (lo <= hi) {
    int mid = (lo + hi) >> 1;
    uint32_t mcp = font.glyphs[mid].codepoint;
    if (mcp == cp) return &font.glyphs[mid];
    if (mcp < cp)
      lo = mid + 1;
    else
      hi = mid - 1;
  }
  // Fallback to '?'
  if (cp != '?') return findGlyph(font, '?');
  return nullptr;
}

int Canvas::measureText(const BitmapFont& font, const char* utf8) const {
  if (!utf8) return 0;
  int w = 0;
  const char* p = utf8;
  while (*p) {
    uint32_t cp = nextUtf8(p);
    const Glyph* g = findGlyph(font, cp);
    if (g) w += g->xAdvance;
  }
  return w;
}

void Canvas::drawText(const BitmapFont& font, int x, int y, const char* utf8,
                      bool black, Align align, int boxW) {
  if (!utf8) return;
  int startX = x;
  if (align == Align::Center) {
    int tw = measureText(font, utf8);
    startX = x + (boxW - tw) / 2;
  } else if (align == Align::Right) {
    int tw = measureText(font, utf8);
    startX = x + boxW - tw;
  }

  int curX = startX;
  int baseline = y + font.ascent;
  const char* p = utf8;
  while (*p) {
    uint32_t cp = nextUtf8(p);
    const Glyph* g = findGlyph(font, cp);
    if (!g) continue;

    if (g->width > 0 && g->height > 0) {
      int rowBytes = (g->width + 7) >> 3;
      int gx0 = curX + g->xOffset;
      int gy0 = baseline + g->yOffset;
      const uint8_t* bm = font.bitmap + g->bitmapOffset;
      for (int row = 0; row < g->height; ++row) {
        int dy = gy0 + row;
        const uint8_t* rptr = bm + row * rowBytes;
        for (int col = 0; col < g->width; ++col) {
          if (rptr[col >> 3] & (0x80U >> (col & 7))) {
            setPixel(gx0 + col, dy, black);
          }
        }
      }
    }
    curX += g->xAdvance;
  }
}

void Canvas::drawTextTruncated(const BitmapFont& font, int x, int y, int maxW,
                               const std::string& s, bool black) {
  if (measureText(font, s) <= maxW) {
    drawText(font, x, y, s, black);
    return;
  }
  const std::string ellipsis = "…";
  int ellW = measureText(font, ellipsis);
  int limit = std::max(0, maxW - ellW);
  std::string out;
  const char* p = s.c_str();
  int curW = 0;
  while (*p) {
    const char* prev = p;
    uint32_t cp = nextUtf8(p);
    const Glyph* g = findGlyph(font, cp);
    int adv = g ? g->xAdvance : 0;
    if (curW + adv > limit) break;
    out.append(prev, p - prev);
    curW += adv;
  }
  while (!out.empty() && out.back() == ' ') out.pop_back();
  out += ellipsis;
  drawText(font, x, y, out, black);
}

int Canvas::drawTextWrapped(const BitmapFont& font, int x, int y, int maxW,
                            int maxLines, const std::string& s, bool black,
                            int lineSpacing) {
  if (s.empty() || maxLines <= 0) return 0;
  std::vector<std::string> words;
  std::string cur;
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
      if (!cur.empty()) {
        words.push_back(cur);
        cur.clear();
      }
      if (c == '\n') words.push_back("\n");
    } else {
      cur.push_back(c);
    }
  }
  if (!cur.empty()) words.push_back(cur);

  int linesDrawn = 0;
  std::string line;
  size_t i = 0;
  while (i < words.size() && linesDrawn < maxLines) {
    if (words[i] == "\n") {
      drawText(font, x, y + linesDrawn * (font.lineHeight + lineSpacing), line, black);
      line.clear();
      ++linesDrawn;
      ++i;
      continue;
    }
    std::string candidate = line.empty() ? words[i] : (line + " " + words[i]);
    if (measureText(font, candidate) <= maxW) {
      line = candidate;
      ++i;
    } else {
      if (line.empty()) {
        // Single long word: truncate on this line
        drawTextTruncated(font, x, y + linesDrawn * (font.lineHeight + lineSpacing), maxW, words[i], black);
        ++linesDrawn;
        ++i;
      } else {
        if (linesDrawn == maxLines - 1) {
          // Last allowed line: append remaining words and truncate with ellipsis
          std::string rest = line;
          while (i < words.size() && words[i] != "\n") {
            rest += " " + words[i];
            ++i;
          }
          drawTextTruncated(font, x, y + linesDrawn * (font.lineHeight + lineSpacing), maxW, rest, black);
          ++linesDrawn;
          return linesDrawn;
        }
        drawText(font, x, y + linesDrawn * (font.lineHeight + lineSpacing), line, black);
        line.clear();
        ++linesDrawn;
      }
    }
  }
  if (!line.empty() && linesDrawn < maxLines) {
    drawText(font, x, y + linesDrawn * (font.lineHeight + lineSpacing), line, black);
    ++linesDrawn;
  }
  return linesDrawn;
}

#ifdef OFFIMONITOR_NATIVE
bool Canvas::savePbm(const char* path) const {
  FILE* f = std::fopen(path, "wb");
  if (!f) return false;
  int w = width();
  int h = height();
  std::fprintf(f, "P4\n%d %d\n", w, h);
  int rowBytes = (w + 7) / 8;
  std::vector<uint8_t> row(rowBytes, 0);
  for (int y = 0; y < h; ++y) {
    std::fill(row.begin(), row.end(), 0);
    for (int x = 0; x < w; ++x) {
      if (getPixel(x, y)) {  // PBM: 1 = black, 0 = white
        row[x >> 3] |= static_cast<uint8_t>(0x80U >> (x & 7));
      }
    }
    std::fwrite(row.data(), 1, rowBytes, f);
  }
  std::fclose(f);
  return true;
}
#endif

}  // namespace ui
