// Status bars, from the Figma "Status Bar" component. Figma pixels are 4/3
// logical pixels (1 Figma px = 2 panel px at the 1.5 UI scale).
#include <BoardConfig.h>
#include <FreeInkUICore.h>
#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "CrossPointSettings.h"
#include "UiFontIds.h"
#include "activities/RenderLock.h"
#include "components/ClockFace.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/StatusLine.h"
#include "components/StripTapTarget.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/statusBarIcons.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"
#include "timers/Timers.h"
#include "util/AutoClock.h"

namespace {
constexpr int PAD = 11;         // 8 Figma px, around the bar
constexpr int ROW = 24;         // 18
constexpr int ROW_BAR_GAP = 8;  // 6, text row to progress bar
constexpr int ICON_BOX = 24;    // 18, an icon's artboard (its glyph is smaller)
// The battery is as high as an icon's glyph and a little wider, so that 100 fits. Design px, as the gap to the bolt.
constexpr int BATTERY_WIDTH = 26;
constexpr int BATTERY_HEIGHT = 16;
constexpr int BATTERY_CAP = 2;
constexpr int BATTERY_FONT = UI_CAPTION_FONT_ID;
constexpr int BOOK_GLYPH_HALF = 11;  // from the middle of the last icon to its visible side
constexpr int BATTERY_GAP = 3;
constexpr int ROW_UNDER_STRIP = 48;  // that of the lights, or a title
constexpr int SLASH_GAP = 3;    // 2, around the "/" of the page count
// Under a text (themeAudioFoot) and in the foot of a menu.
constexpr int FOOT_LINE_GAP = 5;  // 4
constexpr int MENU_BAR = 4;      // the bar in a menu: 6
constexpr int INFO_GAP = 8;       // 6, a menu's info line to the title below it
// A title that is too long for one line goes on below it. No title needs this many lines; it keeps a broken one from
// filling the screen.
constexpr int TITLE_LINES = 8;
constexpr int HEADER_PAD = 21;    // 16, from the side edges
// The icon strip above a title row (stripHeaderHeight). A header band starts at HEADER_STATUS_TOP, so its strip is
// what is left of the 57 Figma px below that.
constexpr int HEADER_BAR = 76;
constexpr int HEADER_STRIP = HEADER_BAR - Theme::HEADER_STATUS_TOP;
constexpr int FONT = UI_10_FONT_ID;
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr int SLASH_LEVEL = Shade::TERTIARY;  // text/tertiary
constexpr int TRACK_LEVEL = Shade::TRACK;     // fill/track
constexpr int FILL_LEVEL = Shade::STRONG;     // fill/strong

int barThickness(const int barPx) { return ((barPx + 2) * 4 + 1) / 3; }

// A progress bar, `fillW` of its `w` filled.
void progressTrack(const GfxRenderer& r, const int x, const int y, const int w, const int thickness, const int fillW) {
  const int radius = thickness / 2;
  if (r.isGrayFrame()) {
    // Drawn in black for its smooth round ends, then tinted to the design's
    // grays. The filled part keeps the track's round start and ends square.
    r.fillRoundedRect(x, y, w, thickness, radius, Color::Black);
    r.tintGray(x, y, w, thickness, TRACK_LEVEL);
    if (fillW > 0) {
      r.fillRoundedRect(x, y, fillW, thickness, radius, true, false, true, false, Color::Black);
      r.tintGray(x, y, fillW, thickness, FILL_LEVEL);
    }
  } else
  {
    // B/W without a gray pass (text anti-aliasing off, pages with images):
    // the bar is never dithered, so the track is a thin black line through
    // the middle and the filled part is solid.
    const int line = std::max(1, thickness / 4);
    r.fillRect(x, y + (thickness - line) / 2, w, line, true);
    if (fillW > 0) {
      r.fillRoundedRect(x, y, fillW, thickness, radius, true, false, true, false, Color::Black);
    }
  }
}

// Ink bounds of a status icon, in mask pixels: the union of all layers.
struct InkBox {
  int left, right, top, bottom;
};

InkBox inkBox(const MaskArt& art) {
  InkBox box{STATUS_ICON_SRC, -1, STATUS_ICON_SRC, -1};
  for (int y = 0; y < STATUS_ICON_SRC; ++y) {
    for (int x = 0; x < STATUS_ICON_SRC; ++x) {
      const int i = y * STATUS_ICON_SRC + x;
      const int bit = 0x80 >> (i & 7);
      const auto has = [&](const uint8_t* layer) { return layer && !(layer[i >> 3] & bit); };
      const bool inked = has(art.ink) || has(art.gray) || has(art.dark);
      if (!inked) continue;
      box.left = std::min(box.left, x);
      box.right = std::max(box.right, x);
      box.top = std::min(box.top, y);
      box.bottom = std::max(box.bottom, y);
    }
  }
  if (box.right < 0) box = {0, STATUS_ICON_SRC - 1, 0, STATUS_ICON_SRC - 1};
  return box;
}

// Draws an icon at its design size with its glyph's left edge on `x`, centred on the text row. Returns the glyph's
// width.
int drawIcon(const GfxRenderer& renderer, const MaskArt& art, const int x, const int rowY) {
  const InkBox box = inkBox(art);
  const auto scaled = [](const int v) { return (v * ICON_BOX + STATUS_ICON_SRC / 2) / STATUS_ICON_SRC; };
  const int glyphW = scaled(box.right + 1) - scaled(box.left);
  const int iconX = x - scaled(box.left);
  const int iconY = rowY + ROW / 2 - (scaled(box.top) + scaled(box.bottom + 1)) / 2;
  drawMaskArt(renderer, art, STATUS_ICON_SRC, iconX, iconY, ICON_BOX, true);
  return glyphW;
}

// Top of a text line that puts the digits' ink on `centerY`.
int textTop(const GfxRenderer& renderer, const int centerY) {
  const auto font = renderer.getFontMap().find(FONT);
  if (font != renderer.getFontMap().end()) {
    if (const auto glyph = font->second.getGlyph('0', BOLD)) {
      const float scale = renderer.uiScale();
      const int glyphTop = static_cast<int>(lroundf(glyph->top / scale));
      const int glyphH = static_cast<int>(lroundf(glyph->height / scale));
      return centerY - (renderer.getFontAscenderSize(FONT) - glyphTop) - glyphH / 2;
    }
  }
  return centerY - renderer.getLineHeight(FONT) / 2;
}

int textWidth(const GfxRenderer& renderer, const char* text) { return renderer.getTextWidth(FONT, text, BOLD); }

// Draws `text` at x and returns its width.
int drawText(const GfxRenderer& renderer, const int x, const int top, const char* text) {
  renderer.drawText(FONT, x, top, text, true, BOLD);
  return textWidth(renderer, text);
}

// Width of an icon's glyph at its design size (drawIcon's measure, without drawing).
int iconWidth(const MaskArt& art) {
  const InkBox box = inkBox(art);
  const auto scaled = [](const int v) { return (v * ICON_BOX + STATUS_ICON_SRC / 2) / STATUS_ICON_SRC; };
  return scaled(box.right + 1) - scaled(box.left);
}

// A battery on its side that ends at `right` and is filled as far as it is full, with the percentage inside: white over
// the filled part. While it charges, a bolt is before it. On the clock screen, where nothing else shows that this is a
// battery and not the time, it is larger and has the percent sign.
struct BatterySize {
  int width, height, radius;
};
constexpr BatterySize BATTERY = {BATTERY_WIDTH, BATTERY_HEIGHT, 4};
constexpr BatterySize LARGE_BATTERY = {34, 23, 5};

int batteryPercent() { return std::clamp<int>(powerManager.getBatteryPercentage(), 0, 100); }

bool charging(const int percent) { return gpio.isUsbConnected() && percent < 100; }

void chargingBolt(const GfxRenderer& r, const int right, const int centerY, const int percent) {
  if (!charging(percent)) return;
  drawIcon(r, icon_zap, right - designToLogical(r, BATTERY_GAP) - iconWidth(icon_zap), centerY - ROW / 2);
}

void batteryLabel(const GfxRenderer& r, const int right, const int centerY, const bool large) {
  const BatterySize& size = large ? LARGE_BATTERY : BATTERY;
  const int percent = batteryPercent();
  char text[5];
  snprintf(text, sizeof(text), large && percent < 100 ? "%d%%" : "%d", percent);  // "100%" is too wide
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  const int w = D(size.width);
  const int h = D(size.height);
  const int cap = D(BATTERY_CAP);
  const int line = std::max(1, D(2));
  const int radius = D(size.radius);
  const int x = right - cap - w;
  const int y = centerY - h / 2;
  chargingBolt(r, x, centerY, percent);
  r.fillRect(x + w, centerY - D(6) / 2, cap, D(6), true);
  r.drawRoundedRect(x, y, w, h, line, radius, true);
  const int textX = x + (w - r.getTextWidth(BATTERY_FONT, text, BOLD)) / 2;
  const int top = centerY - r.getLineHeight(BATTERY_FONT) / 2;
  r.drawText(BATTERY_FONT, textX, top, text, true, BOLD);
  const int full = w * percent / 100;
  if (full <= line) return;
  const auto clip = r.getClipRect();
  r.setClipRect(x, y, full, h);
  r.fillRoundedRect(x, y, w, h, radius, Color::Black);
  r.drawText(BATTERY_FONT, textX, top, text, false, BOLD);
  r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
}

int batteryWidth(const GfxRenderer& r) { return designToLogical(r, BATTERY_WIDTH) + designToLogical(r, BATTERY_CAP); }

// The content of a foot, between the side edges.
struct FootSpan {
  int left, right;
};
FootSpan footSpan(const GfxRenderer& r) {
  int t, insetRight, b, insetLeft;
  r.getOrientedViewableTRBL(&t, &insetRight, &b, &insetLeft);
  return {insetLeft + HEADER_PAD, r.getScreenWidth() - insetRight - HEADER_PAD};
}

// A title in `span`, `gap` below what is above it. A long one takes more lines. Returns the height, 0 without a title;
// without `draw` it only measures.
int titleBlock(const GfxRenderer& r, const FootSpan& span, const int top, const int gap, const std::string& title,
               const EpdFontFamily::Style style, const bool draw) {
  int y = top;
  for (const auto& line : r.wrappedText(FONT, title.c_str(), span.right - span.left, TITLE_LINES, style)) {
    if (y == top) y += gap;
    if (draw) r.drawText(FONT, span.left, textTop(r, y + ROW / 2), line.c_str(), true, style);
    y += ROW;
  }
  return y - top;
}

// The same for the title below a menu's info line.
int menuTitle(const GfxRenderer& r, const int top, const std::string& title, const bool draw) {
  return titleBlock(r, footSpan(r), top, INFO_GAP, title, BOLD, draw);
}

// The section below the title.
int menuSection(const GfxRenderer& r, const int top, const std::string& section, const bool draw) {
  return titleBlock(r, footSpan(r), top, FOOT_LINE_GAP, section, EpdFontFamily::REGULAR, draw);
}

// A position, "3/10", that ends at `right`: its slash is gray, with a little space around it. Returns its left edge.
int positionLabel(const GfxRenderer& r, const int right, const int rowY, const std::string& text) {
  const int top = textTop(r, rowY + ROW / 2);
  const size_t slash = text.find('/');
  const std::string last = slash == std::string::npos ? text : text.substr(slash + 1);
  int x = right - textWidth(r, last.c_str());
  drawText(r, x, top, last.c_str());
  if (slash == std::string::npos) return x;
  const int slashW = textWidth(r, "/");
  x -= SLASH_GAP + slashW;
  drawText(r, x, top, "/");
  r.tintGray(x, rowY, slashW, ROW, SLASH_LEVEL);
  const std::string first = text.substr(0, slash);
  x -= SLASH_GAP + textWidth(r, first.c_str());
  drawText(r, x, top, first.c_str());
  return x;
}

}  // namespace

namespace {
// Between a title at the bottom of a screen and what is above it.
void footSeparator(const GfxRenderer& r, const int footTop) {
  themeDottedHLine(r, 0, footTop, r.getScreenWidth(), designToLogical(r, 1));
}
}  // namespace

int footLineHeight() { return PAD + ROW + PAD; }

int menuFootHeight(const GfxRenderer& r, const std::string& title) {
  const int height = titleBlock(r, footSpan(r), 0, 0, title, BOLD, /*draw=*/false);
  return height > 0 ? PAD + height + PAD : 0;
}

void menuFoot(const GfxRenderer& r, const int footTop, const std::string& title) {
  if (title.empty()) return;
  footSeparator(r, footTop);
  titleBlock(r, footSpan(r), footTop + PAD, 0, title, BOLD, /*draw=*/true);
}

int audioFootHeight(const GfxRenderer& r, const AudioFoot& foot) {
  return PAD + ROW + ROW_BAR_GAP + barThickness(MENU_BAR) + PAD + menuTitle(r, 0, foot.title, /*draw=*/false) +
         menuSection(r, 0, foot.sub, /*draw=*/false);
}

void themeAudioFoot(const GfxRenderer& r, const int footTop, const AudioFoot& foot) {
  const FootSpan span = footSpan(r);
  const int thickness = barThickness(MENU_BAR);
  const int barY = footTop + audioFootHeight(r, foot) - PAD - thickness;
  footSeparator(r, footTop);
  const int titleHeight = menuTitle(r, 0, foot.title, /*draw=*/false);
  const int sectionHeight = menuSection(r, 0, foot.sub, /*draw=*/false);
  const int y = barY - ROW_BAR_GAP - sectionHeight - titleHeight - ROW;
  if (!foot.right.empty()) positionLabel(r, span.right, y, foot.right);
  menuTitle(r, y + ROW, foot.title, /*draw=*/true);
  menuSection(r, y + ROW + titleHeight, foot.sub, /*draw=*/true);
  const int width = span.right - span.left;
  progressTrack(r, span.left, barY, width, thickness, width * std::clamp(foot.percent, 0, 100) / 100);
}

// Folded page corner (Figma "Bookmark", 32 design px), flush with the top-right
// viewable edge. Normal colours: a 2 px outline (left and bottom edges with a
// rounded bottom-left corner, plus the fold line) and the folded-away triangle
// filled with ink. Inverted colours (Figma 269:61712): only the lower-left
// triangle under the diagonal, filled, with the rounded corner; the output is
// inverted, so it shows light on the dark page.
void bookmarkCorner(const GfxRenderer& renderer) {
  int insetTop, insetRight, insetBottom, insetLeft;
  renderer.getOrientedViewableTRBL(&insetTop, &insetRight, &insetBottom, &insetLeft);
  const int s = designToLogical(renderer, 32);
  const float u = 32.0f / static_cast<float>(s);  // design px per logical px
  const int x0 = renderer.getScreenWidth() - insetRight - s;
  const int y0 = insetTop;
  const bool inverted = SETTINGS.screenInverted != 0;
  for (int py = 0; py < s; ++py) {
    for (int px = 0; px < s; ++px) {
      const float x = (static_cast<float>(px) + 0.5f) * u;
      const float y = (static_cast<float>(py) + 0.5f) * u;
      // Outer bottom-left corner, radius 4.
      if (x < 4.0f && y > 28.0f) {
        const float dx = 4.0f - x, dy = y - 28.0f;
        if (dx * dx + dy * dy > 16.0f) continue;
      }
      if (inverted) {
        if (y >= x) renderer.drawPixel(x0 + px, y0 + py, true);  // the triangle under the diagonal
        continue;
      }
      // Inside the lower-left triangle (x >= 2, y <= 30, below the fold y >= x - 2): paper,
      // except its rounded inner corner (radius 2 at 4,28).
      bool inside = x >= 2.0f && y <= 30.0f && y >= x - 2.0f;
      if (inside && x < 4.0f && y > 28.0f) {
        const float dx = 4.0f - x, dy = y - 28.0f;
        inside = dx * dx + dy * dy <= 4.0f;
      }
      if (inside) continue;
      // Above the fold: the ink triangle.
      renderer.drawPixel(x0 + px, y0 + py, true);
    }
  }
}

namespace {
// The chapters around the one that is read, as a dotted line with a big dot where a chapter starts or ends; the one that
// is read is solid. Small dots beyond the outer big ones: the book goes on there.
void chapterLine(const GfxRenderer& r, const int left, const int right, const int centerY,
                 const Theme::BookChapters& chapters) {
  constexpr int SHOWN = 5;
  constexpr int MORE_DOTS = 3;
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  const int small = D(DOT_SMALL);
  const int step = D(7);
  int big = D(DOT_MEDIUM);
  big += (big - small) & 1;  // so that both have the same middle
  const int least = D(22);   // of a chapter, so that a short one still has small dots
  const auto dot = [&](const int x, const int size) {
    r.fillRoundedRect(x - size / 2, centerY - size / 2, size, size, size / 2, Color::Black);
  };

  const int count = static_cast<int>(chapters.sizes.size());
  const int shown = std::min(SHOWN, count);
  const int first = std::clamp(chapters.current - SHOWN / 2, 0, count - shown);
  int from = left + big / 2;
  int to = right - big / 2;
  if (first > 0) {
    for (int i = 0; i < MORE_DOTS; ++i) dot(left + small / 2 + i * step, small);
    from += MORE_DOTS * step;
  }
  if (first + shown < count) {
    for (int i = 0; i < MORE_DOTS; ++i) dot(right - small / 2 - i * step, small);
    to -= MORE_DOTS * step;
  }

  uint64_t total = 0;
  for (int i = 0; i < shown; ++i) total += chapters.sizes[first + i];
  const int spare = std::max(0, to - from - least * shown);
  uint64_t before = 0;
  int x = from;
  dot(x, big);
  for (int i = 0; i < shown; ++i) {
    before += chapters.sizes[first + i];
    const int next = i + 1 == shown ? to
                                    : from + least * (i + 1) +
                                          static_cast<int>(total ? spare * before / total : spare * (i + 1) / shown);
    if (first + i == chapters.current) {
      r.fillRect(x, centerY - small / 2, next - x, small, true);
    } else {
      const int gaps = std::max(1, (next - x) / step);
      for (int k = 1; k < gaps; ++k) {
        const int at = x + (next - x) * k / gaps;
        if (std::min(at - x, next - at) > (big + small) / 2) dot(at, small);
      }
    }
    dot(next, big);
    x = next;
  }
}
}  // namespace

int Theme::menuStatusBar(const GfxRenderer& renderer, const float bookProgress, const std::string& title,
                         const BookChapters& chapters, const bool draw) const {
  const auto sb = SETTINGS.statusBarSpec();
  const FootSpan span = footSpan(renderer);
  const int titleHeight = titleBlock(renderer, span, 0, 0, title, BOLD, /*draw=*/false);
  const int titleGap = titleHeight > 0 ? FOOT_LINE_GAP : 0;
  const int height = PAD + titleHeight + titleGap + ROW + PAD;
  if (!draw) return height;
  footSeparator(renderer, renderer.getScreenHeight() - height);

  // Measured from the glass edge: the board's bottom inset would lift it above the design's 8 px padding.
  const int rowY = renderer.getScreenHeight() - PAD - ROW;
  const int titleY = rowY - titleGap - titleHeight;
  titleBlock(renderer, span, titleY, 0, title, BOLD, /*draw=*/true);

  // The percentage, the line and the chapter. The numbers have the same room on every page, so the line stays in place.
  const int top = textTop(renderer, rowY + ROW / 2);
  const int gap = designToLogical(renderer, 10);
  int left = span.left;
  int right = span.right;
  if (sb.showBookProgressPercent) {
    char percent[8];
    snprintf(percent, sizeof(percent), "%.0f%%", bookProgress);
    left += std::max(drawText(renderer, left, top, percent), textWidth(renderer, "99%")) + gap;
  }
  const std::string count = std::to_string(chapters.sizes.size());
  if (chapters.sizes.size() > 1) {
    const std::string position = std::to_string(chapters.current + 1) + "/" + count;
    const int width = textWidth(renderer, position.c_str());
    drawText(renderer, right - width, top, position.c_str());
    right -= std::max(width, textWidth(renderer, (count + "/" + count).c_str())) + gap;
  }
  if (!chapters.sizes.empty()) chapterLine(renderer, left, right, rowY + ROW / 2, chapters);
  return height;
}

namespace {
// Where a status line message goes on the screen as last drawn: `beside` what is there, or `over` it when the message
// needs more room.
struct StatusSlots {
  Rect beside, over;
  bool usedOver = false;  // stays over until the next draw, so that nothing of a longer message is left behind
} statusSlots;
}  // namespace

void setStatusSlots(const Rect& beside, const Rect& over) { statusSlots = StatusSlots{beside, over, false}; }

Rect Theme::statusLineSlot(const GfxRenderer& renderer) const {
  if (statusSlots.over.width <= 0) {
    // Nothing drawn yet: the top row.
    int t, r, b, l;
    renderer.getOrientedViewableTRBL(&t, &r, &b, &l);
    const int pad = designToLogical(renderer, 16);
    return Rect(l + pad, stripRowTop(renderer), renderer.getScreenWidth() - l - r - 2 * pad,
                designToLogical(renderer, 40));
  }
  const char* message = statusline::text();
  if (message && renderer.getTextWidth(FONT, message) > statusSlots.beside.width) statusSlots.usedOver = true;
  return statusSlots.usedOver ? statusSlots.over : statusSlots.beside;
}

int Theme::statusLineFont() const { return FONT; }

int stripRowTop(const GfxRenderer& r) { return designToLogical(r, 8); }

int stripHeaderHeight(const GfxRenderer& r) { return designToLogical(r, 57); }

namespace {
int stripPlaces() {
  int places = 0;
  for (int i = 0; i < navstrip::COUNT; ++i) places += navstrip::available(static_cast<navstrip::Place>(i));
  return places;
}

// Marks the place that is open: a ring around its icon, like those of the quick settings. While the stopwatch runs its
// time is above the icon instead.
constexpr int STOPWATCH_FONT = UI_CAPTION_FONT_ID;
constexpr int STOPWATCH_TOP = 1;  // design px

int stripIconY(const GfxRenderer& r) { return stripRowTop(r) + designToLogical(r, 20); }

Rect stripIconRect(const GfxRenderer& r, const int middle) {
  const int size = designToLogical(r, 24);
  return Rect(middle - size / 2, stripIconY(r) - size / 2, size, size);
}

void stripIcon(const GfxRenderer& r, const navstrip::Place place, const int middle) {
  const Rect rc = stripIconRect(r, middle);
  drawMaskArt(r, navstrip::icon(place), UI_ICON_SRC, rc.x, rc.y, rc.width, true);
  inputfeedback::circle(r, rc);
}

void placeMark(const GfxRenderer& r, const int middle, const timers::Snapshot& timers) {
  if (timers.stopwatchRuns) {
    char text[16];
    timers::formatSeconds(text, sizeof(text), timers.stopwatch);
    const int width = r.getTextWidth(STOPWATCH_FONT, text, BOLD);
    // Above the first icon there is less room to the left of it than hours take.
    const int x = std::clamp(middle - width / 2, designToLogical(r, 4),
                             r.getScreenWidth() - designToLogical(r, 4) - width);
    r.drawText(STOPWATCH_FONT, x, designToLogical(r, STOPWATCH_TOP), text, true, BOLD);
    return;
  }
  themeRing(r, stripIconRect(r, middle));
}

// What the strip on show has that changes by itself. The render task writes it, both under the render lock.
struct LiveStrip {
  bool drawn = false;  // in the last render
  uint32_t page = 0;   // GfxRenderer::inkResetCount() when it was drawn
  GfxRenderer::Orientation orientation = GfxRenderer::Portrait;
  Rect mark;   // the open place with its ring or the stopwatch; empty when no place is marked
  navstrip::Place place = navstrip::NOWHERE;
  int middle = 0;  // of its icon
  Rect clock;  // the cell of the clock; empty without one
  uint32_t seconds = 0;
  bool stopwatch = false;
  int shown = 0;  // of the clock, clockState()
} live;

// Everything the clock shows, as one number.
int clockState(const timers::Snapshot& timers, clockface::Face& face, bool& known) {
  struct tm t;
  known = autoclock::now(t);
  face.percent = batteryPercent();
  face.charging = charging(face.percent);
  if (known) {
    face.hour = t.tm_hour;
    face.minute = t.tm_min;
    // The next timer, in its last hour.
    if (timers.count > 0 && timers.timer[0].left <= 60 * 60) {
      face.timerEnd = (t.tm_min + (timers.timer[0].left + t.tm_sec) / 60) % 60;
    }
  }
  return ((face.percent * 61 + face.timerEnd + 1) * 1440 + face.hour * 60 + face.minute) * 4 + (known ? 2 : 0) +
         (gpio.isUsbConnected() ? 1 : 0);
}

// The clock, in the row under the last icon: a battery while the time is not known, and on the clock screen.
int stripClock(const GfxRenderer& r, const Rect& cell, const bool clockScreen, const timers::Snapshot& timers) {
  clockface::Face face;
  bool known = false;
  const int state = clockState(timers, face, known);
  const int centerY = cell.y + cell.height / 2;
  if (known && !clockScreen) {
    const int centerX = stripIconX(r, stripPlaces() - 1);
    clockface::draw(r, centerX, centerY, face);
    const int size = designToLogical(r, 24);
    inputfeedback::circle(r, Rect(centerX - size / 2, centerY - size / 2, size, size));
  } else {
    batteryLabel(r, themeBatteryLeft(r) + batteryWidth(r), centerY, clockScreen);
  }
  return state;
}
}  // namespace

void stripBeforeRender() { live.drawn = false; }

void stripAfterRender() {
  if (!live.drawn) live.mark = live.clock = Rect();
}

void stripTick(const GfxRenderer& r) {
  static uint32_t checkedAt = 0;
  const timers::Snapshot timers = timers::snapshot();
  if (!timers.stopwatchRuns && !live.stopwatch && millis() - checkedAt < 1000) return;
  checkedAt = millis();
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock() || live.page != r.inkResetCount() || live.orientation != r.getOrientation()) return;
  // Without the grays of the page the frame would drop them.
  if (!r.hasFrameBuffer() || r.isGrayFrame() || !r.grayLevelsCurrent()) return;
  const auto draw = [&](const Rect& rect, const auto& paint) {
    HalPowerManager::Lock powerLock;
    if (!r.beginGrayFrame()) return;
    themeCell(r, rect);
    paint();
    r.displayPress(rect.x, rect.y, rect.width, rect.height);
    r.powerDownSoon();
    r.endGrayFrame();
  };
  if (live.mark.width > 0 && !statusline::text() &&
      (live.stopwatch != timers.stopwatchRuns || (live.stopwatch && live.seconds != timers.stopwatch))) {
    // The icon stays while only the seconds change; the ring around it comes or goes with the stopwatch.
    const bool whole = live.stopwatch != timers.stopwatchRuns;
    live.stopwatch = timers.stopwatchRuns;
    live.seconds = timers.stopwatch;
    Rect rect = live.mark;
    if (!whole) rect.height = stripIconY(r) - designToLogical(r, 24) / 2;
    draw(rect, [&] {
      if (whole) stripIcon(r, live.place, live.middle);
      placeMark(r, live.middle, timers);
    });
  }
  if (live.clock.width > 0) {
    clockface::Face face;
    bool known = false;
    if (clockState(timers, face, known) == live.shown) return;
    draw(live.clock, [&] { live.shown = stripClock(r, live.clock, navstrip::here() == navstrip::Place::Clock, timers); });
  }
}

int stripIconX(const GfxRenderer& r, const int column) {
  // Upright each place has the same width. On a wide screen the first and the last icon keep the same distance to the
  // edge, and the others spread between them.
  const int first = designToLogical(r, 57) / 2;
  return first + (r.getScreenWidth() - 2 * first) * column / std::max(1, stripPlaces() - 1);
}

int stripColumnX(const GfxRenderer& r, const int column) {
  if (column <= 0) return 0;
  if (column >= stripPlaces()) return r.getScreenWidth();
  return (stripIconX(r, column - 1) + stripIconX(r, column)) / 2;
}

// It ends where the icon above it does.
int themeBatteryLeft(const GfxRenderer& r) {
  return stripIconX(r, stripPlaces() - 1) + designToLogical(r, BOOK_GLYPH_HALF) - batteryWidth(r);
}

Rect stripActionCell(const GfxRenderer& r, const int beforeClock) {
  const int column = stripPlaces() - 1 - beforeClock;
  const int x = stripColumnX(r, column);
  return Rect(x, stripHeaderHeight(r), stripColumnX(r, column + 1) - x, designToLogical(r, ROW_UNDER_STRIP));
}

void stripAction(const GfxRenderer& r, const MaskArt& art, const int beforeClock) {
  const Rect cell = stripActionCell(r, beforeClock);
  const int icon = designToLogical(r, 24);
  drawMaskArt(r, art, UI_ICON_SRC, stripIconX(r, stripPlaces() - 1 - beforeClock) - icon / 2, cell.y + (cell.height - icon) / 2, icon,
              true);
  inputfeedback::circle(r, Rect(stripIconX(r, stripPlaces() - 1 - beforeClock) - icon / 2, cell.y + (cell.height - icon) / 2, icon, icon));
  inputfeedback::target(r, cell);
}

StripRow stripRow(const GfxRenderer& r, const navstrip::Place here, const bool withMessage, const bool battery) {
  using navstrip::Place;
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  StripRow row;
  const int height = stripHeaderHeight(r);
  const timers::Snapshot timers = timers::snapshot();
  live = LiveStrip();  // LiveStrip{} fails: Rect has an explicit constructor
  live.drawn = true;
  live.page = r.inkResetCount();
  live.orientation = r.getOrientation();
  live.stopwatch = timers.stopwatchRuns;
  live.seconds = timers.stopwatch;
  int column = 0;
  for (int i = 0; i < navstrip::COUNT; ++i) {
    const auto place = static_cast<Place>(i);
    if (!navstrip::available(place)) continue;
    const int x = stripColumnX(r, column);
    const int middle = stripIconX(r, column++);
    const Rect cell(x, 0, stripColumnX(r, column) - x, height);
    themeCell(r, cell);
    stripIcon(r, place, middle);
    if (place == here) {
      // Wide enough for hours; the icons beside it are further away.
      const int width = D(72);
      const int left = std::clamp(middle - width / 2, 0, r.getScreenWidth() - width);
      live.mark = Rect(left, 0, width, height);
      live.place = place;
      live.middle = middle;
    }
    row.place[i] = cell;
    inputfeedback::target(r, cell);
  }
  if (live.mark.width > 0) placeMark(r, live.middle, timers);
  if (battery) {
    const int x = stripColumnX(r, stripPlaces() - 1);
    const Rect cell(x, height, r.getScreenWidth() - x, D(ROW_UNDER_STRIP));
    themeCell(r, cell);
    live.shown = stripClock(r, cell, here == Place::Clock, timers);
    row.place[static_cast<int>(Place::Clock)] = cell;
    // With the bolt, which reaches a little into the column before it.
    live.clock = Rect(cell.x - D(6), cell.y, cell.width + D(6), cell.height);
    inputfeedback::target(r, cell);
  }

  const int slotTop = stripRowTop(r);
  // A message covers the first two icons.
  const Rect over(D(4), slotTop, stripColumnX(r, 2) - 2 * D(4), D(40));
  setStatusSlots(over, over);
  const char* const message = withMessage ? statusline::text() : nullptr;
  const Rect slot = message ? GUI.statusLineSlot(r) : Rect();
  if (message) {
    themeCell(r, Rect(0, 0, stripColumnX(r, 2), height));
    statusline::drawText(r, slot, FONT, message, statusline::tone());
    statusline::markDrawn();
  }
  return row;
}

void Theme::drawHeaderStatusRow(const GfxRenderer& renderer, const bool battery) const {
  // A title row under it has room for a status line message (Header.cpp), so the strip stays whole.
  const StripRow row = stripRow(renderer, navstrip::here(), /*withMessage=*/false, battery);
  StripTapTarget::set(row.place, renderer.inkResetCount());
}
