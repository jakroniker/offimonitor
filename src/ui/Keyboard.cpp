#include "ui/Keyboard.h"

#include <algorithm>

#include "core/I18n.h"
#include "fonts/Fonts.h"

namespace ui {

namespace {

struct RowSpec {
  std::vector<const char*> keys;
};

void getAlphaRows(core::Language lang, bool upper, std::vector<const char*>& r1,
                  std::vector<const char*>& r2, std::vector<const char*>& r3) {
  if (lang == core::Language::DE) {
    if (!upper) {
      r1 = {"q", "w", "e", "r", "t", "z", "u", "i", "o", "p", "ü"};
      r2 = {"a", "s", "d", "f", "g", "h", "j", "k", "l", "ö", "ä"};
      r3 = {"y", "x", "c", "v", "b", "n", "m"};
    } else {
      r1 = {"Q", "W", "E", "R", "T", "Z", "U", "I", "O", "P", "Ü"};
      r2 = {"A", "S", "D", "F", "G", "H", "J", "K", "L", "Ö", "Ä"};
      r3 = {"Y", "X", "C", "V", "B", "N", "M"};
    }
  } else {
    if (!upper) {
      r1 = {"q", "w", "e", "r", "t", "y", "u", "i", "o", "p"};
      r2 = {"a", "s", "d", "f", "g", "h", "j", "k", "l"};
      r3 = {"z", "x", "c", "v", "b", "n", "m"};
    } else {
      r1 = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P"};
      r2 = {"A", "S", "D", "F", "G", "H", "J", "K", "L"};
      r3 = {"Z", "X", "C", "V", "B", "N", "M"};
    }
  }
}

void getSymRows(bool sym2, std::vector<const char*>& r1,
                std::vector<const char*>& r2, std::vector<const char*>& r3) {
  if (!sym2) {
    r1 = {"1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
    r2 = {"!", "@", "#", "$", "%", "&", "*", "(", ")", "-"};
    r3 = {"_", "+", "=", "/", ":", ";", ",", ".", "?"};
  } else {
    r1 = {"[", "]", "{", "}", "<", ">", "^", "~", "\\", "|"};
    r2 = {"\"", "'", "`", "€", "§", "°", "·", "ß", "!", "?"};
    r3 = {"ä", "ö", "ü", "Ä", "Ö", "Ü", "@", "#", "$"};
  }
}

}  // namespace

void OnscreenKeyboard::begin(KbMode mode, core::Language lang, const std::string& title,
                             const std::string& subtitle, const std::string& initialText,
                             const std::string& confirmLabel) {
  mode_ = mode;
  lang_ = lang;
  layer_ = KbLayer::Lower;
  shiftSticky_ = false;
  showPassword_ = false;
  title_ = title;
  subtitle_ = subtitle;
  text_ = initialText;
  confirmLabel_ = confirmLabel.empty() ? core::tr(lang, core::Str::Done) : confirmLabel;
  results_.clear();
}

void OnscreenKeyboard::setSearchResults(const std::vector<core::StopSearchResult>& results) {
  results_ = results;
}

void OnscreenKeyboard::popUtf8Char(std::string& s) {
  if (s.empty()) return;
  size_t i = s.size() - 1;
  while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) {
    --i;
  }
  s.resize(i);
}

void OnscreenKeyboard::buildLayout(int W, int H) {
  topControls_.clear();
  resultControls_.clear();
  keys_.clear();

  const bool portrait = (H > W);
  const int pad = portrait ? 10 : 14;
  const int keyGap = portrait ? 4 : 6;
  const int rowH = portrait ? 58 : 54;
  const int kbHeight = rowH * 4 + keyGap * 3 + 12;
  keysTopY_ = H - kbHeight;

  if (mode_ == KbMode::StationSearch) {
    // Compact top bar: [←] [ Search box ] [×]
    int topY = 10;
    int barH = 44;
    int backW = 54;
    int clearW = 46;
    topControls_.push_back({{pad, topY, backW, barH}, "←", "", 8, 0});
    int boxX = pad + backW + 8;
    int boxW = W - boxX - pad - clearW - 6;
    inputBox_ = {boxX, topY, boxW, barH};
    topControls_.push_back({{boxX + boxW + 6, topY, clearW, barH}, "×", "", 9, 0});

    // Live results list between top bar and keyboard
    int listY = topY + barH + 8;
    int listH = keysTopY_ - listY - 8;
    int maxShow = portrait ? 6 : 3;
    int itemGap = 6;
    int itemH = (listH - itemGap * (maxShow - 1)) / maxShow;
    itemH = std::max(44, std::min(68, itemH));
    int count = std::min<int>(maxShow, static_cast<int>(results_.size()));
    for (int i = 0; i < count; ++i) {
      int ry = listY + i * (itemH + itemGap);
      resultControls_.push_back({{pad, ry, W - 2 * pad, itemH}, results_[i].stopName,
                                 results_[i].linesSummary, 11, results_[i].stopIdx});
    }
  } else {
    // Text / Password mode: Header + Subtitle + Input Box + Clear/Show buttons
    int topY = 12;
    int backW = portrait ? 88 : 108;
    topControls_.push_back({{pad, topY, backW, 40},
                            std::string("← ") + core::tr(lang_, core::Str::Back), "", 8, 0});

    int boxY = portrait ? 120 : 94;
    int boxH = 54;
    int clearW = 48;
    int showW = (mode_ == KbMode::Password) ? (portrait ? 96 : 114) : 0;
    int rightUsed = clearW + (showW > 0 ? showW + 8 : 0);
    inputBox_ = {pad, boxY, W - 2 * pad - rightUsed - 8, boxH};
    int curX = inputBox_.x + inputBox_.w + 8;
    topControls_.push_back({{curX, boxY, clearW, boxH}, "×", "", 9, 0});
    if (showW > 0) {
      curX += clearW + 8;
      topControls_.push_back({{curX, boxY, showW, boxH},
                              showPassword_ ? core::tr(lang_, core::Str::WifiHidePass)
                                            : core::tr(lang_, core::Str::WifiShowPass),
                              "", 10, 0});
    }
  }

  // Build 4 keyboard rows
  std::vector<const char*> r1, r2, r3;
  bool isAlpha = (layer_ == KbLayer::Lower || layer_ == KbLayer::Upper);
  if (isAlpha) {
    getAlphaRows(lang_, layer_ == KbLayer::Upper, r1, r2, r3);
  } else {
    getSymRows(layer_ == KbLayer::Sym2, r1, r2, r3);
  }

  const int availW = W - 2 * pad;
  auto addUniformRow = [&](int rowIdx, const std::vector<const char*>& labels, int inset) {
    int y = keysTopY_ + rowIdx * (rowH + keyGap);
    int n = static_cast<int>(labels.size());
    int rowW = availW - 2 * inset;
    int kw = (rowW - keyGap * (n - 1)) / n;
    int startX = pad + (availW - (kw * n + keyGap * (n - 1))) / 2;
    for (int i = 0; i < n; ++i) {
      keys_.push_back({{startX + i * (kw + keyGap), y, kw, rowH}, labels[i], labels[i], 0, 0});
    }
  };

  addUniformRow(0, r1, 0);
  int r2Inset = (r2.size() < r1.size()) ? (availW / 24) : 0;
  addUniformRow(1, r2, r2Inset);

  // Row 3: [Shift or #+=] + middle keys + [Backspace]
  {
    int y = keysTopY_ + 2 * (rowH + keyGap);
    int modW = portrait ? 60 : 94;
    int n = static_cast<int>(r3.size());
    int midAvail = availW - 2 * modW - 2 * keyGap;
    int kw = (midAvail - keyGap * (n - 1)) / n;
    int midTotal = kw * n + keyGap * (n - 1);
    int midStart = pad + modW + keyGap + (midAvail - midTotal) / 2;

    if (isAlpha) {
      keys_.push_back({{pad, y, modW, rowH}, (layer_ == KbLayer::Upper) ? "↑" : "⇧", "", 1, 0});
    } else if (layer_ == KbLayer::Sym1) {
      keys_.push_back({{pad, y, modW, rowH}, "#+=", "", 4, 0});
    } else {
      keys_.push_back({{pad, y, modW, rowH}, "123", "", 3, 0});
    }
    for (int i = 0; i < n; ++i) {
      keys_.push_back({{midStart + i * (kw + keyGap), y, kw, rowH}, r3[i], r3[i], 0, 0});
    }
    keys_.push_back({{W - pad - modW, y, modW, rowH}, "⌫", "", 2, 0});
  }

  // Row 4: [123/ABC] [Space] [extra key (. or ß)] [OK/Confirm or '-' in StationSearch]
  {
    int y = keysTopY_ + 3 * (rowH + keyGap);
    int modeW = portrait ? 74 : 112;
    int extraW = portrait ? 46 : 64;
    int okW = (mode_ == KbMode::StationSearch) ? (portrait ? 60 : 76) : (portrait ? 118 : 168);
    int spaceW = availW - modeW - extraW - okW - 3 * keyGap;

    int x = pad;
    if (isAlpha) {
      keys_.push_back({{x, y, modeW, rowH}, "123", "", 3, 0});
    } else {
      keys_.push_back({{x, y, modeW, rowH}, "ABC", "", 5, 0});
    }
    x += modeW + keyGap;
    keys_.push_back({{x, y, spaceW, rowH},
                     lang_ == core::Language::DE ? "Leerzeichen" : "Space", " ", 6, 0});
    x += spaceW + keyGap;
    if (mode_ == KbMode::StationSearch && isAlpha && lang_ == core::Language::DE) {
      keys_.push_back({{x, y, extraW, rowH}, "ß", "ß", 0, 0});
    } else {
      keys_.push_back({{x, y, extraW, rowH}, ".", ".", 0, 0});
    }
    x += extraW + keyGap;
    if (mode_ == KbMode::StationSearch) {
      // Back is already top-left (←); bottom-right gives '-' for hyphenated Vienna stop names
      keys_.push_back({{x, y, okW, rowH}, "-", "-", 0, 0});
    } else {
      keys_.push_back({{x, y, okW, rowH}, confirmLabel_, "", 7, 0});
    }
  }
}

Rect OnscreenKeyboard::topDirtyRect(const Canvas& canvas) const {
  if (mode_ == KbMode::StationSearch) {
    return {0, 0, canvas.width(), std::max(0, keysTopY_ - 5)};
  }
  // In Text / Password mode, only the input box row (inputBox + Clear + Show/Hide) changes!
  return {0, std::max(0, inputBox_.y - 2), canvas.width(), inputBox_.h + 4};
}

Rect OnscreenKeyboard::keysDirtyRect(const Canvas& canvas) const {
  return {0, keysTopY_ - 4, canvas.width(), canvas.height() - (keysTopY_ - 4)};
}

void OnscreenKeyboard::renderTopOnly(Canvas& canvas) {
  const int W = canvas.width();
  const int H = canvas.height();
  buildLayout(W, H);

  // Stop above keysTopY_ - 4 so the keyboard divider line is never erased
  canvas.fillRect(0, 0, W, std::max(0, keysTopY_ - 5), false);

  if (mode_ == KbMode::StationSearch) {
    // Draw Back and Clear buttons
    for (const auto& c : topControls_) {
      canvas.drawRoundRect(c.rect.x, c.rect.y, c.rect.w, c.rect.h, 8, 2, true);
      canvas.drawText(font_bold_24, c.rect.x, c.rect.y + (c.rect.h - font_bold_24.lineHeight) / 2,
                      c.label, true, Align::Center, c.rect.w);
    }
    // Search input box
    canvas.drawRoundRect(inputBox_.x, inputBox_.y, inputBox_.w, inputBox_.h, 8, 2, true);
    int ty = inputBox_.y + (inputBox_.h - font_reg_20.lineHeight) / 2;
    if (text_.empty()) {
      canvas.drawTextTruncated(font_reg_20, inputBox_.x + 12, ty, inputBox_.w - 24,
                               core::tr(lang_, core::Str::StopsSearchHint), true);
    } else {
      canvas.drawTextTruncated(font_bold_24, inputBox_.x + 12,
                               inputBox_.y + (inputBox_.h - font_bold_24.lineHeight) / 2,
                               inputBox_.w - 24, text_ + "|", true);
    }

    // Live stop search results
    if (resultControls_.empty()) {
      int cy = inputBox_.y + inputBox_.h + 40;
      canvas.drawText(font_reg_20, 0, cy,
                      text_.empty() ? core::tr(lang_, core::Str::StopsTypeToSearch)
                                    : core::tr(lang_, core::Str::StopsNoMatch),
                      true, Align::Center, W);
    } else {
      for (const auto& rc : resultControls_) {
        canvas.drawRoundRect(rc.rect.x, rc.rect.y, rc.rect.w, rc.rect.h, 8, 2, true);
        if (rc.rect.h >= 58) {
          // Two-line card (portrait)
          canvas.drawTextTruncated(font_bold_24, rc.rect.x + 14, rc.rect.y + 6,
                                   rc.rect.w - 40, rc.label, true);
          canvas.drawTextTruncated(font_reg_16, rc.rect.x + 14, rc.rect.y + 36,
                                   rc.rect.w - 40, rc.value, true);
        } else {
          // Single-line compact card (landscape)
          int nameMax = (rc.rect.w * 56) / 100;
          int linesMax = rc.rect.w - nameMax - 48;
          canvas.drawTextTruncated(font_bold_24, rc.rect.x + 14,
                                   rc.rect.y + (rc.rect.h - font_bold_24.lineHeight) / 2,
                                   nameMax, rc.label, true);
          canvas.drawTextTruncated(font_reg_16, rc.rect.x + 20 + nameMax,
                                   rc.rect.y + (rc.rect.h - font_reg_16.lineHeight) / 2,
                                   linesMax, rc.value, true);
        }
        canvas.drawText(font_bold_24, rc.rect.x + rc.rect.w - 28,
                        rc.rect.y + (rc.rect.h - font_bold_24.lineHeight) / 2, "→", true);
      }
    }
  } else {
    // Text / Password mode header
    const bool portrait = (H > W);
    int pad = portrait ? 10 : 14;
    for (const auto& c : topControls_) {
      canvas.drawRoundRect(c.rect.x, c.rect.y, c.rect.w, c.rect.h, 8, 2, true);
      const BitmapFont& f = (c.special == 9) ? font_bold_24 : font_bold_18;
      canvas.drawText(f, c.rect.x, c.rect.y + (c.rect.h - f.lineHeight) / 2,
                      c.label, true, Align::Center, c.rect.w);
    }

    int titleX = pad + (portrait ? 98 : 122);
    canvas.drawTextTruncated(font_bold_24, titleX, 16, W - titleX - pad, title_, true);
    if (!subtitle_.empty()) {
      canvas.drawTextTruncated(font_reg_16, pad, portrait ? 68 : 60, W - 2 * pad, subtitle_, true);
    }

    // Input box
    canvas.drawRoundRect(inputBox_.x, inputBox_.y, inputBox_.w, inputBox_.h, 8, 2, true);
    std::string shown;
    if (mode_ == KbMode::Password && !showPassword_) {
      // Count UTF-8 chars for bullets
      const char* p = text_.c_str();
      while (*p) {
        Canvas::nextUtf8(p);
        shown += "•";
      }
    } else {
      shown = text_;
    }
    shown += "|";
    // If longer than box, show trailing tail so user sees what they type
    int maxTextW = inputBox_.w - 24;
    while (canvas.measureText(font_bold_24, shown) > maxTextW && shown.size() > 4) {
      const char* p = shown.c_str();
      Canvas::nextUtf8(p);
      shown.erase(0, static_cast<size_t>(p - shown.c_str()));
    }
    canvas.drawText(font_bold_24, inputBox_.x + 12,
                    inputBox_.y + (inputBox_.h - font_bold_24.lineHeight) / 2, shown, true);
  }
}

void OnscreenKeyboard::renderKeysOnly(Canvas& canvas) {
  const int W = canvas.width();
  const int H = canvas.height();
  buildLayout(W, H);

  canvas.fillRect(0, keysTopY_ - 4, W, H - (keysTopY_ - 4), false);
  canvas.drawHLine(0, keysTopY_ - 4, W, true);

  for (const auto& k : keys_) {
    bool inverted = (k.special == 7) || (k.special == 1 && layer_ == KbLayer::Upper);
    if (inverted) {
      canvas.fillRoundRect(k.rect.x, k.rect.y, k.rect.w, k.rect.h, 7, true);
    } else {
      canvas.drawRoundRect(k.rect.x, k.rect.y, k.rect.w, k.rect.h, 7, 2, true);
    }

    const BitmapFont* f = &font_bold_24;
    if (k.special == 6 || k.special == 3 || k.special == 4 || k.special == 5 ||
        k.special == 7 || k.special == 8) {
      f = &font_bold_18;
      if (canvas.measureText(*f, k.label) > k.rect.w - 8) {
        f = &font_reg_16;
      }
      if (canvas.measureText(*f, k.label) > k.rect.w - 6) {
        f = &font_reg_14;
      }
    } else if (canvas.measureText(*f, k.label) > k.rect.w - 6) {
      f = &font_bold_18;
    }

    int ty = k.rect.y + (k.rect.h - f->lineHeight) / 2;
    canvas.drawText(*f, k.rect.x, ty, k.label, !inverted, Align::Center, k.rect.w);
  }
}

void OnscreenKeyboard::render(Canvas& canvas) {
  canvas.clear(false);
  renderTopOnly(canvas);
  renderKeysOnly(canvas);
}

KbResult OnscreenKeyboard::handleTap(int x, int y, uint16_t& outSelectedStopIdx) {
  // Check top controls
  for (const auto& c : topControls_) {
    if (c.rect.contains(x, y)) {
      if (c.special == 8) return KbResult::Cancel;
      if (c.special == 9) {
        if (!text_.empty()) {
          text_.clear();
          return KbResult::Changed;
        }
        return KbResult::None;
      }
      if (c.special == 10) {
        showPassword_ = !showPassword_;
        return KbResult::Changed;
      }
    }
  }

  // Check station search result cards
  for (const auto& rc : resultControls_) {
    if (rc.rect.contains(x, y)) {
      outSelectedStopIdx = static_cast<uint16_t>(rc.param);
      return KbResult::StopSelected;
    }
  }

  // Check keyboard keys
  for (const auto& k : keys_) {
    if (k.rect.contains(x, y)) {
      switch (k.special) {
        case 0:  // character
        case 6:  // space
        {
          size_t maxBytes = (mode_ == KbMode::Password) ? 64 : ((mode_ == KbMode::Text) ? 32 : 48);
          if (text_.size() + k.value.size() <= maxBytes) {
            text_ += k.value;
            if (layer_ == KbLayer::Upper && !shiftSticky_) {
              layer_ = KbLayer::Lower;
              return KbResult::LayerChanged;
            }
            return KbResult::Changed;
          }
          return KbResult::None;
        }
        case 1:  // shift
          if (layer_ == KbLayer::Lower) {
            layer_ = KbLayer::Upper;
            shiftSticky_ = false;
          } else {
            layer_ = KbLayer::Lower;
            shiftSticky_ = false;
          }
          return KbResult::LayerChanged;
        case 2:  // backspace
          if (!text_.empty()) {
            popUtf8Char(text_);
            return KbResult::Changed;
          }
          return KbResult::None;
        case 3:  // 123
          layer_ = KbLayer::Sym1;
          return KbResult::LayerChanged;
        case 4:  // #+=
          layer_ = KbLayer::Sym2;
          return KbResult::LayerChanged;
        case 5:  // ABC
          layer_ = KbLayer::Lower;
          return KbResult::LayerChanged;
        case 7:  // OK / Confirm
          return KbResult::Confirm;
        case 8:  // Cancel
          return KbResult::Cancel;
        default:
          return KbResult::None;
      }
    }
  }

  return KbResult::None;
}

}  // namespace ui
