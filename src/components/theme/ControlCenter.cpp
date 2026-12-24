// The quick settings, from the Figma "Frontlight panel" frame. Sizes are
// design pixels (designToLogical); they sit under the icon strip.
#include <BoardConfig.h>
#include <FreeInkUICore.h>
#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <cstring>

#include "CrossPointSettings.h"
#include "UiFontIds.h"
#include "components/DragLine.h"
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

constexpr int LIGHT_CELL = 54;  // of a light, and of the link between the two
constexpr int LIGHT_RING = 38;
constexpr int LIGHT_RING_DOTS = 16;  // about as far apart as those of a line
constexpr int RADIO_LINE = 60;
constexpr int EDGE = 16;        // from the side of the screen to a control
constexpr int SIGN_WIDTH = 18;  // of the minus and the plus
constexpr int SLIDER_LINE = 3;
constexpr int SLIDER_DOT_STEP = 7;  // from one dot of the line to the next
constexpr int SLIDER_KNOB = 12;
constexpr int SLIDER_NEEDLE = 4;

int sliderKnobX(const GfxRenderer& r, const Rect& track, const int permille) {
  const int knob = D(r, SLIDER_KNOB);
  return track.x + knob / 2 + (track.width - knob) * std::clamp(permille, 0, 1000) / 1000;
}

enum class Ring : uint8_t { None, Dotted, Solid };

// The bulb or a light, with a ring around it.
void lightCell(const GfxRenderer& r, const Rect& rc, const MaskArt& art, const Ring ring) {
  themeCell(r, rc);
  icon(r, art, rc);
  const int size = D(r, LIGHT_RING);
  if (ring == Ring::Solid) {
    r.drawRoundedRect(rc.x + (rc.width - size) / 2, rc.y + (rc.height - size) / 2, size, size, D(r, 5) / 2, size / 2,
                      true);
  } else if (ring == Ring::Dotted) {
    const int dot = D(r, SLIDER_LINE);
    const float radius = (size - dot) / 2.0f;
    for (int i = 0; i < LIGHT_RING_DOTS; ++i) {
      const float angle = 2 * static_cast<float>(M_PI) * i / LIGHT_RING_DOTS;
      const int x = rc.x + static_cast<int>(lroundf((rc.width - dot) / 2.0f + radius * cosf(angle)));
      const int y = rc.y + static_cast<int>(lroundf((rc.height - dot) / 2.0f + radius * sinf(angle)));
      r.fillRoundedRect(x, y, dot, dot, dot / 2, Color::Black);
    }
  }
}

// Dots from the link's icon to the rings at both sides while the lights are linked. Drawn after them: the dots begin in
// their cells.
void linkCell(const GfxRenderer& r, const Rect& rc, const bool linked) {
  themeCell(r, rc);
  icon(r, icon_cc_link, rc);
  if (!linked) return;
  const int dot = D(r, SLIDER_LINE);
  const int space = D(r, 3);  // to the icon and the ring
  const int from = D(r, LIGHT_CELL - LIGHT_RING) / 2;  // the ring's edge to this cell
  const int length = from + (rc.width - D(r, 24)) / 2 - 2 * space;
  const int y = rc.y + (rc.height - dot) / 2;
  themeDots(r, Rect(rc.x - from + space, y, length, dot));
  themeDots(r, Rect(rc.x + rc.width + from - space - length, y, length, dot));
}

// What uses the radio, under it when it goes off, and an X that ends it.
void radioLine(const GfxRenderer& r, const Rect& rc, const Rect& off, const radiouse::Use& use) {
  themeCell(r, rc);
  const int iconCell = D(r, 2 * (EDGE + 12));
  const MaskArt& art = use.kind == radiouse::Kind::Wifi         ? icon_k_wifi
                       : use.kind == radiouse::Kind::Headphones ? icon_cc_headphones
                                                                : icon_cc_pageTurner;
  icon(r, art, Rect(rc.x, rc.y, iconCell, rc.height));
  icon(r, icon_k_x, off);
  const int x = rc.x + D(r, EDGE + 24 + 12);
  const int room = off.x - x;
  const int height = r.getLineHeight(FONT);
  const int detailHeight = r.getLineHeight(UI_SMALL_FONT_ID);
  const int y = rc.y + (rc.height - height - detailHeight) / 2;
  r.drawText(FONT, x, y, r.truncatedText(FONT, use.name.c_str(), room, BOLD).c_str(), true, BOLD);
  r.drawText(UI_SMALL_FONT_ID, x, y + height, r.truncatedText(UI_SMALL_FONT_ID, use.detail.c_str(), room).c_str());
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

void themeSliderCells(const GfxRenderer& r, const Rect& rc, Rect& minus, Rect& track, Rect& plus) {
  const int cell = D(r, 2 * (EDGE + SIGN_WIDTH / 2));
  minus = Rect(rc.x, rc.y, cell, rc.height);
  track = Rect(rc.x + cell, rc.y, rc.width - 2 * cell, rc.height);
  plus = Rect(rc.x + rc.width - cell, rc.y, cell, rc.height);
}

Rect themeSliderTrack(const GfxRenderer& r, const Rect& cell) {
  const int inset = D(r, 2);
  return Rect(cell.x, cell.y + inset, cell.width, cell.height - 2 * inset);
}

void themeDots(const GfxRenderer& r, const Rect& line) {
  const int gaps = std::max(1, (line.width - line.height) / D(r, SLIDER_DOT_STEP));
  for (int i = 0; i <= gaps; ++i) {  // a dot at each end
    r.fillRoundedRect(line.x + (line.width - line.height) * i / gaps, line.y, line.height, line.height, line.height / 2,
                      Color::Black);
  }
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
  themeDots(r, themeSliderLine(r, track));
  r.fillRoundedRect(centerX - knob / 2, centerY - knob / 2, knob, knob, knob / 2, Color::Black);
  labels(true);
  r.fillRoundedRect(x, top, needle, centerY - top, needle / 2, Color::Black);
  const auto clip = r.getClipRect();
  r.setClipRect(x, track.y, needle, track.height);
  labels(false);
  r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
  dragline::knobDrawn(r, track, permille);
}

void Theme::layoutControlCenter(const GfxRenderer& renderer, const ControlCenterSpec& spec,
                                ControlCenterLayout& layout) const {
  layout = ControlCenterLayout();
  const int width = renderer.getScreenWidth();
  const int h = D(renderer, 48);

  int y = spec.top >= 0 ? spec.top : stripHeaderHeight(renderer);
  if (spec.switches) {
    // The lights in the middle between the bulb and the battery.
    const int edge = D(renderer, EDGE);
    const int cell = D(renderer, LIGHT_CELL);
    const int bulb = 2 * edge + D(renderer, LIGHT_RING);  // its ring starts at the edge padding
    const int left = (bulb - edge + width - edge - themeBatteryWidth(renderer) - 3 * cell) / 2;
    layout.bulb = Rect(0, y, bulb, h);
    layout.toggle[0] = Rect(left, y, cell, h);
    layout.link = Rect(left + cell, y, cell, h);
    layout.toggle[1] = Rect(left + 2 * cell, y, cell, h);
    layout.battery = Rect(left + 3 * cell, y, width - left - 3 * cell, h);
    y += h;
  }
  const bool paired = renderer.getScreenWidth() > renderer.getScreenHeight() && spec.slider[0] && spec.slider[1];
  for (int i = 0; i < 2; ++i) {
    if (!spec.slider[i]) continue;
    const int left = paired && i == 1 ? width / 2 : 0;  // side by side
    const int right = paired && i == 0 ? width / 2 : width;
    themeSliderCells(renderer, Rect(left, y, right - left, h), layout.minus[i], layout.track[i], layout.plus[i]);
    if (!paired || i == 1) y += h;
  }
  if (spec.radio) {
    layout.radio = Rect(0, y, width, D(renderer, RADIO_LINE));
    const int cell = D(renderer, 2 * (EDGE + 12));  // the X as far from the side as the icon
    layout.radioOff = Rect(width - cell, y, cell, layout.radio.height);
    y += layout.radio.height;
  }
  if (spec.tileCount > 0) {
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
    // Solid: turned on itself. Dotted: on through the other, the lights through the bulb or the bulb through a light.
    const bool lit = state.on[0] || state.on[1];
    const Ring own = state.linked ? Ring::Dotted : Ring::Solid;
    lightCell(renderer, layout.bulb, icon_cc_bulb, state.linked ? Ring::Solid : lit ? Ring::Dotted : Ring::None);
    lightCell(renderer, layout.toggle[0], icon_cc_snowflake, state.on[0] ? own : Ring::None);
    lightCell(renderer, layout.toggle[1], icon_cc_flame, state.on[1] ? own : Ring::None);
    linkCell(renderer, layout.link, state.linked);
    themeCell(renderer, layout.battery);
    themeBattery(renderer, layout.battery.y);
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

  if (spec.radio) radioLine(renderer, layout.radio, layout.radioOff, state.radio);

  const char* labels[CC_TILES] = {tr(STR_INVERT)};
  const MaskArt tileIcon[CC_TILES] = {icon_cc_inverted};
  for (int i = 0; i < spec.tileCount; ++i) {
    menuCell(renderer, layout.tile[i], &tileIcon[i], labels[i], state.tileOn[i]);
  }
}
