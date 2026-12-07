#pragma once

#include <cstdint>

#ifndef PROGMEM
#define PROGMEM
#endif

namespace ui {

struct Glyph {
  uint32_t codepoint;
  uint8_t width;
  uint8_t height;
  int8_t xOffset;
  int8_t yOffset;
  uint8_t xAdvance;
  uint32_t bitmapOffset;
};

struct BitmapFont {
  uint8_t pxSize;
  uint8_t ascent;
  uint8_t descent;
  uint8_t lineHeight;
  uint16_t glyphCount;
  const Glyph* glyphs;
  const uint8_t* bitmap;
};

}  // namespace ui
