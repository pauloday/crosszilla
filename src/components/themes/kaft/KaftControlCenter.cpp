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
#include "KaftReaderMenu.h"
#include "KaftTheme.h"
#include "components/MaskIcon.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/kaftIcons.h"
#include "components/icons/statusBarIcons.h"
#include "UiFontIds.h"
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

void textAt(const GfxRenderer& r, const int x, const Rect& rc, const char* text, const bool ink) {
  r.drawText(FONT, x, rc.y + (rc.height - r.getLineHeight(FONT)) / 2, text, ink, BOLD);
}

// Disabled warmth row (auto warmth on). Figma 269:61240: the track fill is fill/track (#acaaa7,
// level 5), the minus and plus icon/tertiary, label and value text/primary.
#if CROSSPOINT_GRAY_UI_4TONE
constexpr int DISABLED_FILL_LEVEL = KaftShade::SECONDARY;
#else
constexpr int DISABLED_FILL_LEVEL = 5;
#endif
constexpr int DISABLED_ICON_LEVEL = KaftShade::TERTIARY;  // icon/tertiary

// A flat gray block: black, then tinted (the plate way); a dither where there are no grays.
void grayBlock(const GfxRenderer& r, const int x, const int y, const int w, const int h, const int level) {
  if (w <= 0 || h <= 0) return;
#if CROSSPOINT_GRAY_UI
  if (r.isGrayFrame()) {
    r.fillRect(x, y, w, h, true);
    r.tintGray(x, y, w, h, level);
    return;
  }
#else
  (void)level;
#endif
  r.fillRectDither(x, y, w, h, Color::LightGray);
}

// Label and value in a track: ink on the gray, paper over the black fill.
void trackText(const GfxRenderer& r, const Rect& tr, const char* label, const int percent) {
  char value[8];
  snprintf(value, sizeof(value), "%d%%", percent);
  const int pad = D(r, 12);
  const int valueX = tr.x + tr.width - pad - r.getTextWidth(FONT, value, BOLD);
  const int fill = tr.width * std::clamp(percent, 0, 100) / 100;
  const auto clip = r.getClipRect();
  r.setClipRect(tr.x + fill, tr.y, tr.width - fill, tr.height);
  textAt(r, tr.x + pad, tr, label, true);
  textAt(r, valueX, tr, value, true);
  r.setClipRect(tr.x, tr.y, fill, tr.height);
  textAt(r, tr.x + pad, tr, label, false);
  textAt(r, valueX, tr, value, false);
  r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
}

// The same, disabled: the fill in fill/track gray, label and value in text/primary on both sides of it.
void disabledTrack(const GfxRenderer& r, const Rect& tr, const char* label, const int percent) {
  char value[8];
  snprintf(value, sizeof(value), "%d%%", percent);
  const int pad = D(r, 12);
  const int valueX = tr.x + tr.width - pad - r.getTextWidth(FONT, value, BOLD);
  const int fill = tr.width * std::clamp(percent, 0, 100) / 100;
  grayBlock(r, tr.x, tr.y, fill, tr.height, DISABLED_FILL_LEVEL);
  textAt(r, tr.x + pad, tr, label, true);
  textAt(r, valueX, tr, value, true);
}
}  // namespace

constexpr int KAFT_PLATE_LEVEL = KaftShade::PLACEHOLDER;  // surface/placeholder on paper

// Gray frames draw black for smooth corners, then tint it to the design's gray.
void kaftPlateLevel(const GfxRenderer& r, const Rect& rc, const int radius, const bool left, const bool right,
                    const int level) {
  if (rc.width <= 0) return;
  const bool round = left || right;
#if CROSSPOINT_GRAY_UI
  if (r.isGrayFrame()) {
    if (round) {
      r.fillRoundedRect(rc.x, rc.y, rc.width, rc.height, radius, left, right, left, right, Color::Black);
    } else {
      r.fillRect(rc.x, rc.y, rc.width, rc.height, true);
    }
    if (level < KaftShade::INK) r.tintGray(rc.x, rc.y, rc.width, rc.height, level);
    return;
  }
#endif
  const Color color = level >= KaftShade::INK ? Color::Black : Color::LightGray;
  if (round) {
    r.fillRoundedRect(rc.x, rc.y, rc.width, rc.height, radius, left, right, left, right, color);
  } else {
    r.fillRectDither(rc.x, rc.y, rc.width, rc.height, color);
  }
}

// A rounded plate in black (`dark`) or the light button gray.
void kaftPlate(const GfxRenderer& r, const Rect& rc, const int radius, const bool left, const bool right,
               const bool dark) {
  kaftPlateLevel(r, rc, radius, left, right, dark ? KaftShade::INK : KAFT_PLATE_LEVEL);
}

void kaftCell(const GfxRenderer& r, const Rect& rc, const bool on) {
  kaftPlateLevel(r, rc, 0, false, false, on ? KaftShade::SELECTED : KaftShade::PAPER);
}

void KaftTheme::layoutControlCenter(const GfxRenderer& renderer, const ControlCenterSpec& spec,
                                    ControlCenterLayout& layout) const {
  layout = ControlCenterLayout();
  const int width = renderer.getScreenWidth();
  const int h = D(renderer, 48);

  int y = spec.top >= 0 ? spec.top : kaftStripHeaderHeight(renderer);
  const bool landscape = renderer.getScreenWidth() > renderer.getScreenHeight();  // the two sliders side by side
  const int columns = kaftColumns(renderer);  // the buttons take one each, the track the rest
  const int rowColumns = landscape && spec.brightness && spec.warmth ? columns / 2 : columns;
  int first = 0;
  const bool want[2] = {spec.brightness, spec.warmth};
  for (int i = 0; i < 2; ++i) {
    if (!want[i]) continue;
    const bool toggle = i == 1 || spec.lamp;
    const auto cell = [&](const int from, const int to) {
      const int x = kaftColumnX(renderer, from);
      return Rect(x, y, kaftColumnX(renderer, to) - x, h);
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
    const int side = D(renderer, KAFT_CELL_HEIGHT);
    for (int i = 0; i < spec.tileCount; ++i) {
      const int left = width * i / spec.tileCount;
      layout.tile[i] = Rect(left, y, width * (i + 1) / spec.tileCount - left, side);
    }
    y += side;
  }
  layout.bottom = y;
}

void KaftTheme::drawControlCenter(GfxRenderer& renderer, const ControlCenterSpec& spec,
                                  const ControlCenterLayout& layout, const ControlCenterState& state) const {
  const MaskArt rowIcon[2] = {icon_cc_light, icon_cc_warmth};
  for (int i = 0; i < 2; ++i) {
    if (layout.track[i].width <= 0) continue;
    kaftCell(renderer, layout.minus[i], false);
    kaftCell(renderer, layout.track[i], false);
    kaftCell(renderer, layout.plus[i], false);
    // Lower than its cell, so that the two tracks stay apart.
    const int inset = D(renderer, 6);
    const Rect tr{layout.track[i].x, layout.track[i].y + inset, layout.track[i].width, layout.track[i].height - 2 * inset};
    const bool locked = i == 1 && state.autoWarmth;
    if (locked) {
      disabledTrack(renderer, tr, tr(STR_AUTO_WARMTH), state.percent[i]);
      iconLevel(renderer, icon_cc_minus, layout.minus[i], DISABLED_ICON_LEVEL);
      iconLevel(renderer, icon_cc_plus, layout.plus[i], DISABLED_ICON_LEVEL);
    } else {
      const int fill = tr.width * std::clamp(state.percent[i], 0, 100) / 100;
      if (fill > 0) renderer.fillRect(tr.x, tr.y, fill, tr.height, true);
      trackText(renderer, tr, i == 0 ? tr(STR_BRIGHTNESS) : tr(STR_WARMTH), state.percent[i]);
      icon(renderer, icon_cc_minus, layout.minus[i]);
      icon(renderer, icon_cc_plus, layout.plus[i]);
    }
    const auto& tg = layout.toggle[i];
    if (tg.width > 0) {
      // Off, and with auto warmth: paper, like the tiles.
      kaftCell(renderer, tg, state.toggleOn[i] && !locked);
      icon(renderer, locked ? icon_cc_autoWarmth : rowIcon[i], tg);
    }
  }

  const char* labels[CC_TILES] = {tr(STR_WIFI), tr(STR_INVERT), tr(STR_BLUETOOTH)};
  // A radio that is off is gray, hollow (Wi-Fi) or crossed out (Bluetooth), and its cell is not gray.
  const MaskArt wifiOff{icon_wifiOff.gray, nullptr, nullptr};
  const MaskArt bluetoothOff{icon_bluetoothOff.gray, nullptr, nullptr};
  const MaskArt tileIcon[CC_TILES] = {state.tileOn[CC_TILE_WIFI] ? icon_k_wifi : wifiOff, icon_cc_inverted,
                                      state.tileOn[CC_TILE_BLUETOOTH] ? icon_bluetooth : bluetoothOff};
  for (int i = 0; i < spec.tileCount; ++i) {
    kaftMenuCell(renderer, layout.tile[i], &tileIcon[i], labels[i], state.tileOn[i]);
  }
}
