// Status bars, from the Figma "Status Bar" component. Figma pixels are 4/3
// logical pixels (1 Figma px = 2 panel px at the 1.5 UI scale).
#include <BoardConfig.h>
#include <FreeInkUICore.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "CrossPointSettings.h"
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

namespace {
constexpr int PAD = 11;         // 8 Figma px, around the bar
constexpr int ROW = 24;         // 18
constexpr int ROW_BAR_GAP = 8;  // 6, text row to progress bar
constexpr int ICON_BOX = 24;    // 18, an icon's artboard (its glyph is smaller)
constexpr int ITEM_GAP = 11;    // 8
constexpr int BATTERY_WIDTH = 14;  // design px, as the gap to the percentage
constexpr int BATTERY_GAP = 4;
constexpr int BOLT_GAP = 3;     // 2, bolt to the percentage
constexpr int SLASH_GAP = 3;    // 2, around the "/" of the page count
// Under a text (themeTitleFoot) and in the foot of a menu.
constexpr int FOOT_LINE_GAP = 5;  // 4
constexpr int INFO_ITEM_GAP = 24;  // 18, between the items of a menu's info line
constexpr int INFO_GAP = 8;       // 6, a menu's info line to the title below it
constexpr int PAGE_BAR = 1;       // the bar under a page: thickness, as progressBarHeightPx: 3 Figma px
// A title that is too long for one line goes on below it. No title needs this many lines; it keeps a broken one from
// filling the screen.
constexpr int TITLE_LINES = 8;
constexpr int MARK_PX = 2;        // chapter mark: 2 panel px (1 design px)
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

// Thin, Medium, Thick (progressBarHeightPx 2, 4, 6) are 4, 6, 8 Figma px.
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

// How full the battery is, from `x` and centred on `centerY`: an upright battery filled that far, or a bolt while it
// charges, and the percentage. Returns the width; without `draw` it only measures.
int batteryLabel(const GfxRenderer& r, const int x, const int centerY, const bool draw) {
  const int percent = std::min<int>(powerManager.getBatteryPercentage(), 100);
  char text[8];
  snprintf(text, sizeof(text), "%d%%", percent);
  int width;
  if (gpio.isUsbConnected() && percent < 100) {
    if (draw) drawIcon(r, icon_bolt, x, centerY - ROW / 2);
    width = iconWidth(icon_bolt) + BOLT_GAP;
  } else {
    const auto D = [&r](const int px) { return designToLogical(r, px); };
    const int w = D(BATTERY_WIDTH);
    const int h = D(22);
    const int cap = D(3);
    if (draw) {
      const int line = std::max(1, D(3) / 2);
      const int y = centerY - (h + cap) / 2 + cap;
      const int empty = (h - 2 * line) * (100 - percent) / 100;
      r.fillRect(x + (w - D(6)) / 2, y - cap, D(6), cap, true);
      r.fillRoundedRect(x, y, w, h, D(3), Color::Black);
      if (empty > 0) {
        const int radius = std::min(D(2), empty / 2);
        r.fillRoundedRect(x + line, y + line, w - 2 * line, empty, radius, true, true, false, false, Color::White);
      }
    }
    width = w + D(BATTERY_GAP);
  }
  if (draw) drawText(r, x + width, textTop(r, centerY), text);
  return width + textWidth(r, text);
}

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

// The title at the foot of a page, beside the page number. The page is laid out above it before its number is known, so
// the room for the number is always the same.
int pageTitle(const GfxRenderer& r, const int top, const std::string& title, const bool draw) {
  FootSpan span = footSpan(r);
  span.right -= textWidth(r, "000/000") + 2 * SLASH_GAP + ITEM_GAP;
  return titleBlock(r, span, top, 0, title, BOLD, draw);
}
}  // namespace

int Theme::statusBarReserve(const bool textLane, const int barPx) const {
  if (!textLane && barPx <= 0) return 0;
  // Every thickness reserves the Medium bar, so a new thickness keeps the page
  // area and the book is not laid out again. Thick takes 3 px of the gap above.
  const int bar = barPx > 0 ? barThickness((CrossPointSettings::PROGRESS_BAR_NORMAL + 1) * 2) : 0;
  return PAD + (textLane ? ROW : 0) + (textLane && barPx > 0 ? ROW_BAR_GAP : 0) + bar + PAD;
}

int themeBatteryWidth(const GfxRenderer& r) {
  return designToLogical(r, BATTERY_WIDTH) + designToLogical(r, BATTERY_GAP) + textWidth(r, "100%");
}

void themeBattery(const GfxRenderer& r, const int top) {
  const int right = r.getScreenWidth() - designToLogical(r, 16);
  batteryLabel(r, right - batteryLabel(r, 0, 0, /*draw=*/false), top + designToLogical(r, 48) / 2, /*draw=*/true);
}

int footLineHeight() { return PAD + ROW + PAD; }

int menuFootHeight(const GfxRenderer& r, const std::string& title) {
  const int height = titleBlock(r, footSpan(r), 0, 0, title, BOLD, /*draw=*/false);
  return height > 0 ? PAD + height + PAD : 0;
}

void menuFoot(const GfxRenderer& r, const int footTop, const std::string& title) {
  titleBlock(r, footSpan(r), footTop + PAD, 0, title, BOLD, /*draw=*/true);
}

int titleFootHeight(const GfxRenderer& r, const TitleFoot& foot) {
  if (foot.inMenu) {
    return GUI.statusBarReserve(/*textLane=*/true, SETTINGS.statusBarSpec().progressBarHeightPx) +
           menuTitle(r, 0, foot.title, /*draw=*/false) + menuSection(r, 0, foot.sub, /*draw=*/false);
  }
  return PAD + std::max(ROW, pageTitle(r, 0, foot.title, /*draw=*/false)) + ROW_BAR_GAP + barThickness(PAGE_BAR) + PAD;
}

void themeTitleFoot(const GfxRenderer& r, const int footTop, const TitleFoot& foot) {
  const FootSpan span = footSpan(r);
  const int thickness = barThickness(foot.inMenu ? SETTINGS.statusBarSpec().progressBarHeightPx : PAGE_BAR);
  // The bar has its place from the bottom, as in the book's menu, so its thickness moves only what is above it.
  const int barY = footTop + titleFootHeight(r, foot) - PAD - thickness;
  if (foot.inMenu) {
    const int titleHeight = menuTitle(r, 0, foot.title, /*draw=*/false);
    const int sectionHeight = menuSection(r, 0, foot.sub, /*draw=*/false);
    const int y = barY - ROW_BAR_GAP - sectionHeight - titleHeight - ROW;
    int right = span.right;
    if (!foot.right.empty()) right = positionLabel(r, right, y, foot.right) - INFO_ITEM_GAP;
    if (foot.percentText && foot.percent >= 0) {
      const std::string percent = std::to_string(foot.percent) + "%";
      drawText(r, right - textWidth(r, percent.c_str()), textTop(r, y + ROW / 2), percent.c_str());
    }
    menuTitle(r, y + ROW, foot.title, /*draw=*/true);
    menuSection(r, y + ROW + titleHeight, foot.sub, /*draw=*/true);
  } else {
    if (!foot.right.empty()) positionLabel(r, span.right, footTop + PAD, foot.right);
    pageTitle(r, footTop + PAD, foot.title, /*draw=*/true);
  }
  if (!foot.bar) return;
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

int Theme::menuStatusBar(const GfxRenderer& renderer, const float bookProgress, const int currentPage,
                         const int pageCount, const std::string& title, const bool pageCountEstimated,
                         const StatusBarExtras& extras, const bool draw) const {
  const auto sb = SETTINGS.statusBarSpec();
  const bool clockOn = sb.showsClock() && halClock.isAvailable();
  const int thickness = barThickness(sb.progressBarHeightPx);
  const auto [x0, x1] = footSpan(renderer);
  // Measured from the glass edge: the board's bottom inset would lift it above the design's 8 px padding.
  const int barY = renderer.getScreenHeight() - PAD - thickness;

  const auto drawProgress = [&]() {
    size_t progress;
    if (sb.progressBarMode == CrossPointSettings::STATUS_BAR_PROGRESS_BAR::BOOK_PROGRESS) {
      progress = static_cast<size_t>(bookProgress);
    } else {
      progress = (pageCount > 0) ? (static_cast<float>(currentPage) / pageCount) * 100 : 0;
    }
    const int barW = x1 - x0;
    const int fillW = barW * static_cast<int>(std::min<size_t>(progress, 100)) / 100;
    progressTrack(renderer, x0, barY, barW, thickness, fillW);
    if (sb.progressBarMode == CrossPointSettings::STATUS_BAR_PROGRESS_BAR::BOOK_PROGRESS && extras.chapterMarks) {
      // No segment narrower than the bar is thick: a short first or last
      // chapter would otherwise cut into the round ends, and close marks into
      // slivers. Marks are drawn in physical pixels so every one is as wide.
      int px = x0, py = barY, pw = barW, ph = thickness;
      renderer.physicalRect(px, py, pw, ph);
      const int minSegment = ph;
      const GfxRenderer::PhysicalScope physical(renderer);
      int lastEdge = px;
      for (const uint16_t mark : *extras.chapterMarks) {
        const int gapX = px + pw * mark / 1000 - MARK_PX / 2;
        if (gapX - lastEdge < minSegment || px + pw - (gapX + MARK_PX) < minSegment) continue;
        renderer.fillRect(gapX, py, MARK_PX, ph, false);
        lastEdge = gapX + MARK_PX;
      }
    }
  };

  const int titleHeight = menuTitle(renderer, 0, title, /*draw=*/false);
  const int height = statusBarReserve(/*textLane=*/true, sb.progressBarHeightPx) + titleHeight;
  if (!draw) return height;

  // The info line: the clock at the left, or the clock, book percentage and page count at the right, laid out
  // right to left. Items that are off leave no gap.
  const int rowY = barY - ROW_BAR_GAP - titleHeight - ROW;
  const int top = textTop(renderer, rowY + ROW / 2);
  const auto text = [&](const int x, const char* s) { drawText(renderer, x, top, s); };
  char clock[9];
  const bool showClock = clockOn && halClock.formatTime(clock, sizeof(clock), sb.clock12h);
  if (showClock && sb.clockMode == CrossPointSettings::STATUS_BAR_CLOCK_LEFT) text(x0, clock);

  int right = x1;
  if (sb.showChapterPageCount) {
    const bool bookPages = sb.bookPageNumbers && extras.bookPageCount > 0;
    char cur[16];
    char total[12];
    if (sb.bookPageNumbers && !bookPages) {
      // Book estimate not ready yet: show "…/…" rather than hiding the slot.
      strcpy(cur, "\u2026");
      strcpy(total, "\u2026");
    } else {
      const int shownPage = bookPages ? extras.bookPage : currentPage;
      const int shownCount = bookPages ? extras.bookPageCount : pageCount;
      snprintf(cur, sizeof(cur), "%s%d", (pageCountEstimated || bookPages) ? "~" : "", shownPage);
      snprintf(total, sizeof(total), "%d", shownCount);
    }
    right = positionLabel(renderer, x1, rowY, std::string(cur) + "/" + total) - INFO_ITEM_GAP;
  }
  if (sb.showBookProgressPercent) {
    char percent[8];
    snprintf(percent, sizeof(percent), "%.0f%%", bookProgress);
    const int x = right - textWidth(renderer, percent);
    text(x, percent);
    right = x - INFO_ITEM_GAP;
  }
  if (showClock && sb.clockMode == CrossPointSettings::STATUS_BAR_CLOCK_RIGHT) {
    text(right - textWidth(renderer, clock), clock);
  }

  menuTitle(renderer, rowY + ROW, title, /*draw=*/true);
  drawProgress();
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

// Marks the place that is open: a triangle from the top edge of the screen that points down at its icon. A line under
// the icon looked like one more switch above those of the quick settings.
void placePointer(const GfxRenderer& r, const int middle) {
  const int size = designToLogical(r, 10);
  for (int y = 0; y < size; ++y) r.fillRect(middle - (size - y), y, 2 * (size - y), 1, true);
}
}  // namespace

StripRow stripRow(const GfxRenderer& r, const navstrip::Place here, const bool withMessage) {
  using navstrip::Place;
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  StripRow row;
  const int height = stripHeaderHeight(r);
  const int centerY = stripRowTop(r) + D(20);
  const int icon = D(24);
  // Upright each place has the same width. On a wide screen the first and the last icon keep the same distance to the
  // edge, and the others spread between them.
  const int places = stripPlaces();
  const int width = r.getScreenWidth();
  const int first = D(57) / 2;
  const auto iconX = [&](const int column) { return first + (width - 2 * first) * column / std::max(1, places - 1); };
  const auto columnX = [&](const int column) {
    return column <= 0 ? 0 : column >= places ? width : (iconX(column - 1) + iconX(column)) / 2;
  };
  int column = 0;
  for (int i = 0; i < navstrip::COUNT; ++i) {
    const auto place = static_cast<Place>(i);
    if (!navstrip::available(place)) continue;
    const int x = columnX(column);
    const int middle = iconX(column++);
    const Rect cell(x, 0, columnX(column) - x, height);
    themeCell(r, cell);
    drawMaskArt(r, navstrip::icon(place), UI_ICON_SRC, middle - icon / 2, centerY - icon / 2, icon,
                true);
    if (place == here) placePointer(r, middle);
    row.place[i] = cell;
    inputfeedback::target(r, cell);
  }

  const int slotTop = stripRowTop(r);
  // A message covers the first two icons.
  const Rect over(D(4), slotTop, columnX(2) - 2 * D(4), D(40));
  setStatusSlots(over, over);
  const char* const message = withMessage ? statusline::text() : nullptr;
  const Rect slot = message ? GUI.statusLineSlot(r) : Rect();
  if (message) {
    themeCell(r, Rect(0, 0, columnX(2), height));
    statusline::drawText(r, slot, FONT, message, statusline::tone());
    statusline::markDrawn();
  }
  return row;
}

void Theme::drawHeaderStatusRow(const GfxRenderer& renderer) const {
  // A title row under it has room for a status line message (Header.cpp), so the strip stays whole.
  const StripRow row = stripRow(renderer, navstrip::here(), /*withMessage=*/false);
  StripTapTarget::set(row.place, renderer.inkResetCount());
}
