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

constexpr int AND_WIDTH = 14;
constexpr int RADIO_LINE = 60;
constexpr int EDGE = 16;        // from the side of the screen to a control
constexpr int SIGN_WIDTH = 18;  // of the minus and the plus
constexpr int SLIDER_DOT_STEP = 7;  // from one dot of the line to the next
constexpr int SLIDER_NEEDLE = 4;

// Where the knob is on the track of a slider that runs down.
int sliderKnobY(const GfxRenderer& r, const Rect& track, const int permille) {
  const int dot = D(r, DOT_SMALL);
  return track.y + dot / 2 + (track.height - dot) * std::clamp(permille, 0, 1000) / 1000;
}

int sliderKnobX(const GfxRenderer& r, const Rect& track, const int permille) {
  const int knob = D(r, DOT_LARGE);
  return track.x + knob / 2 + (track.width - knob) * std::clamp(permille, 0, 1000) / 1000;
}

// The buttons in the row of the lights, under the icons of the strip.
enum Column { SUN, WARM, BOTH, COOL, INVERT, COLUMNS };

Rect columnRect(const GfxRenderer& r, const int column, const int y, const int height) {
  const int x = stripColumnX(r, column);
  return Rect(x, y, stripColumnX(r, column + 1) - x, height);
}

// The part of `cell` around the icon: a cell at the side of a wide screen reaches further to one side.
Rect ringRect(const GfxRenderer& r, const int column, const Rect& cell) {
  const int size = D(r, RING);
  return Rect(stripIconX(r, column) - size / 2, cell.y + (cell.height - size) / 2, size, size);
}

// The square of the icon in `cell`.
Rect iconRect(const GfxRenderer& r, const int column, const Rect& cell) {
  const int size = D(r, 24);
  return Rect(stripIconX(r, column) - size / 2, cell.y + cell.height / 2 - size / 2, size, size);
}

void ringCell(const GfxRenderer& r, const int column, const Rect& cell, const MaskArt& art, const bool ring) {
  const Rect rc = iconRect(r, column, cell);
  icon(r, art, rc);
  if (ring) themeRing(r, rc);
}

// A ring of dots, as wide as the solid one.
void dottedRing(const GfxRenderer& r, const Rect& icon) {
  constexpr int DOTS = 20;
  const Rect rc = themeRingPixels(r, icon);
  const int dot = rc.width * DOT_SMALL / RING;
  const GfxRenderer::PhysicalScope physical(r);
  const float radius = (rc.width - dot) / 2.0f;
  for (int i = 0; i < DOTS; ++i) {
    const float angle = 2 * static_cast<float>(M_PI) * i / DOTS;
    r.fillRoundedRect(rc.x + std::lround(radius * (1 + std::cos(angle))),
                      rc.y + std::lround(radius * (1 + std::sin(angle))), dot, dot, dot / 2, Color::Black);
  }
}

// The button for both lights, with a dotted line to each light. While both are on it has a ring, the lights have dotted
// rings and the lines are solid. `chosen` is the light that is on alone and has the ring, or BOTH, or COLUMNS for none.
void bothCell(const GfxRenderer& r, const Rect& cell, const int chosen) {
  const bool on = chosen == BOTH;
  ringCell(r, BOTH, cell, icon_cc_ampersand, on);
  if (on) {
    dottedRing(r, iconRect(r, WARM, cell));
    dottedRing(r, iconRect(r, COOL, cell));
  }
  const int thick = D(r, DOT_SMALL);
  const int y = cell.y + (cell.height - thick) / 2;
  const auto middle = [&](const int column) {
    const Rect rc = ringRect(r, column, cell);
    return rc.x + rc.width / 2;
  };
  // From the middle of a button to the end of the line; a solid line begins and ends inside the rings.
  const auto reach = [&](const int column) {
    if (on) return D(r, RING - 2) / 2;
    if (column == BOTH) return D(r, AND_WIDTH) / 2 + D(r, 3);
    return D(r, RING) / 2 + D(r, 3);  // the same with and without a ring
  };
  for (const int first : {WARM, BOTH}) {
    const int next = first == WARM ? BOTH : COOL;
    const int left = middle(first) + reach(first);
    const Rect line(left, y, middle(next) - reach(next) - left, thick);
    if (on) {
      r.fillRect(line.x, line.y, line.width, line.height, true);
    } else {
      themeDots(r, line);
    }
  }
}

// What uses the radio, under it when it goes off, and an X that ends it.
void radioLine(const GfxRenderer& r, const Rect& rc, const Rect& off, const radiouse::Use& use) {
  themeCell(r, rc);
  const int iconCell = D(r, 2 * (EDGE + 12));
  const MaskArt& art = use.kind == radiouse::Kind::Wifi         ? icon_k_wifi
                       : use.kind == radiouse::Kind::Files      ? icon_k_bluetooth
                       : use.kind == radiouse::Kind::Headphones ? icon_cc_headphones
                                                                : icon_cc_toggle_left_90;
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

// The square of a ring around an icon, `icon` being the square of the icon, in panel pixels: both have the same middle.
// In logical units one is an odd number and the other an even one.
Rect themeRingPixels(const GfxRenderer& r, const Rect& icon) {
  int x = icon.x, y = icon.y, width = icon.width, height = icon.height;
  r.physicalRect(x, y, width, height);
  int left = 0, top = 0, unit = D(r, 24), unitHeight = unit;
  r.physicalRect(left, top, unit, unitHeight);
  const int size = unit * RING / 24;
  return Rect(x + (width - size) / 2, y + (height - size) / 2, size, size);
}

void themeRing(const GfxRenderer& r, const Rect& icon) {
  // In panel pixels: a logical unit is not a whole number of them, and the line would come out thicker.
  const Rect rc = themeRingPixels(r, icon);
  const GfxRenderer::PhysicalScope physical(r);
  // Lucide's lines are 2 of 24. An arc comes out one pixel thicker than it is told.
  r.drawRoundedRect(rc.x, rc.y, rc.width, rc.height, std::max(1, rc.width * 2 / RING - 1), rc.width / 2, true);
}

void themeCell(const GfxRenderer& r, const Rect& rc) { plateLevel(r, rc, 0, false, false, Shade::PAPER); }

void themeUnderline(const GfxRenderer& r, const Rect& rc, const int contentWidth) {
  const int line = std::max(1, D(r, 2));
  const int width = std::min(rc.width, contentWidth + D(r, 8));
  r.fillRect(rc.x + (rc.width - width) / 2, rc.y + rc.height - line - D(r, 2), width, line, true);
}

void themeTextButton(const GfxRenderer& r, const Rect& rc, const char* text, const int font) {
  const int width = r.getTextWidth(font, text, BOLD);
  const int x = rc.x + (rc.width - width) / 2;
  const int y = rc.y + (rc.height - r.getLineHeight(font)) / 2;
  r.drawText(font, x, y, text, true, BOLD);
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
  if (line.height > line.width) {
    const int gaps = std::max(1, (line.height - line.width) / D(r, SLIDER_DOT_STEP));
    for (int i = 0; i <= gaps; ++i) {
      r.fillRoundedRect(line.x, line.y + (line.height - line.width) * i / gaps, line.width, line.width, line.width / 2,
                        Color::Black);
    }
    return;
  }
  const int gaps = std::max(1, (line.width - line.height) / D(r, SLIDER_DOT_STEP));
  for (int i = 0; i <= gaps; ++i) {  // a dot at each end
    r.fillRoundedRect(line.x + (line.width - line.height) * i / gaps, line.y, line.height, line.height, line.height / 2,
                      Color::Black);
  }
}

Rect themeSliderLine(const GfxRenderer& r, const Rect& track) {
  const int line = D(r, DOT_SMALL);
  if (track.height > track.width) return Rect(track.x + (track.width - line) / 2, track.y, line, track.height);
  return Rect(track.x, track.y + track.height - D(r, DOT_LARGE) / 2 - line / 2, track.width, line);
}

void themeSliderFill(const GfxRenderer& r, const Rect& track, const int from, const int to) {
  Rect fill = themeSliderLine(r, track);
  if (track.height > track.width) {
    fill.y = sliderKnobY(r, track, std::min(from, to));
    fill.height = sliderKnobY(r, track, std::max(from, to)) - fill.y;
  } else {
    fill.x = sliderKnobX(r, track, std::min(from, to));
    fill.width = sliderKnobX(r, track, std::max(from, to)) - fill.x;
  }
  r.fillRect(fill.x, fill.y, fill.width, fill.height, true);
  // A quick frame draws it in 4 scans, and black in 11.
  r.tintGray(fill.x, fill.y, fill.width, fill.height, Shade::STRONG);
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
  const int knob = D(r, DOT_LARGE);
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

// The line bends beside the slider, and goes from there to its place on it.
void themeSliderLink(const GfxRenderer& r, const int fromX, const int fromY, const int toY, const int sliderX,
                     const int end, const bool overOthers) {
  constexpr int BEND = 36;  // from the slider, design px
  constexpr int END = 12;
  constexpr int HALO = 7;
  int x[4] = {fromX, std::max(fromX, sliderX - D(r, BEND)), sliderX - D(r, END), sliderX - end};
  int y[4] = {fromY, fromY, toY, toY};
  // `place` for each point of it, `step` apart.
  const auto walk = [&](const float step, const auto& place) {
    float at = 0;
    for (int i = 0; i < 3; ++i) {
      const float dx = x[i + 1] - x[i];
      const float dy = y[i + 1] - y[i];
      const float length = std::hypot(dx, dy);
      for (; at < length; at += step) place(x[i] + dx * at / length, y[i] + dy * at / length);
      at -= length;
    }
  };
  if (overOthers) {
    // What it crosses has a gap there.
    const int halo = D(r, HALO);
    walk(halo / 4.0f, [&](const float px, const float py) {
      if (px > x[2]) return;
      r.fillRoundedRect(static_cast<int>(px) - halo / 2, static_cast<int>(py) - halo / 2, halo, halo, halo / 2,
                               Color::White);
    });
  }
  // The dots of the lines between rows (themeDottedHLine), in panel pixels as there: a logical unit is not a whole
  // number of them.
  for (int i = 0; i < 4; ++i) {
    int width = D(r, 1);
    int height = width;
    r.physicalRect(x[i], y[i], width, height);
  }
  const int dot = std::max(1, static_cast<int>(std::lround(2.0f * r.uiScale() / REFERENCE_UI_SCALE)));
  const GfxRenderer::PhysicalScope physical(r);
  walk(3.0f * dot, [&](const float px, const float py) {
    r.fillRect(static_cast<int>(std::lround(px)), static_cast<int>(std::lround(py)), dot, dot, true);
  });
}

void Theme::layoutControlCenter(const GfxRenderer& renderer, const ControlCenterSpec& spec,
                                ControlCenterLayout& layout) const {
  layout = ControlCenterLayout();
  const int width = renderer.getScreenWidth();
  const int h = D(renderer, 48);

  int y = spec.top >= 0 ? spec.top : stripHeaderHeight(renderer);
  if (spec.switches) {
    // The battery is in the last column, which belongs to the strip (stripRow()).
    layout.sun = columnRect(renderer, SUN, y, h);
    layout.toggle[0] = columnRect(renderer, COOL, y, h);
    layout.both = columnRect(renderer, BOTH, y, h);
    layout.toggle[1] = columnRect(renderer, WARM, y, h);
    layout.invert = columnRect(renderer, INVERT, y, h);
    y += h;
  }
  const bool paired = renderer.getScreenWidth() > renderer.getScreenHeight() && spec.slider[0] && spec.slider[1];
  for (const int i : {1, 0}) {  // the warm light first, as in the row of buttons
    if (!spec.slider[i]) continue;
    const int left = paired && i == 0 ? width / 2 : 0;  // side by side
    const int right = paired && i == 1 ? width / 2 : width;
    themeSliderCells(renderer, Rect(left, y, right - left, h), layout.minus[i], layout.track[i], layout.plus[i]);
    if (!paired || i == 0) y += h;
  }
  if (spec.radio) {
    layout.radio = Rect(0, y, width, D(renderer, RADIO_LINE));
    const int cell = D(renderer, 2 * (EDGE + 12));  // the X as far from the side as the icon
    layout.radioOff = Rect(width - cell, y, cell, layout.radio.height);
    y += layout.radio.height;
  }
  layout.bottom = y;
}

void Theme::drawControlCenter(GfxRenderer& renderer, const ControlCenterSpec& spec, const ControlCenterLayout& layout,
                              const ControlCenterState& state) const {
  const char* const lights[2] = {tr(STR_COOL), tr(STR_WARM)};
  if (spec.switches) {
    // The panel opens over another screen.
    themeCell(renderer, Rect(0, layout.sun.y, stripColumnX(renderer, COLUMNS), layout.sun.height));
    ringCell(renderer, SUN, layout.sun, icon_cc_sun, state.linked);
    int chosen = COLUMNS;
    if (!state.linked && (state.on[0] || state.on[1])) chosen = !state.on[1] ? COOL : !state.on[0] ? WARM : BOTH;
    ringCell(renderer, WARM, layout.toggle[1], icon_cc_flame, chosen == WARM);
    ringCell(renderer, COOL, layout.toggle[0], icon_cc_mountain_snow, chosen == COOL);
    bothCell(renderer, layout.both, chosen);
    ringCell(renderer, INVERT, layout.invert, icon_cc_contrast, state.inverted);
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
}
