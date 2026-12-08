#include "ui/Screens.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>

#include "core/I18n.h"
#include "fonts/Fonts.h"

#ifndef OFFIMONITOR_VERSION
#define OFFIMONITOR_VERSION "1.1.0"
#endif
#ifndef OFFIMONITOR_DEV_NAME
#define OFFIMONITOR_DEV_NAME "Jakob Roniger"
#endif
#ifndef OFFIMONITOR_DEV_EMAIL
#define OFFIMONITOR_DEV_EMAIL "jakob@roniger.eu"
#endif

namespace ui {

namespace {

std::string fmtMinutesHHMM(uint16_t mins) {
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%02u:%02u", (mins / 60) % 24, mins % 60);
  return buf;
}

std::string fmtInterval(uint16_t sec, core::Language lang) {
  if (sec < 60) return std::to_string(sec) + " s";
  return std::to_string(sec / 60) + (lang == core::Language::EN ? " min" : " min");
}

void drawButton(Canvas& c, const Rect& r, const std::string& label, bool primary,
                const BitmapFont& font, TapList& taps, Action act, int param = 0) {
  if (primary) {
    c.fillRoundRect(r.x, r.y, r.w, r.h, 8, true);
  } else {
    c.drawRoundRect(r.x, r.y, r.w, r.h, 8, 2, true);
  }
  const BitmapFont* f = &font;
  if (c.measureText(*f, label) > r.w - 16) f = &font_bold_18;
  if (c.measureText(*f, label) > r.w - 12) f = &font_reg_16;
  c.drawText(*f, r.x, r.y + (r.h - f->lineHeight) / 2, label, !primary, Align::Center, r.w);
  if (act != Action::None) {
    taps.push_back({r, act, param});
  }
}

// Shared page header with optional Back button and step tag
int drawHeader(Canvas& c, const std::string& title, const std::string& rightTag,
               bool showBack, core::Language lang, TapList& taps, Action backAct = Action::Back) {
  const int W = c.width();
  const int pad = (W < 600) ? 14 : 20;
  const int headerH = 56;
  int titleX = pad;

  if (showBack) {
    Rect br = {pad, 8, (W < 600) ? 92 : 112, 40};
    drawButton(c, br, std::string("← ") + core::tr(lang, core::Str::Back), false,
               font_bold_18, taps, backAct);
    titleX = br.x + br.w + 14;
  }

  int rightW = 0;
  if (!rightTag.empty()) {
    rightW = c.measureText(font_reg_16, rightTag) + 12;
    c.drawText(font_reg_16, W - pad - rightW + 12, 20, rightTag, true);
  }

  c.drawTextTruncated(font_bold_24, titleX, 14, W - titleX - pad - rightW, title, true);
  c.drawHLine(0, headerH, W, true);
  c.drawHLine(0, headerH + 1, W, true);
  return headerH + 2;
}

void drawLogoBadge(Canvas& c, int x, int y, int size) {
  c.fillRoundRect(x, y, size, size, size / 5, true);
  const BitmapFont& f = (size >= 84) ? font_bold_68 : (size >= 60 ? font_bold_48 : font_bold_32);
  c.drawText(f, x, y + (size - f.lineHeight) / 2, "Ö", false, Align::Center, size);
}

void drawLineBadge(Canvas& c, int x, int y, int size, const std::string& line,
                   core::Provider provider = core::Provider::WienerLinien) {
  if (provider == core::Provider::Oebb && line == "S") {
    // Iconic Vienna S-Bahn roundel (solid black circle with bold white "S")
    int r = size / 2;
    c.fillCircle(x + r, y + r, r, true);
    const BitmapFont* f = &font_bold_68;
    if (size <= 48) {
      f = &font_bold_24;
    } else if (size <= 76) {
      f = &font_bold_32;
    } else if (size <= 98) {
      f = &font_bold_48;
    }
    if (c.measureText(*f, line) > size - 14) f = &font_bold_48;
    if (c.measureText(*f, line) > size - 12) f = &font_bold_32;
    if (c.measureText(*f, line) > size - 10) f = &font_bold_24;
    if (c.measureText(*f, line) > size - 8) f = &font_bold_18;
    c.drawText(*f, x, y + (size - f->lineHeight) / 2, line, false, Align::Center, size);
    return;
  }

  c.fillRoundRect(x, y, size, size, std::max(6, size / 12), true);
  if (provider == core::Provider::Oebb && size >= 34) {
    // Inner white hairline frame distinguishes ÖBB rail badges from Wiener Linien badges
    int inset = (size >= 64) ? 4 : 3;
    c.drawRoundRect(x + inset, y + inset, size - 2 * inset, size - 2 * inset,
                    std::max(4, (size - 2 * inset) / 12), (size >= 64) ? 2 : 1, false);
  }
  const BitmapFont* f = &font_bold_68;
  if (size <= 48) {
    f = &font_bold_24;
  } else if (size <= 76) {
    f = &font_bold_32;
  } else if (size <= 98) {
    f = &font_bold_48;
  }
  int pad = (provider == core::Provider::Oebb) ? 16 : 12;
  if (c.measureText(*f, line) > size - pad) f = &font_bold_48;
  if (c.measureText(*f, line) > size - pad) f = &font_bold_32;
  if (c.measureText(*f, line) > size - (pad - 2)) f = &font_bold_24;
  if (c.measureText(*f, line) > size - (pad - 4)) f = &font_bold_18;
  if (c.measureText(*f, line) > size - 6) f = &font_reg_14;
  c.drawText(*f, x, y + (size - f->lineHeight) / 2, line, false, Align::Center, size);
}

bool isLineSelected(const core::AppConfig& cfg, const core::PlatformInfo& p) {
  for (uint8_t i = 0; i < cfg.lineCount && i < core::MAX_SELECTED_LINES; ++i) {
    if (core::isSameSelectionKey(cfg.lines[i], p.provider, p.rbl, p.line, p.dirEva, p.productsMask)) {
      return true;
    }
  }
  return false;
}

}  // namespace

Action Screens::hitTest(const TapList& taps, int x, int y, int& outParam) {
  for (const auto& t : taps) {
    if (t.rect.contains(x, y)) {
      outParam = t.param;
      return t.action;
    }
  }
  outParam = 0;
  return Action::None;
}

// ---------------------------------------------------------------------------
// 1. Onboarding Step 1: Welcome & Language
// ---------------------------------------------------------------------------
void Screens::renderWelcome(Canvas& c, const core::AppConfig& cfg, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const bool portrait = (H > W);

  std::string step = std::string(core::tr(cfg.lang, core::Str::StepOf)) + " 1 / 4";
  c.drawText(font_reg_16, W - 24 - c.measureText(font_reg_16, step), 18, step, true);

  int y = portrait ? 68 : 34;
  int logoSz = portrait ? 96 : 86;
  drawLogoBadge(c, (W - logoSz) / 2, y, logoSz);
  y += logoSz + 16;

  c.drawText(font_bold_32, 0, y, core::tr(cfg.lang, core::Str::AppName), true, Align::Center, W);
  y += font_bold_32.lineHeight + 6;
  c.drawText(font_reg_20, 0, y, core::tr(cfg.lang, core::Str::WelcomeSubtitle), true, Align::Center, W);
  y += font_reg_20.lineHeight + (portrait ? 48 : 26);

  c.drawText(font_reg_16, 0, y, core::tr(cfg.lang, core::Str::ChooseLanguage), true, Align::Center, W);
  y += 28;

  // Language cards side-by-side
  int cardGap = 20;
  int cardW = portrait ? (W - 60 - cardGap) / 2 : 240;
  int cardH = 68;
  int startX = (W - (2 * cardW + cardGap)) / 2;

  bool isDe = (cfg.lang == core::Language::DE);
  drawButton(c, {startX, y, cardW, cardH}, "Deutsch", isDe, font_bold_24, taps, Action::SetLangDe);
  drawButton(c, {startX + cardW + cardGap, y, cardW, cardH}, "English", !isDe, font_bold_24, taps, Action::SetLangEn);

  y += cardH + (portrait ? 56 : 32);

  // Start button
  int btnW = portrait ? W - 80 : 340;
  int btnH = 58;
  drawButton(c, {(W - btnW) / 2, y, btnW, btnH},
             std::string(core::tr(cfg.lang, core::Str::GetStarted)) + " →",
             true, font_bold_24, taps, Action::Next);

  // Subtle developer footer
  std::string dev = std::string("by ") + OFFIMONITOR_DEV_NAME + " · " + OFFIMONITOR_DEV_EMAIL;
  c.drawText(font_reg_14, 0, H - 28, dev, true, Align::Center, W);
}

// ---------------------------------------------------------------------------
// 2. Wi-Fi Scan & Select
// ---------------------------------------------------------------------------
void Screens::renderWifiList(Canvas& c, const core::AppConfig& cfg,
                             const std::vector<core::WifiNetwork>& nets, int page,
                             bool onboarding, const std::string& statusMsg, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const bool portrait = (H > W);
  const int pad = portrait ? 14 : 20;

  std::string rightTag = onboarding ? (std::string(core::tr(cfg.lang, core::Str::StepOf)) + " 2 / 4") : "";
  int y = drawHeader(c, core::tr(cfg.lang, core::Str::WifiTitle), rightTag, true, cfg.lang, taps);
  y += 10;

  if (!statusMsg.empty()) {
    c.drawRoundRect(pad, y, W - 2 * pad, 36, 6, 2, true);
    c.drawTextTruncated(font_reg_16, pad + 12, y + 8, W - 2 * pad - 24, statusMsg, true);
    y += 44;
  } else if (!onboarding && cfg.wifiSsid[0]) {
    std::string cur = std::string(core::tr(cfg.lang, core::Str::WifiCurrent)) + ": " + cfg.wifiSsid;
    c.drawTextTruncated(font_reg_16, pad, y + 2, W - 2 * pad, cur, true);
    y += 28;
  }

  int footerH = 66;
  int listAvail = H - footerH - y - 8;
  int perPage = portrait ? 8 : 5;
  int rowGap = 8;
  int rowH = std::max(46, std::min(62, (listAvail - rowGap * (perPage - 1)) / perPage));

  int totalPages = std::max(1, static_cast<int>((nets.size() + perPage - 1) / perPage));
  page = std::max(0, std::min(page, totalPages - 1));

  if (nets.empty()) {
    c.drawText(font_reg_20, 0, y + listAvail / 2 - 14,
               core::tr(cfg.lang, core::Str::WifiNoneFound), true, Align::Center, W);
  } else {
    int start = page * perPage;
    int end = std::min<int>(static_cast<int>(nets.size()), start + perPage);
    for (int i = start; i < end; ++i) {
      int ry = y + (i - start) * (rowH + rowGap);
      Rect r = {pad, ry, W - 2 * pad, rowH};
      bool isCur = (cfg.wifiSsid[0] && nets[i].ssid == cfg.wifiSsid);
      c.drawRoundRect(r.x, r.y, r.w, r.h, 8, isCur ? 3 : 2, true);

      c.drawWifiIcon(r.x + 14, r.y + (r.h - 20) / 2, 20, nets[i].rssi, true);
      int textX = r.x + 48;
      int rightReserve = nets[i].encrypted ? 74 : 44;
      c.drawTextTruncated(font_bold_24, textX, r.y + (r.h - font_bold_24.lineHeight) / 2,
                          r.w - 48 - rightReserve, nets[i].ssid, true);

      if (nets[i].encrypted) {
        c.drawLockIcon(r.x + r.w - 58, r.y + (r.h - 18) / 2, 14, 18);
      }
      c.drawText(font_bold_24, r.x + r.w - 30, r.y + (r.h - font_bold_24.lineHeight) / 2, "→", true);
      taps.push_back({r, Action::WifiSelectNet, i});
    }
  }

  // Bottom bar: [Rescan] [Manual] [Prev/Next if paginated]
  int by = H - 56;
  int bh = 44;
  int btnX = pad;
  int rescanW = portrait ? 128 : 166;
  drawButton(c, {btnX, by, rescanW, bh}, core::tr(cfg.lang, core::Str::WifiRescan),
             false, font_bold_18, taps, Action::WifiRescan);
  btnX += rescanW + 10;

  int manualW = portrait ? 156 : 196;
  drawButton(c, {btnX, by, manualW, bh}, core::tr(cfg.lang, core::Str::WifiManual),
             false, font_bold_18, taps, Action::WifiManual);

  if (totalPages > 1) {
    int navW = 46;
    drawButton(c, {W - pad - navW, by, navW, bh}, "→", false, font_bold_18, taps,
               page + 1 < totalPages ? Action::PageNext : Action::None);
    std::string pg = std::to_string(page + 1) + "/" + std::to_string(totalPages);
    int pgW = c.measureText(font_reg_16, pg);
    c.drawText(font_reg_16, W - pad - navW - pgW - 10, by + 12, pg, true);
    drawButton(c, {W - pad - 2 * navW - pgW - 20, by, navW, bh}, "←", false, font_bold_18, taps,
               page > 0 ? Action::PagePrev : Action::None);
  }
}

// ---------------------------------------------------------------------------
// Busy / Connecting / Error Status Screen
// ---------------------------------------------------------------------------
void Screens::renderBusyStatus(Canvas& c, const core::AppConfig& cfg,
                               const std::string& title, const std::string& message,
                               bool showRetryBack, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();

  int cy = H / 2 - (showRetryBack ? 80 : 40);
  drawLogoBadge(c, (W - 64) / 2, cy - 80, 64);
  c.drawText(font_bold_32, 24, cy, title, true, Align::Center, W - 48);
  c.drawTextWrapped(font_reg_20, 48, cy + 50, W - 96, 3, message, true, 6);

  if (showRetryBack) {
    int bw = 180;
    int bh = 50;
    int by = cy + 140;
    drawButton(c, {W / 2 - bw - 12, by, bw, bh}, core::tr(cfg.lang, core::Str::Back),
               false, font_bold_24, taps, Action::Back);
    drawButton(c, {W / 2 + 12, by, bw, bh}, core::tr(cfg.lang, core::Str::Retry),
               true, font_bold_24, taps, Action::Retry);
  }
}

// ---------------------------------------------------------------------------
// 3. Selected Stops & Lines Overview
// ---------------------------------------------------------------------------
void Screens::renderStopsOverview(Canvas& c, const core::AppConfig& cfg,
                                  bool onboarding, bool catalogLoaded,
                                  const std::string& statusBanner, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const bool portrait = (H > W);
  const int pad = portrait ? 14 : 20;

  std::string rightTag = onboarding
                             ? (std::string(core::tr(cfg.lang, core::Str::StepOf)) + " 3 / 4")
                             : (std::to_string(cfg.lineCount) + " / " + std::to_string(core::MAX_SELECTED_LINES));
  int y = drawHeader(c, core::tr(cfg.lang, core::Str::StopsTitle), rightTag, true, cfg.lang, taps);
  y += 10;

  if (!statusBanner.empty()) {
    c.drawRoundRect(pad, y, W - 2 * pad, 34, 6, 2, true);
    c.drawTextTruncated(font_reg_16, pad + 12, y + 7, W - 2 * pad - 24, statusBanner, true);
    y += 42;
  }

  int footerH = (!onboarding && portrait) ? 124 : 70;
  int listAvail = H - footerH - y - 6;

  if (!catalogLoaded) {
    c.drawAlertIcon(W / 2, y + listAvail / 2 - 66, 20);
    c.drawTextWrapped(font_bold_18, pad + 16, y + listAvail / 2 - 34, W - 2 * pad - 32, 3,
                      core::tr(cfg.lang, core::Str::CatalogMissing), true, 4);
    int dlW = std::min(W - 60, 340);
    drawButton(c, {(W - dlW) / 2, y + listAvail / 2 + 34, dlW, 54},
               core::tr(cfg.lang, core::Str::DownloadCatalog), true, font_bold_24, taps,
               Action::UpdateStationDb);
  } else if (cfg.lineCount == 0) {
    c.drawText(font_reg_20, pad, y + listAvail / 2 - 28,
               core::tr(cfg.lang, core::Str::StopsNeedOne), true, Align::Center, W - 2 * pad);
    int addW = std::min(W - 60, 340);
    drawButton(c, {(W - addW) / 2, y + listAvail / 2 + 12, addW, 54},
               core::tr(cfg.lang, core::Str::StopsAddAnother), true, font_bold_24, taps, Action::AddStopSearch);
  } else {
    int gap = 6;
    int maxVisible = core::MAX_SELECTED_LINES;
    int rowH = std::max(44, std::min(62, (listAvail - gap * (maxVisible - 1)) / maxVisible));
    for (uint8_t i = 0; i < cfg.lineCount && i < core::MAX_SELECTED_LINES; ++i) {
      int ry = y + i * (rowH + gap);
      Rect r = {pad, ry, W - 2 * pad, rowH};
      c.drawRoundRect(r.x, r.y, r.w, r.h, 8, 2, true);

      int badgeSz = rowH - 10;
      drawLineBadge(c, r.x + 6, r.y + 5, badgeSz, cfg.lines[i].line, cfg.lines[i].provider);

      int tx = r.x + badgeSz + 18;
      int delW = 46;
      int maxTW = r.w - (badgeSz + 26) - delW - 12;

      std::string top = std::string("→ ") + cfg.lines[i].terminus;
      c.drawTextTruncated(font_bold_18, tx, r.y + 4, maxTW, top, true);
      c.drawTextTruncated(font_reg_14, tx, r.y + rowH - 20, maxTW, cfg.lines[i].stopName, true);

      Rect delR = {r.x + r.w - delW - 6, r.y + 5, delW, rowH - 10};
      drawButton(c, delR, "×", false, font_bold_24, taps, Action::RemoveSelectedLine, i);
    }
  }

  // Bottom controls
  int by = H - 58;
  int bh = 46;
  bool canAdd = catalogLoaded && (cfg.lineCount < core::MAX_SELECTED_LINES);
  if (!onboarding) {
    if (portrait) {
      drawButton(c, {pad, by - 54, W - 2 * pad, 44}, core::tr(cfg.lang, core::Str::StopsUpdateDb),
                 false, font_bold_18, taps, Action::UpdateStationDb);
      if (canAdd) {
        drawButton(c, {pad, by, W - 2 * pad, bh}, core::tr(cfg.lang, core::Str::StopsAddAnother),
                   true, font_bold_18, taps, Action::AddStopSearch);
      }
    } else {
      int addW = 280;
      if (canAdd) {
        drawButton(c, {pad, by, addW, bh}, core::tr(cfg.lang, core::Str::StopsAddAnother),
                   true, font_bold_18, taps, Action::AddStopSearch);
      } else if (catalogLoaded) {
        c.drawText(font_reg_16, pad, by + 13, core::tr(cfg.lang, core::Str::StopsMaxReached), true);
      }
      int updW = 340;
      drawButton(c, {W - pad - updW, by, updW, bh}, core::tr(cfg.lang, core::Str::StopsUpdateDb),
                 false, font_bold_18, taps, Action::UpdateStationDb);
    }
  } else {
    int nextW = portrait ? 160 : 200;
    if (canAdd && cfg.lineCount > 0) {
      int addW = W - 2 * pad - nextW - 14;
      drawButton(c, {pad, by, addW, bh}, core::tr(cfg.lang, core::Str::StopsAddAnother),
                 false, font_bold_18, taps, Action::AddStopSearch);
    }
    if (cfg.lineCount > 0) {
      drawButton(c, {W - pad - nextW, by, nextW, bh},
                 std::string(core::tr(cfg.lang, core::Str::Next)) + " →",
                 true, font_bold_24, taps, Action::Next);
    }
  }
}

// ---------------------------------------------------------------------------
// Line & Direction Picker for one Stop
// ---------------------------------------------------------------------------
void Screens::renderLinePicker(Canvas& c, const core::AppConfig& cfg,
                               const std::string& stopName,
                               const std::vector<core::PlatformInfo>& platforms,
                               int page, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const bool portrait = (H > W);
  const int pad = portrait ? 14 : 20;

  std::string rightTag = std::to_string(cfg.lineCount) + " / " + std::to_string(core::MAX_SELECTED_LINES);
  int y = drawHeader(c, stopName, rightTag, true, cfg.lang, taps);
  y += 6;
  c.drawText(font_reg_16, pad, y, core::tr(cfg.lang, core::Str::StopsPickLines), true);
  y += 26;

  int footerH = 66;
  int listAvail = H - footerH - y - 6;
  int perPage = portrait ? 9 : 5;
  int gap = 8;
  int rowH = std::max(46, std::min(62, (listAvail - gap * (perPage - 1)) / perPage));
  int totalPages = std::max(1, static_cast<int>((platforms.size() + perPage - 1) / perPage));
  page = std::max(0, std::min(page, totalPages - 1));

  int start = page * perPage;
  int end = std::min<int>(static_cast<int>(platforms.size()), start + perPage);
  for (int i = start; i < end; ++i) {
    const auto& p = platforms[i];
    int ry = y + (i - start) * (rowH + gap);
    Rect r = {pad, ry, W - 2 * pad, rowH};
    bool checked = isLineSelected(cfg, p);
    c.drawRoundRect(r.x, r.y, r.w, r.h, 8, checked ? 3 : 2, true);

    c.drawCheckBox(r.x + 12, r.y + (r.h - 28) / 2, 28, checked);

    int badgeSz = rowH - 10;
    drawLineBadge(c, r.x + 52, r.y + 5, badgeSz, p.line, p.provider);

    int tx = r.x + 52 + badgeSz + 16;
    std::string dir = std::string("→ ") + p.terminus;
    c.drawTextTruncated(font_bold_24, tx, r.y + (r.h - font_bold_24.lineHeight) / 2,
                        r.w - (tx - r.x) - 14, dir, true);

    taps.push_back({r, Action::TogglePlatform, i});
  }

  // Bottom bar: pagination + Done button
  int by = H - 56;
  int bh = 46;
  if (totalPages > 1) {
    int navW = 54;
    drawButton(c, {pad, by, navW, bh}, "←", false, font_bold_24, taps,
               page > 0 ? Action::PagePrev : Action::None);
    std::string pg = std::to_string(page + 1) + " / " + std::to_string(totalPages);
    c.drawText(font_reg_16, pad + navW + 12, by + 13, pg, true);
    int pgW = c.measureText(font_reg_16, pg);
    drawButton(c, {pad + navW + 24 + pgW, by, navW, bh}, "→", false, font_bold_24, taps,
               page + 1 < totalPages ? Action::PageNext : Action::None);
  }
  int doneW = portrait ? 160 : 200;
  drawButton(c, {W - pad - doneW, by, doneW, bh}, core::tr(cfg.lang, core::Str::Done),
             true, font_bold_24, taps, Action::Done);
}

// ---------------------------------------------------------------------------
// 4. Onboarding Step 4: Ready!
// ---------------------------------------------------------------------------
void Screens::renderOnboardingDone(Canvas& c, const core::AppConfig& cfg, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const bool portrait = (H > W);
  const int pad = portrait ? 20 : 32;

  std::string step = std::string(core::tr(cfg.lang, core::Str::StepOf)) + " 4 / 4";
  c.drawText(font_reg_16, W - pad - c.measureText(font_reg_16, step), 18, step, true);

  int y = portrait ? 64 : 28;
  drawLogoBadge(c, (W - 72) / 2, y, 72);
  y += 86;

  c.drawText(font_bold_32, 0, y, core::tr(cfg.lang, core::Str::ReadyTitle), true, Align::Center, W);
  y += 42;
  c.drawText(font_reg_20, 0, y, core::tr(cfg.lang, core::Str::ReadySubtitle), true, Align::Center, W);
  y += 38;

  // Summary card
  Rect card = {pad, y, W - 2 * pad, portrait ? 270 : 162};
  c.drawRoundRect(card.x, card.y, card.w, card.h, 10, 2, true);

  int cy = card.y + 14;
  std::string wifiLine = std::string("WLAN: ") + (cfg.wifiSsid[0] ? cfg.wifiSsid : "—");
  c.drawTextTruncated(font_bold_18, card.x + 18, cy, card.w - 36, wifiLine, true);
  cy += 28;

  std::string linesSummary;
  for (uint8_t i = 0; i < cfg.lineCount; ++i) {
    if (i > 0) linesSummary += "  ·  ";
    linesSummary += std::string(cfg.lines[i].line) + " → " + cfg.lines[i].terminus;
  }
  c.drawTextTruncated(font_reg_16, card.x + 18, cy, card.w - 36, linesSummary, true);
  cy += 30;
  c.drawHLine(card.x + 16, cy, card.w - 32, true);
  cy += 12;

  c.drawTextTruncated(font_reg_16, card.x + 18, cy, card.w - 36, core::tr(cfg.lang, core::Str::ReadyBtnHint1), true);
  cy += 24;
  c.drawTextTruncated(font_reg_16, card.x + 18, cy, card.w - 36, core::tr(cfg.lang, core::Str::ReadyBtnHint2), true);
  cy += 24;
  c.drawTextTruncated(font_reg_16, card.x + 18, cy, card.w - 36, core::tr(cfg.lang, core::Str::ReadyBtnHint3), true);

  int btnW = portrait ? W - 80 : 320;
  int btnH = 56;
  drawButton(c, {(W - btnW) / 2, H - 76, btnW, btnH},
             std::string(core::tr(cfg.lang, core::Str::StartMonitor)) + " →",
             true, font_bold_24, taps, Action::StartMonitor);
}

// ---------------------------------------------------------------------------
// 5. Main Departures Screen (Signature Vienna Transit Look!)
// ---------------------------------------------------------------------------
int Screens::maxRowsPerPage(core::Orientation orient, int alertCount, bool lowPower) {
  const bool portrait = (orient == core::Orientation::Portrait);
  const int H = portrait ? PHYS_WIDTH : PHYS_HEIGHT;
  const int usableH = H - 14 - 32 - 10;  // top pad + footer + spacing
  int alertReserve = 0;
  if (alertCount >= 2) {
    alertReserve = portrait ? 216 : 176;
  } else if (alertCount == 1) {
    alertReserve = portrait ? 132 : 106;
  }
  int rowsH = std::max(100, usableH - alertReserve);
  int minRowH = lowPower ? 92 : (portrait ? 114 : 106);
  int fit = std::max(1, rowsH / minRowH);
  return std::min(fit, portrait ? 5 : 4);
}

void Screens::renderDepartures(Canvas& c, const core::AppConfig& cfg,
                               const core::DepartureModel& model,
                               const core::DeviceTelemetry& tel,
                               int page, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const bool portrait = (H > W);
  const int padX = portrait ? 16 : 24;
  const int padTop = portrait ? 14 : 14;
  const int footH = 28;
  const int footY = H - footH - 4;

  // Footer bar
  c.drawHLine(padX, footY - 4, W - 2 * padX, true);

  // Determine how many unique stops are configured
  std::set<std::string> uniqStops;
  for (const auto& r : model.rows) {
    if (!r.stopName.empty()) uniqStops.insert(r.stopName);
  }
  const bool multiStop = (uniqStops.size() > 1);

  // Pagination computed from real height so rows never overlap even with 2 disruption alerts
  const int maxPerPage = maxRowsPerPage(cfg.orientation, static_cast<int>(model.alerts.size()),
                                        cfg.lowPowerMode);
  const int totalRows = static_cast<int>(model.rows.size());
  const int totalPages = std::max(1, (totalRows + maxPerPage - 1) / maxPerPage);
  page = std::max(0, std::min(page, totalPages - 1));

  // Left footer: planned legend / stop name / low-power tag
  std::string footLeft;
  if (model.anyPlanned) {
    footLeft = core::tr(cfg.lang, core::Str::PlannedLegend);
  } else if (!multiStop && !uniqStops.empty()) {
    footLeft = *uniqStops.begin();
  }
  if (cfg.lowPowerMode) {
    if (!footLeft.empty()) footLeft += "  ·  ";
    footLeft += core::tr(cfg.lang, core::Str::LowPowerTag);
  }
  if (totalPages > 1) {
    if (!footLeft.empty()) footLeft += "  ·  ";
    footLeft += std::to_string(page + 1) + "/" + std::to_string(totalPages);
  }

  // Right footer: [Gear icon] [Updated HH:MM] [Optional Battery & Wi-Fi]
  int rightX = W - padX;

  // Gear icon touch target (generous 44x36 hit area)
  int gearR = 8;
  rightX -= 18;
  c.drawGearIcon(rightX + 8, footY + 11, gearR);
  taps.push_back({{W - padX - 42, footY - 12, 48, 42}, Action::OpenSettings, 0});
  rightX -= 12;

  std::string upd = std::string(core::tr(cfg.lang, core::Str::UpdatedAt)) + " " + model.updatedStr;
  int updW = c.measureText(font_reg_14, upd);
  rightX -= updW;
  c.drawText(font_reg_14, rightX, footY + 4, upd, true);
  // Tap timestamp to force refresh
  taps.push_back({{rightX - 10, footY - 10, updW + 14, 40}, Action::ForceRefresh, 0});

  bool lowBatt = (tel.batteryValid && tel.batteryPct >= 0 && tel.batteryPct < 15 && !tel.usbPower);
  bool showStatus = (cfg.footerStatus == core::FooterStatusMode::Always) || lowBatt || !tel.wifiConnected;
  if (showStatus) {
    if (tel.batteryValid && tel.batteryPct >= 0) {
      rightX -= 12;
      std::string pctStr = std::to_string(tel.batteryPct) + "%";
      int pw = c.measureText(font_reg_14, pctStr);
      rightX -= pw;
      c.drawText(font_reg_14, rightX, footY + 4, pctStr, true);
      rightX -= 28;
      c.drawBatteryIcon(rightX, footY + 5, 24, 13, tel.batteryPct, tel.usbPower);
    }
    if (!tel.wifiConnected || cfg.footerStatus == core::FooterStatusMode::Always) {
      rightX -= 24;
      c.drawWifiIcon(rightX, footY + 4, 14, tel.wifiRssi, tel.wifiConnected);
    }
  }

  int leftAvail = std::max(40, rightX - padX - 12);
  if (!footLeft.empty()) {
    c.drawTextTruncated(font_reg_14, padX, footY + 4, leftAvail, footLeft, true);
  }
  if (totalPages > 1) {
    taps.push_back({{padX, footY - 10, leftAvail, 40}, Action::PageNext, 0});
  }

  // Error / empty state
  if (!model.error.empty() || model.rows.empty()) {
    std::string msg = !model.error.empty() ? model.error : core::tr(cfg.lang, core::Str::NoData);
    c.drawTextWrapped(font_bold_24, padX + 20, H / 2 - 40, W - 2 * padX - 40, 3, msg, true, 6);
    if (!tel.wifiConnected) {
      c.drawText(font_reg_16, 0, H / 2 + 44, core::tr(cfg.lang, core::Str::WifiOffline),
                 true, Align::Center, W);
    }
    // Tapping center refreshes
    taps.push_back({{padX, 60, W - 2 * padX, footY - 80}, Action::ForceRefresh, 0});
    return;
  }

  // Disruption boxes at bottom above footer
  int contentBottom = footY - 10;
  if (!model.alerts.empty()) {
    int maxAlerts = std::min<int>(2, static_cast<int>(model.alerts.size()));
    int boxGap = 8;
    // Estimate box height
    int totalAlertH = 0;
    std::vector<int> boxH(maxAlerts);
    for (int i = 0; i < maxAlerts; ++i) {
      int textLines = (i == 0 && !model.alerts[i].text.empty()) ? (portrait ? 3 : 2) : (model.alerts[i].text.empty() ? 0 : 1);
      boxH[i] = 16 + font_bold_18.lineHeight + (textLines > 0 ? 4 + textLines * (font_reg_16.lineHeight + 2) : 0);
      totalAlertH += boxH[i] + (i > 0 ? boxGap : 0);
    }
    int maxAllowedAlertH = (H * 42) / 100;
    if (totalAlertH > maxAllowedAlertH && maxAlerts > 1) {
      maxAlerts = 1;
      totalAlertH = boxH[0];
    }

    int ay = contentBottom - totalAlertH;
    int alertStartY = ay;
    for (int i = 0; i < maxAlerts; ++i) {
      const auto& a = model.alerts[i];
      Rect br = {padX, ay, W - 2 * padX, boxH[i]};
      c.drawRoundRect(br.x, br.y, br.w, br.h, 8, 2, true);
      c.drawAlertIcon(br.x + 24, br.y + 22, 13);

      std::string lineList;
      for (size_t k = 0; k < a.lines.size(); ++k) {
        if (k > 0) lineList += ", ";
        lineList += a.lines[k];
      }
      std::string head = lineList + " · " + a.title;
      int tx = br.x + 48;
      int tw = br.w - 60;
      c.drawTextTruncated(font_bold_18, tx, br.y + 8, tw, head, true);
      if (!a.text.empty()) {
        int maxL = (i == 0) ? (portrait ? 3 : 2) : 1;
        c.drawTextWrapped(font_reg_16, tx, br.y + 8 + font_bold_18.lineHeight + 3, tw, maxL, a.text, true, 2);
      }
      ay += boxH[i] + boxGap;
    }
    taps.push_back({{padX, alertStartY, W - 2 * padX, totalAlertH}, Action::OpenDisruptions, 0});
    contentBottom = alertStartY - 10;
  }

  // Departure rows
  int startRow = page * maxPerPage;
  int endRow = std::min(totalRows, startRow + maxPerPage);
  int visibleRows = endRow - startRow;
  int availH = contentBottom - padTop;
  int rowH = availH / std::max(1, visibleRows);

  // Choose typography & badge scale dynamically based on available rowH
  int badgeSz = std::min(126, std::max(64, rowH - 28));
  if (portrait) badgeSz = std::min(96, std::max(64, rowH - 30));

  const BitmapFont* fDest = (rowH >= 150) ? &font_bold_24 : &font_bold_18;
  const BitmapFont* fMin = (rowH >= 165 && !portrait) ? &font_bold_68
                                                      : ((rowH >= 115) ? &font_bold_48 : &font_bold_32);
  const BitmapFont* fTime = (rowH >= 150) ? &font_reg_20 : &font_reg_16;
  const BitmapFont* fLpTime = (rowH >= 165 && !portrait) ? &font_bold_48
                                                         : ((rowH >= 115) ? &font_bold_32 : &font_bold_24);

  for (int i = startRow; i < endRow; ++i) {
    const auto& row = model.rows[i];
    int idx = i - startRow;
    int ry = padTop + idx * rowH;

    if (idx > 0) {
      c.drawHLine(padX, ry, W - 2 * padX, true);
    }

    int badgeY = ry + (rowH - badgeSz) / 2;
    drawLineBadge(c, padX, badgeY, badgeSz, row.line, row.provider);

    int mainX = padX + badgeSz + (portrait ? 16 : 24);
    int mainW = W - padX - mainX;

    const bool isOebb = (row.provider == core::Provider::Oebb);
    const BitmapFont* fRowMin = fMin;
    const BitmapFont* fOebbSub1 = (rowH >= 165) ? &font_bold_18 : ((rowH >= 135) ? &font_reg_16 : &font_reg_14);
    const BitmapFont* fOebbSub2 = (rowH >= 165) ? &font_reg_16 : &font_reg_14;
    int destH = fDest->lineHeight;
    int gap = (rowH >= 150) ? 10 : 6;

    // Fit ÖBB's countdown + 2 sub-lines strictly inside rowH using real font lineHeights
    bool oebbTwoSub = false;
    if (isOebb) {
      if (cfg.lowPowerMode) {
        int twoH = destH + gap + fLpTime->lineHeight + 3 + font_reg_14.lineHeight + 1 + font_reg_14.lineHeight;
        oebbTwoSub = (twoH <= rowH - 8);
      } else {
        int extraH = 3 + fOebbSub1->lineHeight + 2 + fOebbSub2->lineHeight;
        if (fRowMin == &font_bold_68 && destH + gap + fRowMin->lineHeight + extraH > rowH - 8) {
          fRowMin = &font_bold_48;
        }
        if (fRowMin == &font_bold_48 && destH + gap + fRowMin->lineHeight + extraH > rowH - 8) {
          fRowMin = &font_bold_32;
        }
        if (rowH < 120) gap = 4;
        oebbTwoSub = (destH + gap + fRowMin->lineHeight + extraH <= rowH - 8);
      }
    }

    // Destination + optional stop name (when multi-stop) + optional alert badge
    int depBlockH = 0;
    if (cfg.lowPowerMode) {
      if (isOebb) {
        depBlockH = fLpTime->lineHeight + 3 + font_reg_14.lineHeight +
                    (oebbTwoSub ? (1 + font_reg_14.lineHeight) : 0);
      } else {
        depBlockH = fLpTime->lineHeight;
      }
    } else if (isOebb) {
      depBlockH = fRowMin->lineHeight + 3 + (oebbTwoSub ? (fOebbSub1->lineHeight + 2 + fOebbSub2->lineHeight)
                                                        : font_reg_14.lineHeight);
    } else {
      depBlockH = fRowMin->lineHeight + 4 + fTime->lineHeight;
    }
    int blockTotal = destH + gap + depBlockH;
    int topY = ry + std::max(4, (rowH - blockTotal) / 2);

    std::string destText = row.towards;
    if (multiStop && !row.stopName.empty()) {
      destText += "  ·  " + row.stopName;
    }
    int iconReserve = row.disrupted ? 34 : 0;
    int destDrawW = std::min(mainW - iconReserve, c.measureText(*fDest, destText));
    c.drawTextTruncated(*fDest, mainX, topY, mainW - iconReserve, destText, true);
    if (row.disrupted) {
      int icR = (rowH >= 150) ? 12 : 10;
      c.drawAlertIcon(mainX + destDrawW + 18, topY + destH / 2, icR);
    }

    int depY = topY + destH + gap;
    const char* platShort = core::tr(cfg.lang, core::Str::PlatformShort);
    const char* cancelStr = core::tr(cfg.lang, core::Str::Cancelled);

    if (row.fetchFailed) {
      c.drawText(font_reg_20, mainX, depY + 6, core::tr(cfg.lang, core::Str::FetchFailed), true);
    } else if (row.departures.empty()) {
      c.drawText(font_reg_20, mainX, depY + 6, core::tr(cfg.lang, core::Str::NoDepartures), true);
    } else if (cfg.lowPowerMode) {
      // Low-Power Mode: show up to 4 (landscape) or 3 (portrait) large clock times!
      int maxCols = portrait ? 3 : 4;
      int nCols = std::min<int>(maxCols, static_cast<int>(row.departures.size()));
      int colW = mainW / maxCols;
      for (int d = 0; d < nCols; ++d) {
        const auto& dep = row.departures[d];
        int cx = mainX + d * colW;
        if (isOebb) {
          if (dep.cancelled) {
            const BitmapFont& fCanc = (fLpTime == &font_bold_48) ? font_bold_24 : font_bold_18;
            int cyOff = std::max(0, (fLpTime->lineHeight - fCanc.lineHeight) / 2);
            c.drawTextTruncated(fCanc, cx, depY + cyOff, colW - 6, cancelStr, true);
          } else {
            std::string t = std::string(dep.timeStr) + (dep.realtime ? "" : "*");
            c.drawText(*fLpTime, cx, depY, t, true);
          }
          std::string sub1 = dep.trainLine;
          if (dep.cancelled && dep.timeStr[0]) {
            if (!sub1.empty()) sub1 += " · ";
            sub1 += dep.timeStr;
          } else if (!dep.platform.empty()) {
            std::string withPlat = sub1 + (sub1.empty() ? "" : " · ") + platShort + dep.platform +
                                   (dep.platformChanged ? "!" : "");
            if (c.measureText(font_reg_14, withPlat) <= colW - 6) sub1 = withPlat;
          }
          if (oebbTwoSub) {
            c.drawTextTruncated(font_reg_14, cx, depY + fLpTime->lineHeight + 2, colW - 6, sub1, true);
            if (!dep.shortTowards.empty()) {
              c.drawTextTruncated(font_reg_14, cx, depY + fLpTime->lineHeight + 2 + font_reg_14.lineHeight + 1,
                                  colW - 6, "→ " + dep.shortTowards, true);
            }
          } else {
            std::string combined = sub1;
            if (!dep.shortTowards.empty()) {
              if (!combined.empty()) combined += " ";
              combined += dep.shortTowards;
            }
            c.drawTextTruncated(font_reg_14, cx, depY + fLpTime->lineHeight + 2, colW - 6, combined, true);
          }
        } else {
          std::string t = std::string(dep.timeStr) + (dep.realtime ? "" : "*");
          c.drawText(*fLpTime, cx, depY, t, true);
          if (!dep.shortTowards.empty()) {
            c.drawTextTruncated(font_reg_14, cx, depY + fLpTime->lineHeight + 1, colW - 6,
                                "→ " + dep.shortTowards, true);
          }
        }
      }
    } else {
      // Normal Mode: 3 side-by-side countdowns + metadata underneath
      int maxCols = 3;
      int nCols = std::min<int>(maxCols, static_cast<int>(row.departures.size()));
      int colW = mainW / maxCols;
      const char* minUnit = core::tr(cfg.lang, core::Str::MinUnit);
      const BitmapFont& fUnit = (fRowMin == &font_bold_68) ? font_reg_20 : font_reg_16;

      for (int d = 0; d < nCols; ++d) {
        const auto& dep = row.departures[d];
        int cx = mainX + d * colW;
        if (isOebb && dep.cancelled) {
          const BitmapFont& fCanc = (rowH >= 135) ? font_bold_24 : font_bold_18;
          int cyOff = std::max(0, (fRowMin->lineHeight - fCanc.lineHeight) / 2);
          c.drawTextTruncated(fCanc, cx, depY + cyOff, colW - 8, cancelStr, true);
        } else if (isOebb && dep.minutes < 0) {
          // Clock unavailable fallback: render departure clock time instead of bogus "0 min"
          const BitmapFont& fClock = (fRowMin == &font_bold_68) ? font_bold_48
                                                                : ((fRowMin == &font_bold_48) ? font_bold_32 : font_bold_24);
          int cyOff = std::max(0, (fRowMin->lineHeight - fClock.lineHeight) / 2);
          c.drawTextTruncated(fClock, cx, depY + cyOff, colW - 8, dep.timeStr, true);
        } else {
          std::string num = std::to_string(dep.minutes);
          c.drawText(*fRowMin, cx, depY, num, true);
          int nw = c.measureText(*fRowMin, num);
          int unitY = depY + fRowMin->ascent - fUnit.ascent;
          if (cx + nw + 4 + c.measureText(fUnit, minUnit) < cx + colW - 4) {
            c.drawText(fUnit, cx + nw + 4, unitY, minUnit, true);
          }
        }

        std::string t = std::string(dep.timeStr) + (dep.realtime ? "" : "*");
        if (isOebb) {
          int sub1Y = depY + fRowMin->lineHeight + 3;
          if (oebbTwoSub) {
            std::string sub1;
            const bool plusLegible = (fOebbSub1 != &font_reg_14);
            if (plusLegible && !dep.cancelled && dep.delayMinutes > 0 && dep.plannedTimeStr[0] != '\0') {
              // Show planned time + delay ("15:30 +4") so real countdown & time never double-count delay
              std::string plannedCand = (dep.trainLine.empty() ? "" : (dep.trainLine + " · ")) +
                                        std::string(dep.plannedTimeStr) + " +" +
                                        std::to_string(dep.delayMinutes);
              if (c.measureText(*fOebbSub1, plannedCand) <= colW - 8) {
                sub1 = plannedCand;
              }
            }
            if (sub1.empty()) {
              if (!dep.trainLine.empty()) sub1 = dep.trainLine + " · ";
              sub1 += t;
            }
            if (!dep.platform.empty()) {
              std::string withPlat = sub1 + " · " + platShort + dep.platform +
                                     (dep.platformChanged ? "!" : "");
              if (c.measureText(*fOebbSub1, withPlat) <= colW - 8) {
                sub1 = withPlat;
              }
            }
            c.drawTextTruncated(*fOebbSub1, cx, sub1Y, colW - 8, sub1, true);
            if (!dep.shortTowards.empty()) {
              c.drawTextTruncated(*fOebbSub2, cx, sub1Y + fOebbSub1->lineHeight + 2, colW - 8,
                                  "→ " + dep.shortTowards, true);
            }
          } else {
            // Compact 1-line metadata for tight 4-row layout: effective real time (no "+" in font_reg_14)
            std::string compact;
            if (!dep.trainLine.empty()) compact = dep.trainLine + " ";
            compact += t;
            if (!dep.shortTowards.empty()) compact += " → " + dep.shortTowards;
            c.drawTextTruncated(font_reg_14, cx, sub1Y, colW - 8, compact, true);
          }
        } else {
          if (!dep.shortTowards.empty()) {
            std::string label = t + " → " + dep.shortTowards;
            c.drawTextTruncated(font_reg_14, cx, depY + fRowMin->lineHeight + 3, colW - 8, label, true);
          } else {
            c.drawText(*fTime, cx, depY + fRowMin->lineHeight + 3, t, true);
          }
        }
      }
    }
  }
}

// ---------------------------------------------------------------------------
// 6. Disruption Detail Full-Screen Overlay (with full-text pagination!)
// ---------------------------------------------------------------------------
void Screens::renderDisruptionOverlay(Canvas& c, const core::AppConfig& cfg,
                                      const std::vector<core::TrafficAlert>& alerts,
                                      int page, int& outTotalPages, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const int pad = (W < 600) ? 16 : 24;
  const int maxW = W - 2 * pad;
  const int lineStep = font_reg_20.lineHeight + 6;
  const int bodyTop = 58 + 18 + 72 + 16;
  const int linesPerPage = std::max(4, (H - bodyTop - 76) / lineStep);

  // Split every alert's description into wrapped lines, then chunk into pages
  struct AlertPage {
    std::string header;
    std::vector<std::string> lines;
  };
  std::vector<AlertPage> pages;

  for (const auto& a : alerts) {
    std::string lns;
    for (size_t i = 0; i < a.lines.size(); ++i) {
      if (i > 0) lns += ", ";
      lns += a.lines[i];
    }
    std::string hdr = lns + " · " + a.title;

    // Word-wrap description, splitting ultra-long words/URLs at UTF-8 char boundaries
    std::vector<std::string> wrapped;
    std::string cur;
    std::string word;
    auto pushLongWord = [&](const std::string& w) {
      if (!cur.empty()) {
        wrapped.push_back(cur);
        cur.clear();
      }
      const char* p = w.c_str();
      std::string piece;
      while (*p) {
        const char* prev = p;
        Canvas::nextUtf8(p);
        std::string ch(prev, p - prev);
        if (!piece.empty() && c.measureText(font_reg_20, piece + ch) > maxW) {
          wrapped.push_back(piece);
          piece = ch;
        } else {
          piece += ch;
        }
      }
      if (!piece.empty()) cur = piece;
    };
    auto flushWord = [&]() {
      if (word.empty()) return;
      std::string cand = cur.empty() ? word : (cur + " " + word);
      if (c.measureText(font_reg_20, cand) <= maxW) {
        cur = cand;
      } else if (c.measureText(font_reg_20, word) > maxW) {
        pushLongWord(word);
      } else {
        if (!cur.empty()) wrapped.push_back(cur);
        cur = word;
      }
      word.clear();
    };
    for (char ch : a.text) {
      if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
        flushWord();
        if (ch == '\n' && !cur.empty()) {
          wrapped.push_back(cur);
          cur.clear();
        }
      } else {
        word.push_back(ch);
      }
    }
    flushWord();
    if (!cur.empty()) wrapped.push_back(cur);
    if (wrapped.empty()) wrapped.push_back("");

    for (size_t off = 0; off < wrapped.size(); off += static_cast<size_t>(linesPerPage)) {
      AlertPage ap;
      ap.header = hdr;
      size_t end = std::min(wrapped.size(), off + static_cast<size_t>(linesPerPage));
      for (size_t k = off; k < end; ++k) ap.lines.push_back(wrapped[k]);
      pages.push_back(std::move(ap));
    }
  }

  outTotalPages = std::max(1, static_cast<int>(pages.size()));
  page = std::max(0, std::min(page, outTotalPages - 1));
  std::string tag = (outTotalPages > 1)
                        ? (std::to_string(page + 1) + " / " + std::to_string(outTotalPages))
                        : "";

  int y = drawHeader(c, core::tr(cfg.lang, core::Str::DisruptionTitle), tag, true, cfg.lang, taps,
                     Action::CloseOverlay);
  y += 18;

  if (!pages.empty()) {
    const auto& ap = pages[page];
    c.drawAlertIcon(pad + 18, y + 18, 16);
    c.drawTextWrapped(font_bold_24, pad + 48, y + 4, maxW - 48, 2, ap.header, true, 4);
    y += 72;
    c.drawHLine(pad, y, maxW, true);
    y += 16;

    for (size_t i = 0; i < ap.lines.size(); ++i) {
      c.drawTextTruncated(font_reg_20, pad, y + static_cast<int>(i) * lineStep, maxW, ap.lines[i], true);
    }
  }

  int by = H - 58;
  int bh = 46;
  if (outTotalPages > 1) {
    drawButton(c, {pad, by, 58, bh}, "←", false, font_bold_24, taps,
               page > 0 ? Action::PagePrev : Action::None);
    drawButton(c, {pad + 70, by, 58, bh}, "→", false, font_bold_24, taps,
               page + 1 < outTotalPages ? Action::PageNext : Action::None);
  }
  drawButton(c, {W - pad - 180, by, 180, bh}, core::tr(cfg.lang, core::Str::Close),
             true, font_bold_24, taps, Action::CloseOverlay);
}

// ---------------------------------------------------------------------------
// 7. Quiet Hours / Standby Screen
// ---------------------------------------------------------------------------
void Screens::renderQuietScreen(Canvas& c, const core::AppConfig& cfg,
                                const core::DeviceTelemetry& tel, bool manualStandby) {
  c.clear(false);
  const int W = c.width();
  const int H = c.height();

  int cy = H / 2 - 90;
  drawLogoBadge(c, (W - 76) / 2, cy, 76);
  cy += 98;

  if (manualStandby) {
    c.drawText(font_bold_32, 0, cy, core::tr(cfg.lang, core::Str::StandbyTitle), true, Align::Center, W);
    c.drawText(font_reg_20, 0, cy + 48, core::tr(cfg.lang, core::Str::StandbyHint), true, Align::Center, W);
  } else {
    c.drawText(font_bold_32, 0, cy, core::tr(cfg.lang, core::Str::QuietModeTitle), true, Align::Center, W);
    c.drawText(font_reg_20, 0, cy + 48, core::tr(cfg.lang, core::Str::QuietModeSub), true, Align::Center, W);
    std::string next = std::string(core::tr(cfg.lang, core::Str::QuietNextWake)) + " " +
                       fmtMinutesHHMM(cfg.quietEndMin);
    c.drawText(font_bold_24, 0, cy + 88, next, true, Align::Center, W);
  }

  if (tel.batteryValid && tel.batteryPct >= 0) {
    std::string b = std::string(core::tr(cfg.lang, core::Str::StatusBattery)) + ": " +
                    std::to_string(tel.batteryPct) + "%";
    c.drawText(font_reg_14, 0, H - 30, b, true, Align::Center, W);
  }
}

// ---------------------------------------------------------------------------
// 8. Settings Main Menu
// ---------------------------------------------------------------------------
void Screens::renderSettingsMenu(Canvas& c, const core::AppConfig& cfg,
                                 const core::DeviceTelemetry& tel, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const bool portrait = (H > W);
  const int pad = portrait ? 14 : 20;

  // Header shows battery % on right
  std::string battTag;
  if (tel.batteryValid && tel.batteryPct >= 0) {
    battTag = std::to_string(tel.batteryPct) + "%" + (tel.usbPower ? " USB" : "");
  }
  int y = drawHeader(c, core::tr(cfg.lang, core::Str::SettingsTitle), battTag, true, cfg.lang, taps);
  y += 12;

  struct Item {
    const char* title;
    std::string sub;
    Action act;
  };
  std::string wifiSub = cfg.wifiSsid[0] ? cfg.wifiSsid : core::tr(cfg.lang, core::Str::WifiOffline);
  std::string stopsSub = std::to_string(cfg.lineCount) + " / " + std::to_string(core::MAX_SELECTED_LINES);
  std::string dispSub = std::string(cfg.lang == core::Language::DE ? "DE" : "EN") + " · " +
                        (cfg.orientation == core::Orientation::Landscape ? "800×480" : "480×800");
  std::string pwrSub = cfg.lowPowerMode ? "Low Power · 30 min" : fmtInterval(cfg.refreshSec, cfg.lang);
  std::string statSub = tel.batteryValid ? (std::to_string(tel.batteryPct) + "% · " + std::to_string(tel.voltageMv) + " mV")
                                         : "—";
  std::string aboutSub = std::string(OFFIMONITOR_DEV_NAME) + " · v" + OFFIMONITOR_VERSION;

  std::vector<Item> items = {
      {core::tr(cfg.lang, core::Str::SetWifi), wifiSub, Action::MenuWifi},
      {core::tr(cfg.lang, core::Str::SetStops), stopsSub, Action::MenuStops},
      {core::tr(cfg.lang, core::Str::SetDisplay), dispSub, Action::MenuDisplay},
      {core::tr(cfg.lang, core::Str::SetPower), pwrSub, Action::MenuPower},
      {core::tr(cfg.lang, core::Str::SetStatus), statSub, Action::MenuStatus},
      {core::tr(cfg.lang, core::Str::SetAbout), aboutSub, Action::MenuAbout},
      {core::tr(cfg.lang, core::Str::SetReset), "", Action::MenuReset},
  };

  if (portrait) {
    int gap = 10;
    int rowH = (H - y - 16 - gap * (static_cast<int>(items.size()) - 1)) / static_cast<int>(items.size());
    rowH = std::max(60, std::min(84, rowH));
    for (size_t i = 0; i < items.size(); ++i) {
      Rect r = {pad, y + static_cast<int>(i) * (rowH + gap), W - 2 * pad, rowH};
      c.drawRoundRect(r.x, r.y, r.w, r.h, 8, 2, true);
      if (items[i].sub.empty()) {
        c.drawTextTruncated(font_bold_24, r.x + 16, r.y + (r.h - font_bold_24.lineHeight) / 2,
                            r.w - 48, items[i].title, true);
      } else {
        c.drawTextTruncated(font_bold_24, r.x + 16, r.y + 8, r.w - 48, items[i].title, true);
        c.drawTextTruncated(font_reg_16, r.x + 16, r.y + r.h - 28, r.w - 48, items[i].sub, true);
      }
      c.drawText(font_bold_24, r.x + r.w - 30, r.y + (r.h - font_bold_24.lineHeight) / 2, "→", true);
      taps.push_back({r, items[i].act, 0});
    }
  } else {
    // 2-column clean card grid in Landscape (6 cards in 3x2 + full-width Reset bar at bottom)
    int colGap = 14;
    int rowGap = 12;
    int colW = (W - 2 * pad - colGap) / 2;
    int cardH = 92;
    for (int i = 0; i < 6; ++i) {
      int col = i % 2;
      int row = i / 2;
      Rect r = {pad + col * (colW + colGap), y + row * (cardH + rowGap), colW, cardH};
      c.drawRoundRect(r.x, r.y, r.w, r.h, 10, 2, true);
      c.drawTextTruncated(font_bold_24, r.x + 16, r.y + 14, r.w - 46, items[i].title, true);
      c.drawTextTruncated(font_reg_16, r.x + 16, r.y + 52, r.w - 46, items[i].sub, true);
      c.drawText(font_bold_24, r.x + r.w - 30, r.y + (r.h - font_bold_24.lineHeight) / 2, "→", true);
      taps.push_back({r, items[i].act, 0});
    }
    Rect resetR = {pad, y + 3 * (cardH + rowGap), W - 2 * pad, 56};
    drawButton(c, resetR, items[6].title, false, font_bold_18, taps, Action::MenuReset);
  }
}

// ---------------------------------------------------------------------------
// 9. Settings -> Display & Language
// ---------------------------------------------------------------------------
void Screens::renderDisplaySettings(Canvas& c, const core::AppConfig& cfg, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int pad = (W < 600) ? 16 : 24;
  int y = drawHeader(c, core::tr(cfg.lang, core::Str::SetDisplay), "", true, cfg.lang, taps);
  y += 20;

  // Language
  c.drawText(font_bold_18, pad, y, core::tr(cfg.lang, core::Str::LanguageLabel), true);
  y += 30;
  int halfW = (W - 2 * pad - 14) / 2;
  drawButton(c, {pad, y, halfW, 54}, "Deutsch", cfg.lang == core::Language::DE,
             font_bold_24, taps, Action::SetLangDe);
  drawButton(c, {pad + halfW + 14, y, halfW, 54}, "English", cfg.lang == core::Language::EN,
             font_bold_24, taps, Action::SetLangEn);
  y += 74;

  // Orientation
  c.drawText(font_bold_18, pad, y, core::tr(cfg.lang, core::Str::OrientationLabel), true);
  y += 30;
  drawButton(c, {pad, y, halfW, 54}, core::tr(cfg.lang, core::Str::OrientLandscape),
             cfg.orientation == core::Orientation::Landscape, font_bold_18, taps, Action::SetOrientLandscape);
  drawButton(c, {pad + halfW + 14, y, halfW, 54}, core::tr(cfg.lang, core::Str::OrientPortrait),
             cfg.orientation == core::Orientation::Portrait, font_bold_18, taps, Action::SetOrientPortrait);
  y += 74;

  // Footer status bar mode
  c.drawText(font_bold_18, pad, y, core::tr(cfg.lang, core::Str::FooterStatusLabel), true);
  y += 30;
  Rect fr = {pad, y, W - 2 * pad, 56};
  const char* fVal = (cfg.footerStatus == core::FooterStatusMode::Always)
                         ? core::tr(cfg.lang, core::Str::FooterAlways)
                         : core::tr(cfg.lang, core::Str::FooterMinimal);
  drawButton(c, fr, fVal, false, font_bold_18, taps, Action::ToggleFooterStatus);
}

// ---------------------------------------------------------------------------
// 10. Settings -> Refresh & Power (includes Low-Power 30-min Mode!)
// ---------------------------------------------------------------------------
void Screens::renderPowerSettings(Canvas& c, const core::AppConfig& cfg, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const bool portrait = (H > W);
  const int pad = portrait ? 14 : 22;

  int y = drawHeader(c, core::tr(cfg.lang, core::Str::SetPower), "", true, cfg.lang, taps);
  y += 14;

  // Mode toggle card: Normal vs Low-Power (30 min + clock times + Deep Sleep)
  {
    Rect r = {pad, y, W - 2 * pad, portrait ? 92 : 76};
    c.drawRoundRect(r.x, r.y, r.w, r.h, 8, cfg.lowPowerMode ? 3 : 2, true);
    int btnW = portrait ? 140 : 210;
    c.drawTextTruncated(font_bold_18, r.x + 14, r.y + 10, r.w - btnW - 30,
                        core::tr(cfg.lang, core::Str::ModeLabel), true);
    c.drawTextTruncated(font_reg_14, r.x + 14, r.y + 38, r.w - btnW - 30,
                        core::tr(cfg.lang, core::Str::LowPowerDesc), true);
    drawButton(c, {r.x + r.w - btnW - 10, r.y + (r.h - 46) / 2, btnW, 46},
               cfg.lowPowerMode ? core::tr(cfg.lang, core::Str::ModeLowPower)
                                : core::tr(cfg.lang, core::Str::ModeNormal),
               cfg.lowPowerMode, font_bold_18, taps, Action::ToggleLowPower);
    y += r.h + 10;
  }

  // Normal Refresh Interval row
  {
    Rect r = {pad, y, W - 2 * pad, 58};
    c.drawRoundRect(r.x, r.y, r.w, r.h, 8, 2, true);
    c.drawTextTruncated(font_bold_18, r.x + 14, r.y + 16, r.w - 190,
                        core::tr(cfg.lang, core::Str::RefreshIntervalLabel), true);
    std::string val = cfg.lowPowerMode ? "30 min (LP)" : fmtInterval(cfg.refreshSec, cfg.lang);
    drawButton(c, {r.x + r.w - 160, r.y + 8, 150, 42}, val, false, font_bold_18, taps,
               Action::CycleRefreshInterval);
    y += r.h + 10;
  }

  // Walking time filter row
  {
    Rect r = {pad, y, W - 2 * pad, 58};
    c.drawRoundRect(r.x, r.y, r.w, r.h, 8, 2, true);
    c.drawTextTruncated(font_bold_18, r.x + 14, r.y + 16, r.w - 200,
                        core::tr(cfg.lang, core::Str::WalkTimeLabel), true);
    int rx = r.x + r.w - 178;
    drawButton(c, {rx, r.y + 8, 46, 42}, "-", false, font_bold_24, taps, Action::WalkMinus);
    std::string wv = std::to_string(cfg.walkMinutes) + " min";
    c.drawText(font_bold_18, rx + 50, r.y + 16, wv, true, Align::Center, 72);
    drawButton(c, {rx + 124, r.y + 8, 46, 42}, "+", false, font_bold_24, taps, Action::WalkPlus);
    y += r.h + 10;
  }

  // Quiet Hours toggle + Start/End steppers
  {
    Rect r = {pad, y, W - 2 * pad, portrait ? 176 : 124};
    c.drawRoundRect(r.x, r.y, r.w, r.h, 8, 2, true);
    c.drawTextTruncated(font_bold_18, r.x + 14, r.y + 14, r.w - 150,
                        core::tr(cfg.lang, core::Str::QuietHoursLabel), true);
    drawButton(c, {r.x + r.w - 120, r.y + 8, 110, 40},
               cfg.quietEnabled ? core::tr(cfg.lang, core::Str::Enabled)
                                : core::tr(cfg.lang, core::Str::Disabled),
               cfg.quietEnabled, font_bold_18, taps, Action::ToggleQuietHours);

    int sy = r.y + 62;
    if (portrait) {
      // Stacked start & end
      c.drawText(font_reg_16, r.x + 14, sy + 10, core::tr(cfg.lang, core::Str::QuietStartLabel), true);
      int rx = r.x + r.w - 190;
      drawButton(c, {rx, sy, 44, 42}, "-", false, font_bold_24, taps, Action::QuietStartMinus);
      c.drawText(font_bold_18, rx + 46, sy + 9, fmtMinutesHHMM(cfg.quietStartMin), true, Align::Center, 88);
      drawButton(c, {rx + 136, sy, 44, 42}, "+", false, font_bold_24, taps, Action::QuietStartPlus);

      sy += 54;
      c.drawText(font_reg_16, r.x + 14, sy + 10, core::tr(cfg.lang, core::Str::QuietEndLabel), true);
      drawButton(c, {rx, sy, 44, 42}, "-", false, font_bold_24, taps, Action::QuietEndMinus);
      c.drawText(font_bold_18, rx + 46, sy + 9, fmtMinutesHHMM(cfg.quietEndMin), true, Align::Center, 88);
      drawButton(c, {rx + 136, sy, 44, 42}, "+", false, font_bold_24, taps, Action::QuietEndPlus);
    } else {
      // Side-by-side start & end in Landscape
      int half = (r.w - 36) / 2;
      c.drawText(font_reg_16, r.x + 14, sy + 10, core::tr(cfg.lang, core::Str::QuietStartLabel), true);
      int sx = r.x + half - 178;
      drawButton(c, {sx, sy, 44, 42}, "-", false, font_bold_24, taps, Action::QuietStartMinus);
      c.drawText(font_bold_18, sx + 46, sy + 9, fmtMinutesHHMM(cfg.quietStartMin), true, Align::Center, 84);
      drawButton(c, {sx + 132, sy, 44, 42}, "+", false, font_bold_24, taps, Action::QuietStartPlus);

      int ex0 = r.x + half + 20;
      c.drawText(font_reg_16, ex0, sy + 10, core::tr(cfg.lang, core::Str::QuietEndLabel), true);
      int ex = r.x + r.w - 188;
      drawButton(c, {ex, sy, 44, 42}, "-", false, font_bold_24, taps, Action::QuietEndMinus);
      c.drawText(font_bold_18, ex + 46, sy + 9, fmtMinutesHHMM(cfg.quietEndMin), true, Align::Center, 84);
      drawButton(c, {ex + 132, sy, 44, 42}, "+", false, font_bold_24, taps, Action::QuietEndPlus);
    }
  }
}

// ---------------------------------------------------------------------------
// 11. Settings -> Device Status & Battery
// ---------------------------------------------------------------------------
void Screens::renderDeviceStatus(Canvas& c, const core::AppConfig& cfg,
                                 const core::DeviceTelemetry& tel, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const int pad = (W < 600) ? 16 : 24;

  int y = drawHeader(c, core::tr(cfg.lang, core::Str::SetStatus), "", true, cfg.lang, taps);
  y += 16;

  auto row = [&](const char* k, const std::string& v) {
    c.drawText(font_bold_18, pad, y, k, true);
    int lw = (W < 600) ? 170 : 230;
    c.drawTextTruncated(font_reg_20, pad + lw, y - 1, W - 2 * pad - lw, v, true);
    y += 38;
    c.drawHLine(pad, y - 8, W - 2 * pad, true);
  };

  // Battery
  std::string battVal = "—";
  if (tel.batteryValid) {
    char b[64];
    if (tel.currentValid) {
      std::snprintf(b, sizeof(b), "%d%%  (%d mV, %d mA)", tel.batteryPct, tel.voltageMv, tel.currentMa);
    } else {
      std::snprintf(b, sizeof(b), "%d%%  (%d mV)", tel.batteryPct, tel.voltageMv);
    }
    battVal = b;
  }
  row(core::tr(cfg.lang, core::Str::StatusBattery), battVal);
  row(core::tr(cfg.lang, core::Str::StatusUsbPower),
      tel.usbPower ? core::tr(cfg.lang, core::Str::StatusCharging)
                   : core::tr(cfg.lang, core::Str::StatusOnBattery));

  std::string wifiVal = tel.wifiConnected
                            ? (std::string(cfg.wifiSsid) + "  (" + std::to_string(tel.wifiRssi) + " dBm)")
                            : core::tr(cfg.lang, core::Str::WifiOffline);
  row(core::tr(cfg.lang, core::Str::StatusWifi), wifiVal);
  row(core::tr(cfg.lang, core::Str::StatusIp), tel.ipAddr.empty() ? "—" : tel.ipAddr);
  row(core::tr(cfg.lang, core::Str::StatusMac), tel.macAddr.empty() ? "—" : tel.macAddr);

  if (tel.envValid) {
    char e[48];
    std::snprintf(e, sizeof(e), "%.1f °C  ·  %.0f%% rF", tel.tempC, tel.humidityPct);
    row(core::tr(cfg.lang, core::Str::StatusEnv), e);
  }

  std::string dbVal = std::to_string(tel.dbStops) + " stops · " + std::to_string(tel.dbEntries);
  if (tel.dbOebbEntries > 0) {
    dbVal += " (incl. " + std::to_string(tel.dbOebbEntries) + " ÖBB)";
  } else {
    dbVal += " RBLs";
  }
  if (!tel.dbVersion.empty()) dbVal += " · " + tel.dbVersion;
  row(core::tr(cfg.lang, core::Str::StatusStationDb), dbVal);
  row(core::tr(cfg.lang, core::Str::StatusFirmware), std::string("Öffimonitor v") + OFFIMONITOR_VERSION);

  c.drawTextTruncated(font_reg_14, pad, H - 28, W - 2 * pad,
                      core::tr(cfg.lang, core::Str::StatusButtons), true);
}

// ---------------------------------------------------------------------------
// 12. Settings -> About (Developer Name, Email, Attribution)
// ---------------------------------------------------------------------------
void Screens::renderAbout(Canvas& c, const core::AppConfig& cfg, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int pad = (W < 600) ? 18 : 28;

  int y = drawHeader(c, core::tr(cfg.lang, core::Str::SetAbout), "", true, cfg.lang, taps);
  y += 22;

  // Brand header
  drawLogoBadge(c, pad, y, 72);
  c.drawText(font_bold_32, pad + 90, y + 4, core::tr(cfg.lang, core::Str::AppName), true);
  c.drawText(font_reg_20, pad + 90, y + 44,
             std::string(core::tr(cfg.lang, core::Str::AboutVersion)) + " " + OFFIMONITOR_VERSION, true);
  y += 96;

  Rect card = {pad, y, W - 2 * pad, 236};
  c.drawRoundRect(card.x, card.y, card.w, card.h, 10, 2, true);

  int cy = card.y + 18;
  auto infoRow = [&](const char* label, const std::string& val) {
    c.drawText(font_reg_16, card.x + 18, cy, label, true);
    c.drawTextTruncated(font_bold_24, card.x + 18, cy + 20, card.w - 36, val, true);
    cy += 56;
  };

  infoRow(core::tr(cfg.lang, core::Str::AboutDeveloper), OFFIMONITOR_DEV_NAME);
  infoRow(core::tr(cfg.lang, core::Str::AboutEmail), OFFIMONITOR_DEV_EMAIL);
  infoRow(core::tr(cfg.lang, core::Str::AboutDataSource), core::tr(cfg.lang, core::Str::AboutDataValue));
  c.drawText(font_reg_14, card.x + 18, cy + 4,
             std::string(core::tr(cfg.lang, core::Str::AboutHardware)) + ": Seeed reTerminal Sticky (ESP32-S3)", true);
}

// ---------------------------------------------------------------------------
// 13. Settings -> Factory Reset Confirmation
// ---------------------------------------------------------------------------
void Screens::renderFactoryReset(Canvas& c, const core::AppConfig& cfg, TapList& taps) {
  taps.clear();
  c.clear(false);
  const int W = c.width();
  const int H = c.height();
  const int pad = (W < 600) ? 20 : 40;

  int y = drawHeader(c, core::tr(cfg.lang, core::Str::SetReset), "", true, cfg.lang, taps);
  y += 44;

  c.drawAlertIcon(W / 2, y + 24, 24);
  y += 66;
  c.drawText(font_bold_32, pad, y, core::tr(cfg.lang, core::Str::ResetTitle), true, Align::Center, W - 2 * pad);
  y += 50;
  c.drawTextWrapped(font_reg_20, pad + 12, y, W - 2 * pad - 24, 4,
                    core::tr(cfg.lang, core::Str::ResetWarning), true, 6);

  int bw = std::min(240, (W - 2 * pad - 20) / 2);
  int bh = 54;
  int by = H - 86;
  drawButton(c, {W / 2 - bw - 10, by, bw, bh}, core::tr(cfg.lang, core::Str::Cancel),
             false, font_bold_24, taps, Action::Back);
  drawButton(c, {W / 2 + 10, by, bw, bh}, core::tr(cfg.lang, core::Str::ResetConfirm),
             true, font_bold_24, taps, Action::ConfirmFactoryReset);
}

}  // namespace ui
