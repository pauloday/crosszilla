// The quick settings, from the Figma "Frontlight panel" frame. Sizes are
// design pixels (designToLogical); they sit under the icon strip.
#include <BoardConfig.h>
#include <FreeInkUICore.h>
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <cstring>

#include "CrossPointSettings.h"
#include "UiFontIds.h"
#include "components/MaskIcon.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/statusBarIcons.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "components/theme/Theme.h"
#include "fontIds.h"

namespace {
constexpr int FONT = UI_10_FONT_ID;
constexpr auto BOLD = EpdFontFamily::BOLD;
int D(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

void icon(const GfxRenderer& r, const MaskArt& art, const Rect& rc) {
  const int s = D(r, 24);
  drawMaskArt(r, art, CC_ICON_SRC, rc.x + (rc.width - s) / 2, rc.y + (rc.height - s) / 2, s, true);
}

constexpr int SWITCH_WIDTH = 40;
constexpr int SWITCH_GAP = 6;  // to its label
constexpr int SLIDER_LINE = 3;
constexpr int SLIDER_DOT_STEP = 7;  // from one dot of the line to the next
constexpr int SLIDER_KNOB = 12;
constexpr int SLIDER_NEEDLE = 4;

int sliderKnobX(const GfxRenderer& r, const Rect& track, const int permille) {
  const int knob = D(r, SLIDER_KNOB);
  return track.x + knob / 2 + (track.width - knob) * std::clamp(permille, 0, 1000) / 1000;
}

int switchWidth(const GfxRenderer& r, const char* label) {
  return r.getTextWidth(FONT, label, BOLD) + D(r, SWITCH_GAP) + D(r, SWITCH_WIDTH);
}

// The label and the switch, centred in the cell.
void switchCell(const GfxRenderer& r, const Rect& rc, const char* label, const bool on) {
  themeCell(r, rc);
  const int width = D(r, SWITCH_WIDTH);
  const int height = D(r, 24);
  const int gap = D(r, SWITCH_GAP);
  const std::string text = r.truncatedText(FONT, label, rc.width - width - gap, BOLD);
  const int textWidth = r.getTextWidth(FONT, text.c_str(), BOLD);
  const int x = rc.x + (rc.width - textWidth - gap - width) / 2;
  r.drawText(FONT, x, rc.y + (rc.height - r.getLineHeight(FONT)) / 2, text.c_str(), true, BOLD);
  readerToggle(r, Rect(x + textWidth + gap, rc.y + (rc.height - height) / 2, width, height), on);
}
}  // namespace

constexpr int PLATE_LEVEL = Shade::PLACEHOLDER;  // surface/placeholder on paper

// Gray frames draw black for smooth corners, then tint it to the design's gray.
void plateLevel(const GfxRenderer& r, const Rect& rc, const int radius, const bool left, const bool right,
                const int level) {
  if (rc.width <= 0) return;
  const bool round = left || right;
  if (r.isGrayFrame()) {
    if (round) {
      r.fillRoundedRect(rc.x, rc.y, rc.width, rc.height, radius, left, right, left, right, Color::Black);
    } else {
      r.fillRect(rc.x, rc.y, rc.width, rc.height, true);
    }
    if (level < Shade::INK) r.tintGray(rc.x, rc.y, rc.width, rc.height, level);
    return;
  }
  const Color color = level >= Shade::INK ? Color::Black : Color::LightGray;
  if (round) {
    r.fillRoundedRect(rc.x, rc.y, rc.width, rc.height, radius, left, right, left, right, color);
  } else {
    r.fillRectDither(rc.x, rc.y, rc.width, rc.height, color);
  }
}

// A rounded plate in black (`dark`) or the light button gray.
void themePlate(const GfxRenderer& r, const Rect& rc, const int radius, const bool left, const bool right,
                const bool dark) {
  plateLevel(r, rc, radius, left, right, dark ? Shade::INK : PLATE_LEVEL);
}

void themeCell(const GfxRenderer& r, const Rect& rc) { plateLevel(r, rc, 0, false, false, Shade::PAPER); }

void themeUnderline(const GfxRenderer& r, const Rect& rc, const int contentWidth) {
  const int line = std::max(1, D(r, 2));
  const int width = std::min(rc.width, contentWidth + D(r, 8));
  r.fillRect(rc.x + (rc.width - width) / 2, rc.y + rc.height - line - D(r, 2), width, line, true);
}

Rect themeSliderTrack(const GfxRenderer& r, const Rect& cell) {
  const int inset = D(r, 2);
  return Rect(cell.x, cell.y + inset, cell.width, cell.height - 2 * inset);
}

Rect themeSliderLine(const GfxRenderer& r, const Rect& track) {
  const int line = D(r, SLIDER_LINE);
  return Rect(track.x, track.y + track.height - D(r, SLIDER_KNOB) / 2 - line / 2, track.width, line);
}

void themeSliderFill(const GfxRenderer& r, const Rect& track, const int from, const int to) {
  const Rect line = themeSliderLine(r, track);
  const int left = sliderKnobX(r, track, std::min(from, to));
  r.fillRect(left, line.y, sliderKnobX(r, track, std::max(from, to)) - left, line.height, true);
}

void themeSlider(const GfxRenderer& r, const Rect& track, const int font, const char* left, const char* right,
                 const int permille) {
  const int pad = D(r, 12);
  const int y = track.y + (track.height - r.getLineHeight(font)) / 2;
  const auto labels = [&](const bool ink) {
    r.drawText(font, track.x + pad, y, left, ink, BOLD);
    r.drawText(font, track.x + track.width - pad - r.getTextWidth(font, right, BOLD), y, right, ink, BOLD);
  };
  // The line and the knob on it lie below the text, all inside the track.
  const int knob = D(r, SLIDER_KNOB);
  const int needle = D(r, SLIDER_NEEDLE);
  const int centerX = sliderKnobX(r, track, permille);
  const int centerY = track.y + track.height - knob / 2;
  const int top = track.y + D(r, 8);
  const int x = centerX - needle / 2;
  const Rect line = themeSliderLine(r, track);
  const int gaps = std::max(1, (line.width - line.height) / D(r, SLIDER_DOT_STEP));
  for (int i = 0; i <= gaps; ++i) {  // a dot at each end
    r.fillRoundedRect(line.x + (line.width - line.height) * i / gaps, line.y, line.height, line.height, line.height / 2,
                      Color::Black);
  }
  r.fillRoundedRect(centerX - knob / 2, centerY - knob / 2, knob, knob, knob / 2, Color::Black);
  labels(true);
  r.fillRoundedRect(x, top, needle, centerY - top, needle / 2, Color::Black);
  const auto clip = r.getClipRect();
  r.setClipRect(x, track.y, needle, track.height);
  labels(false);
  r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
}

void Theme::layoutControlCenter(const GfxRenderer& renderer, const ControlCenterSpec& spec,
                                ControlCenterLayout& layout) const {
  layout = ControlCenterLayout();
  const int width = renderer.getScreenWidth();
  const int h = D(renderer, 48);

  int y = spec.top >= 0 ? spec.top : stripHeaderHeight(renderer);
  if (spec.switches) {
    // Each part gets the width it needs, and the same share of what is left.
    Rect* const cells[4] = {&layout.battery, &layout.toggle[0], &layout.toggle[1], &layout.link};
    const int need[4] = {themeBatteryWidth(renderer), switchWidth(renderer, tr(STR_COOL)),
                         switchWidth(renderer, tr(STR_WARM)), switchWidth(renderer, tr(STR_LINK))};
    const int spare = width - (need[0] + need[1] + need[2] + need[3]);
    for (int i = 0, x = 0; i < 4; ++i) {
      const int right = i == 3 ? width : x + need[i] + spare / 4;
      *cells[i] = Rect(x, y, right - x, h);
      x = right;
    }
    y += h;
  }
  // The buttons take a column each, the track the rest. Upright they stand under the icons of the strip.
  const bool landscape = renderer.getScreenWidth() > renderer.getScreenHeight();
  const bool paired = landscape && spec.slider[0] && spec.slider[1];  // side by side
  const int columns = landscape ? 12 : themeColumns();
  for (int i = 0; i < 2; ++i) {
    if (!spec.slider[i]) continue;
    const auto cell = [&](const int from, const int to) {
      const int x = width * from / columns;
      return Rect(x, y, width * to / columns - x, h);
    };
    const int first = paired && i == 1 ? columns / 2 : 0;
    const int end = paired && i == 0 ? columns / 2 : columns;
    layout.minus[i] = cell(first, first + 1);
    layout.track[i] = cell(first + 1, end - 1);
    layout.plus[i] = cell(end - 1, end);
    if (!paired || i == 1) y += h;
  }
  if (spec.tileCount > 0) {
    // Without Bluetooth the other two stretch to fill the row (Figma comment on the auto warmth panel, 17 Dec).
    const int side = D(renderer, CELL_HEIGHT);
    for (int i = 0; i < spec.tileCount; ++i) {
      const int left = width * i / spec.tileCount;
      layout.tile[i] = Rect(left, y, width * (i + 1) / spec.tileCount - left, side);
    }
    y += side;
  }
  layout.bottom = y;
}

void Theme::drawControlCenter(GfxRenderer& renderer, const ControlCenterSpec& spec, const ControlCenterLayout& layout,
                              const ControlCenterState& state) const {
  const char* const lights[2] = {tr(STR_COOL), tr(STR_WARM)};
  if (spec.switches) {
    themeCell(renderer, layout.battery);
    themeBattery(renderer, layout.battery);
    for (int i = 0; i < 2; ++i) switchCell(renderer, layout.toggle[i], lights[i], state.on[i]);
    switchCell(renderer, layout.link, tr(STR_LINK), state.linked);
  }
  for (int i = 0; i < 2; ++i) {
    if (!spec.slider[i]) continue;
    themeCell(renderer, layout.minus[i]);
    themeCell(renderer, layout.track[i]);
    themeCell(renderer, layout.plus[i]);
    char value[8];
    snprintf(value, sizeof(value), "%d%%", state.percent[i]);
    themeSlider(renderer, themeSliderTrack(renderer, layout.track[i]), FONT,
                state.linked ? tr(STR_BRIGHTNESS) : lights[i], value, state.percent[i] * 10);
    icon(renderer, icon_cc_minus, layout.minus[i]);
    icon(renderer, icon_cc_plus, layout.plus[i]);
  }

  const char* labels[CC_TILES] = {tr(STR_WIFI), tr(STR_INVERT), tr(STR_BLUETOOTH)};
  // A radio that is off is gray, hollow (Wi-Fi) or crossed out (Bluetooth), and its cell has no line.
  const MaskArt wifiOff{icon_wifiOff.gray, nullptr, nullptr};
  const MaskArt bluetoothOff{icon_bluetoothOff.gray, nullptr, nullptr};
  const MaskArt tileIcon[CC_TILES] = {state.tileOn[CC_TILE_WIFI] ? icon_k_wifi : wifiOff, icon_cc_inverted,
                                      state.tileOn[CC_TILE_BLUETOOTH] ? icon_bluetooth : bluetoothOff};
  for (int i = 0; i < spec.tileCount; ++i) {
    menuCell(renderer, layout.tile[i], &tileIcon[i], labels[i], state.tileOn[i]);
  }
}
