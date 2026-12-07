#pragma once

#include <string>
#include <vector>

#include "core/StationCatalog.h"
#include "core/Types.h"
#include "ui/Canvas.h"

namespace ui {

enum class KbLayer : uint8_t {
  Lower = 0,
  Upper = 1,
  Sym1 = 2,
  Sym2 = 3,
};

enum class KbMode : uint8_t {
  Text = 0,           // Generic text / SSID
  Password = 1,       // Masked by default with Show/Hide toggle
  StationSearch = 2,  // Shows live matching stops above keyboard
};

enum class KbResult : uint8_t {
  None = 0,
  Changed = 1,        // Text changed (partial refresh input + results)
  LayerChanged = 2,   // Keyboard layer changed (partial refresh keyboard)
  Confirm = 3,        // User tapped OK / Connect
  Cancel = 4,         // User tapped Back / Cancel
  StopSelected = 5,   // StationSearch mode: user tapped a stop result
};

struct KeyDef {
  Rect rect;
  std::string label;
  std::string value;
  int special = 0;  // 0=char, 1=shift, 2=bksp, 3=sym1, 4=sym2, 5=abc, 6=space, 7=ok, 8=cancel, 9=clear, 10=showpass, 11=stopResult
  int param = 0;
};

class OnscreenKeyboard {
 public:
  void begin(KbMode mode, core::Language lang, const std::string& title,
             const std::string& subtitle = "", const std::string& initialText = "",
             const std::string& confirmLabel = "");

  void setSearchResults(const std::vector<core::StopSearchResult>& results);

  // Renders full screen (or rebuilds layout) and returns layout rects
  void render(Canvas& canvas);
  void renderTopOnly(Canvas& canvas);
  void renderKeysOnly(Canvas& canvas);

  // Handle a tap at logical coordinates (x, y)
  KbResult handleTap(int x, int y, uint16_t& outSelectedStopIdx);

  const std::string& text() const { return text_; }
  void setText(const std::string& t) { text_ = t; }
  KbMode mode() const { return mode_; }
  bool isResultArea(int x, int y) const {
    return mode_ == KbMode::StationSearch && y >= (inputBox_.y + inputBox_.h) && y < (keysTopY_ - 4);
  }
  Rect topDirtyRect(const Canvas& canvas) const;
  Rect keysDirtyRect(const Canvas& canvas) const;

 private:
  void buildLayout(int W, int H);
  static void popUtf8Char(std::string& s);

  KbMode mode_ = KbMode::Text;
  core::Language lang_ = core::Language::DE;
  KbLayer layer_ = KbLayer::Lower;
  bool shiftSticky_ = false;
  bool showPassword_ = false;

  std::string title_;
  std::string subtitle_;
  std::string text_;
  std::string confirmLabel_;
  std::vector<core::StopSearchResult> results_;

  std::vector<KeyDef> topControls_;
  std::vector<KeyDef> resultControls_;
  std::vector<KeyDef> keys_;
  int keysTopY_ = 230;
  Rect inputBox_;
};

}  // namespace ui
