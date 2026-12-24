// The quick settings, from the Figma "Frontlight panel" frame. Sizes are
// design pixels (designToLogical); they sit under the icon strip.
#include <BoardConfig.h>
#include <FreeInkUICore.h>
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>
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

// A single-layer icon at a flat gray level (the disabled minus and plus).
void iconLevel(const GfxRenderer& r, const MaskArt& art, const Rect& rc, const int level) {
  const int s = D(r, 24);
  drawMaskIcon(r, art.ink, CC_ICON_SRC, CC_ICON_SRC, true, rc.x + (rc.width - s) / 2, rc.y + (rc.height - s) / 2, s, s,
               true, level);
}

constexpr int SLIDER_LINE = 3;
constexpr int SLIDER_DOT_STEP = 7;  // from one dot of the line to the next
constexpr int SLIDER_KNOB = 12;
constexpr int SLIDER_NEEDLE = 4;
constexpr int DISABLED_ICON_LEVEL = Shade::TERTIARY;  // the warmth row while auto warmth is on

int sliderKnobX(const GfxRenderer& r, const Rect& track, const int permille) {
  const int knob = D(r, SLIDER_KNOB);
  return track.x + knob / 2 + (track.width - knob) * std::clamp(permille, 0, 1000) / 1000;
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
  const bool landscape = renderer.getScreenWidth() > renderer.getScreenHeight();  // the two sliders side by side
  // The buttons take a column each, the track the rest. Upright they stand under the icons of the strip.
  const int columns = landscape ? 12 : themeColumns();
  const int rowColumns = landscape && spec.brightness && spec.warmth ? columns / 2 : columns;
  int first = 0;
  const bool want[2] = {spec.brightness, spec.warmth};
  for (int i = 0; i < 2; ++i) {
    if (!want[i]) continue;
    const bool toggle = i == 1 || spec.lamp;
    const auto cell = [&](const int from, const int to) {
      const int x = width * from / columns;
      return Rect(x, y, width * to / columns - x, h);
    };
    const bool beside = i == 0 && rowColumns < columns;
    const int end = beside ? rowColumns : columns;
    const int minus = first + (toggle ? 1 : 0);
    layout.toggle[i] = toggle ? cell(first, minus) : Rect();
    layout.minus[i] = cell(minus, minus + 1);
    layout.track[i] = cell(minus + 1, end - 1);
    layout.plus[i] = cell(end - 1, end);
    if (beside) {
      first = rowColumns;
    } else {
      y += h;
    }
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
  const MaskArt rowIcon[2] = {icon_cc_light, icon_cc_warmth};
  for (int i = 0; i < 2; ++i) {
    if (layout.track[i].width <= 0) continue;
    themeCell(renderer, layout.minus[i]);
    themeCell(renderer, layout.track[i]);
    themeCell(renderer, layout.plus[i]);
    const bool locked = i == 1 && state.autoWarmth;
    char value[8];
    snprintf(value, sizeof(value), "%d%%", state.percent[i]);
    themeSlider(renderer, themeSliderTrack(renderer, layout.track[i]), FONT,
                i == 0   ? tr(STR_BRIGHTNESS)
                : locked ? tr(STR_AUTO_WARMTH)
                         : tr(STR_WARMTH),
                value, state.percent[i] * 10);
    if (locked) {
      iconLevel(renderer, icon_cc_minus, layout.minus[i], DISABLED_ICON_LEVEL);
      iconLevel(renderer, icon_cc_plus, layout.plus[i], DISABLED_ICON_LEVEL);
    } else {
      icon(renderer, icon_cc_minus, layout.minus[i]);
      icon(renderer, icon_cc_plus, layout.plus[i]);
    }
    const auto& tg = layout.toggle[i];
    if (tg.width > 0) {
      // Off, and with auto warmth: no line, like the tiles.
      themeCell(renderer, tg);
      icon(renderer, locked ? icon_cc_autoWarmth : rowIcon[i], tg);
      if (state.toggleOn[i] && !locked) themeUnderline(renderer, tg, D(renderer, 24));
    }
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
