// Kaft status bars, from the Figma "Status Bar" component. Figma pixels are 4/3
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
#include "KaftTheme.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/StatusLine.h"
#include "components/StripTapTarget.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/kaftIcons.h"
#include "components/icons/statusBarIcons.h"
#include "fontIds.h"

namespace {
constexpr int PAD = 11;         // 8 Figma px, around the bar
constexpr int ROW = 24;         // 18
constexpr int ROW_BAR_GAP = 5;  // 4, text row to progress bar
constexpr int ICON_BOX = 24;    // 18, an icon's artboard (its glyph is smaller)
constexpr int ITEM_GAP = 11;    // 8
constexpr int BOLT_GAP = 3;     // 2, bolt to the percentage
constexpr int SLASH_GAP = 3;    // 2, around the "/" of the page count
// Under a text (kaftTitleFoot).
constexpr int FOOT_LINE_GAP = 5;  // 4
constexpr int FOOT_BAR_GAP = 8;   // 6
constexpr int FOOT_BAR = 1;       // thickness, as progressBarHeightPx: 3 Figma px
constexpr int MARK_PX = 2;        // chapter mark: 2 panel px (1 design px)
constexpr int HEADER_PAD = 21;    // 16, from the side edges
// The icon strip above a title row (kaftStripHeaderHeight). A header band starts at HEADER_STATUS_TOP, so its strip is
// what is left of the 57 Figma px below that.
constexpr int HEADER_BAR = 76;
constexpr int HEADER_STRIP = HEADER_BAR - BaseTheme::HEADER_STATUS_TOP;
constexpr int FONT = UI_10_FONT_ID;
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr int SLASH_LEVEL = KaftShade::TERTIARY;  // text/tertiary
constexpr int TRACK_LEVEL = KaftShade::TRACK;     // fill/track
constexpr int FILL_LEVEL = KaftShade::STRONG;     // fill/strong

// Thin, Medium, Thick (progressBarHeightPx 2, 4, 6) are 4, 6, 8 Figma px.
int barThickness(const int barPx) { return ((barPx + 2) * 4 + 1) / 3; }

// A progress bar, `fillW` of its `w` filled.
void progressTrack(const GfxRenderer& r, const int x, const int y, const int w, const int thickness, const int fillW) {
  const int radius = thickness / 2;
#if CROSSPOINT_GRAY_UI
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
#endif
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
int drawIcon(const GfxRenderer& renderer, const MaskArt& art, const int x, const int rowY, const bool ink = true) {
  const InkBox box = inkBox(art);
  const auto scaled = [](const int v) { return (v * ICON_BOX + STATUS_ICON_SRC / 2) / STATUS_ICON_SRC; };
  const int glyphW = scaled(box.right + 1) - scaled(box.left);
  const int iconX = x - scaled(box.left);
  const int iconY = rowY + ROW / 2 - (scaled(box.top) + scaled(box.bottom + 1)) / 2;
  drawMaskArt(renderer, art, STATUS_ICON_SRC, iconX, iconY, ICON_BOX, ink);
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
int drawText(const GfxRenderer& renderer, const int x, const int top, const char* text, const bool ink = true) {
  renderer.drawText(FONT, x, top, text, ink, BOLD);
  return textWidth(renderer, text);
}

// Width of an icon's glyph at its design size (drawIcon's measure, without drawing).
int iconWidth(const MaskArt& art) {
  const InkBox box = inkBox(art);
  const auto scaled = [](const int v) { return (v * ICON_BOX + STATUS_ICON_SRC / 2) / STATUS_ICON_SRC; };
  return scaled(box.right + 1) - scaled(box.left);
}

// How full the battery is: the percentage, after a bolt while it charges.
struct BatteryLabel {
  const MaskArt* icon = nullptr;
  char text[8] = "";
};

BatteryLabel batteryLabel() {
  BatteryLabel label;
  const uint16_t percent = std::min<uint16_t>(powerManager.getBatteryPercentage(), 100);
  if (gpio.isUsbConnected() && percent < 100) label.icon = &icon_bolt;
  snprintf(label.text, sizeof(label.text), "%u%%", static_cast<unsigned>(percent));
  return label;
}

// Draws the label from `x`, centred on `centerY`, or only measures it. Returns its width.
int batteryLabelRow(const GfxRenderer& renderer, const BatteryLabel& label, const int x, const int centerY,
                    const bool draw, const bool ink = true) {
  int width = 0;
  if (label.icon) {
    if (draw) drawIcon(renderer, *label.icon, x, centerY - ROW / 2, ink);
    width = iconWidth(*label.icon);
  }
  if (width > 0) width += BOLT_GAP;
  if (draw) drawText(renderer, x + width, textTop(renderer, centerY), label.text, ink);
  return width + textWidth(renderer, label.text);
}
}  // namespace

int KaftTheme::statusBarReserve(const bool textLane, const int barPx) const {
  if (!textLane && barPx <= 0) return 0;
  // Every thickness reserves the Medium bar, so a new thickness keeps the page
  // area and the book is not laid out again. Thick takes 3 px of the gap above.
  const int bar = barPx > 0 ? barThickness((CrossPointSettings::PROGRESS_BAR_NORMAL + 1) * 2) : 0;
  return PAD + (textLane ? ROW : 0) + (textLane && barPx > 0 ? ROW_BAR_GAP : 0) + bar + PAD;
}

int kaftFootLineHeight() { return PAD + ROW + PAD; }

void kaftFootLine(const GfxRenderer& r, const int lineTop, const char* text, const char* right) {
  int t, insetRight, b, insetLeft;
  r.getOrientedViewableTRBL(&t, &insetRight, &b, &insetLeft);
  const int top = textTop(r, lineTop + PAD + ROW / 2);
  const int x0 = insetLeft + HEADER_PAD;
  const int x1 = r.getScreenWidth() - insetRight - HEADER_PAD;
  if (!right || !*right) {
    const std::string shown = r.truncatedText(FONT, text, x1 - x0, BOLD);
    drawText(r, x0 + (x1 - x0 - textWidth(r, shown.c_str())) / 2, top, shown.c_str());
    return;
  }
  const int rightX = x1 - textWidth(r, right);
  drawText(r, rightX, top, right);
  drawText(r, x0, top, r.truncatedText(FONT, text, rightX - ITEM_GAP - x0, BOLD).c_str());
}

int kaftTitleFootHeight(const KaftTitleFoot& foot) {
  return PAD + ROW + (foot.sub.empty() ? 0 : FOOT_LINE_GAP + ROW) + FOOT_BAR_GAP + barThickness(FOOT_BAR) + PAD;
}

void kaftTitleFoot(const GfxRenderer& r, const int footTop, const KaftTitleFoot& foot) {
  int t, insetRight, b, insetLeft;
  r.getOrientedViewableTRBL(&t, &insetRight, &b, &insetLeft);
  const int x0 = insetLeft + HEADER_PAD;
  const int x1 = r.getScreenWidth() - insetRight - HEADER_PAD;
  const int thickness = barThickness(FOOT_BAR);
  const auto line = [&](const int y, const int left, const std::string& text, const std::string& right,
                        const EpdFontFamily::Style style, const int level) {
    const int top = textTop(r, y + ROW / 2);
    const auto put = [&](const int x, const std::string& s) {
      r.drawText(FONT, x, top, s.c_str(), true, style);
#if CROSSPOINT_GRAY_UI
      if (level >= 0) r.tintGray(x, top, r.getTextWidth(FONT, s.c_str(), style), r.getLineHeight(FONT), level);
#endif
    };
    int end = x1;
    if (!right.empty()) {
      const int x = x1 - r.getTextWidth(FONT, right.c_str(), style);
      put(x, right);
      end = x - ITEM_GAP;
    }
    put(left, r.truncatedText(FONT, text.c_str(), end - left, style));
  };
  int y = footTop + PAD;
  line(y, x0, foot.title, foot.right, BOLD, -1);
  y += ROW;
  if (!foot.sub.empty()) {
    y += FOOT_LINE_GAP;
    line(y, x0 + HEADER_PAD, foot.sub, foot.subRight, EpdFontFamily::REGULAR, KaftShade::SECONDARY);
    y += ROW;
  }
  y += FOOT_BAR_GAP;
  progressTrack(r, x0, y, x1 - x0, thickness, (x1 - x0) * std::clamp(foot.percent, 0, 100) / 100);
}

// Folded page corner (Figma "Bookmark", 32 design px), flush with the top-right
// viewable edge. Normal colours: a 2 px outline (left and bottom edges with a
// rounded bottom-left corner, plus the fold line) and the folded-away triangle
// filled with ink. Inverted colours (Figma 269:61712): only the lower-left
// triangle under the diagonal, filled, with the rounded corner; the output is
// inverted, so it shows light on the dark page.
void kaftBookmarkCorner(const GfxRenderer& renderer) {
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

void KaftTheme::drawStatusBar(GfxRenderer& renderer, const float bookProgress, const int currentPage,
                              const int pageCount, std::string title, const int paddingBottom, const int, const bool,
                              const bool, const bool pageCountEstimated, const StatusBarExtras* extras) const {
  const auto sb = SETTINGS.statusBarSpec();
  const bool clockOn = sb.showsClock() && halClock.isAvailable();
  const bool bar = sb.showsProgressBar();
  const int thickness = bar ? barThickness(sb.progressBarHeightPx) : 0;
  const int corner = BoardConfig::ACTIVE.bottomCornerRadius != 0 ? BoardConfig::ACTIVE.bottomCornerRadius
                                                                 : BoardConfig::ACTIVE.cornerRadius;
  int orientedTop, orientedRight, orientedBottom, orientedLeft;
  renderer.getOrientedViewableTRBL(&orientedTop, &orientedRight, &orientedBottom, &orientedLeft);
  const int x0 = std::max(orientedLeft, corner) + PAD;
  const int x1 = renderer.getScreenWidth() - std::max(orientedRight, corner) - PAD;
  // The reader's bar (no padding) is measured from the glass edge like the nav
  // bar: the board's bottom inset would lift it above the design's 8 px
  // padding. Callers that place it themselves (XTC top bar, settings preview)
  // count from the inset.
  const int bottom = renderer.getScreenHeight() - paddingBottom - (paddingBottom > 0 ? orientedBottom : 0);

  const int barY = bottom - PAD - thickness;
  // statusBarOffsetY lowers the text row toward the edge; the reader takes the
  // same amount off the reserve (EpubReaderActivity).
  const int offsetY = sb.textLaneVisible(true) ? std::min<int>(BoardConfig::ACTIVE.statusBarOffsetY, PAD) : 0;
  const int rowY = (bar ? barY - ROW_BAR_GAP : bottom - PAD) - ROW + offsetY;
  const int top = textTop(renderer, rowY + ROW / 2);

  const auto drawProgress = [&]() {
    if (!bar) return;
    size_t progress;
    if (sb.progressBarMode == CrossPointSettings::STATUS_BAR_PROGRESS_BAR::BOOK_PROGRESS) {
      progress = static_cast<size_t>(bookProgress);
    } else {
      progress = (pageCount > 0) ? (static_cast<float>(currentPage) / pageCount) * 100 : 0;
    }
    const int barW = x1 - x0;
    const int fillW = barW * static_cast<int>(std::min<size_t>(progress, 100)) / 100;
    progressTrack(renderer, x0, barY, barW, thickness, fillW);
    if (sb.progressBarMode == CrossPointSettings::STATUS_BAR_PROGRESS_BAR::BOOK_PROGRESS && extras &&
        extras->chapterMarks) {
      // No segment narrower than the bar is thick: a short first or last
      // chapter would otherwise cut into the round ends, and close marks into
      // slivers. Marks are drawn in physical pixels so every one is as wide.
      int px = x0, py = barY, pw = barW, ph = thickness;
      renderer.physicalRect(px, py, pw, ph);
      const int minSegment = ph;
      const GfxRenderer::PhysicalScope physical(renderer);
      int lastEdge = px;
      for (const uint16_t mark : *extras->chapterMarks) {
        const int gapX = px + pw * mark / 1000 - MARK_PX / 2;
        if (gapX - lastEdge < minSegment || px + pw - (gapX + MARK_PX) < minSegment) continue;
        renderer.fillRect(gapX, py, MARK_PX, ph, false);
        lastEdge = gapX + MARK_PX;
      }
    }
  };

  // Left: battery, clock. Items that are off leave no gap.
  int left = x0;
  if (sb.showBattery && (!extras || extras->battery)) {
    left += batteryLabelRow(renderer, batteryLabel(), left, rowY + ROW / 2, /*draw=*/true);
    left += ITEM_GAP;
  }
  char clock[9];
  const bool clockLeft = clockOn && sb.clockMode == CrossPointSettings::STATUS_BAR_CLOCK_LEFT &&
                         halClock.formatTime(clock, sizeof(clock), sb.clock12h);
  if (clockLeft) left += drawText(renderer, left, top, clock) + ITEM_GAP;

  // Right: clock, book percentage, page count, laid out right to left.
  const bool showPages = sb.showChapterPageCount;
  const bool bookPages = sb.bookPageNumbers && extras && extras->bookPageCount > 0;
  // Book estimate not ready yet: show "…/…" rather than hiding the slot.
  const bool bookPending = sb.bookPageNumbers && extras && extras->bookPageCount <= 0;
  int right = x1;
  if (showPages) {
    char cur[16];
    char total[12];
    if (bookPending) {
      strcpy(cur, "\u2026");
      strcpy(total, "\u2026");
    } else {
      const int shownPage = bookPages ? extras->bookPage : currentPage;
      const int shownCount = bookPages ? extras->bookPageCount : pageCount;
      snprintf(cur, sizeof(cur), "%s%d", (pageCountEstimated || bookPages) ? "~" : "", shownPage);
      snprintf(total, sizeof(total), "%d", shownCount);
    }
    const int totalW = textWidth(renderer, total);
    const int slashW = textWidth(renderer, "/");
    const int curW = textWidth(renderer, cur);
    drawText(renderer, right - totalW, top, total);
    const int slashX = right - totalW - SLASH_GAP - slashW;
    drawText(renderer, slashX, top, "/");
#if CROSSPOINT_GRAY_UI
    renderer.tintGray(slashX, rowY, slashW, ROW, SLASH_LEVEL);
#endif
    drawText(renderer, slashX - SLASH_GAP - curW, top, cur);
    right = slashX - SLASH_GAP - curW - ITEM_GAP;
  }
  if (sb.showBookProgressPercent) {
    char text[8];
    snprintf(text, sizeof(text), "%.0f%%", bookProgress);
    const int w = textWidth(renderer, text);
    drawText(renderer, right - w, top, text);
    right -= w + ITEM_GAP;
  }
  if (clockOn && sb.clockMode == CrossPointSettings::STATUS_BAR_CLOCK_RIGHT &&
      halClock.formatTime(clock, sizeof(clock), sb.clock12h)) {
    const int w = textWidth(renderer, clock);
    drawText(renderer, right - w, top, clock);
    right -= w + ITEM_GAP;
  }

  // Title: against an empty side; centred on the bar when both sides match.
  const int titleWidth = right - left;
  if (!title.empty() && titleWidth > ITEM_GAP) {
    const std::string shown = renderer.truncatedText(FONT, title.c_str(), titleWidth, BOLD);
    const int w = textWidth(renderer, shown.c_str());
    const bool leftItems = left > x0;
    const bool rightItems = right < x1;
    int x = left;
    if (leftItems == rightItems) {
      x = std::max(left, std::min((x0 + x1 - w) / 2, right - w));
    } else if (leftItems) {
      x = right - w;
    }
    if (w <= titleWidth) drawText(renderer, x, top, shown.c_str());  // even "…" may not fit
  }

  drawProgress();
}

int KaftTheme::headerStatusRowStrip() const { return HEADER_STRIP; }

// Kaft has no bottom tab bar: the Library is the home screen and the
// header back arrow reaches it from Settings, Transfer and Files.
int KaftTheme::navBarHeight(const GfxRenderer&) const { return 0; }

namespace {
// Where a status line message goes on the screen as last drawn: `beside` what is there, or `over` it when the message
// needs more room.
struct StatusSlots {
  Rect beside, over;
  bool usedOver = false;  // stays over until the next draw, so that nothing of a longer message is left behind
} statusSlots;
}  // namespace

void kaftSetStatusSlots(const Rect& beside, const Rect& over) { statusSlots = StatusSlots{beside, over, false}; }

Rect KaftTheme::statusLineSlot(const GfxRenderer& renderer) const {
  if (statusSlots.over.width <= 0) {
    // Nothing drawn yet: the top row.
    int t, r, b, l;
    renderer.getOrientedViewableTRBL(&t, &r, &b, &l);
    const int pad = designToLogical(renderer, 16);
    return Rect(l + pad, kaftStripRowTop(renderer), renderer.getScreenWidth() - l - r - 2 * pad,
                designToLogical(renderer, 40));
  }
  const char* message = statusline::text();
  if (message && renderer.getTextWidth(FONT, message) > statusSlots.beside.width) statusSlots.usedOver = true;
  return statusSlots.usedOver ? statusSlots.over : statusSlots.beside;
}

int KaftTheme::statusLineFont() const { return FONT; }

namespace {
bool headerClock(char* text, const size_t size) {
  return SETTINGS.clockShowInHeader && halClock.isAvailable() &&
         halClock.formatTime(text, size, SETTINGS.clockFormat == 1);
}
}  // namespace

int kaftStripRowTop(const GfxRenderer& r) { return BoardConfig::ACTIVE.headerOffsetY + designToLogical(r, 8); }

int kaftStripHeaderHeight(const GfxRenderer& r) { return BoardConfig::ACTIVE.headerOffsetY + designToLogical(r, 57); }

namespace {
int stripPlaces() {
  int places = 0;
  for (int i = 0; i < navstrip::COUNT; ++i) places += navstrip::available(static_cast<navstrip::Place>(i));
  return places;
}
}  // namespace

int kaftColumns(const GfxRenderer& r) { return r.getScreenWidth() > r.getScreenHeight() ? 12 : 1 + stripPlaces(); }

int kaftColumnX(const GfxRenderer& r, const int column) { return r.getScreenWidth() * column / kaftColumns(r); }

KaftStripRow kaftStripRow(const GfxRenderer& r, const navstrip::Place here, const bool withMessage) {
  using navstrip::Place;
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  KaftStripRow row;
  const int height = kaftStripHeaderHeight(r);
  const int centerY = kaftStripRowTop(r) + D(20);
  const int icon = D(24);
  const int gap = D(8);
  // Tools shares its cell with the battery.
  const BatteryLabel battery = batteryLabel();
  const int firstPlace = kaftColumns(r) - (stripPlaces() - 1);  // the others are at the right
  const int first = kaftColumnX(r, 2);
  const int free = kaftColumnX(r, firstPlace) - first;

  const bool onTools = here == Place::Settings;
  const Rect tools(0, 0, first, height);
  row.place[static_cast<int>(Place::Settings)] = tools;
  if (free > 0) {
    kaftCell(r, Rect(first, 0, free, height), false);
    row.freeLeft = first + gap;
    row.freeRight = first + free - gap;
  }
  int column = firstPlace;
  for (int i = 0; i < navstrip::COUNT; ++i) {
    const auto place = static_cast<Place>(i);
    if (place == Place::Settings || !navstrip::available(place)) continue;
    const int x = kaftColumnX(r, column++);
    const Rect cell(x, 0, kaftColumnX(r, column) - x, height);
    kaftCell(r, cell, place == here);
    drawMaskArt(r, navstrip::icon(place), KAFT_ICON_SRC, cell.x + (cell.width - icon) / 2, centerY - icon / 2, icon,
                true);
    row.place[i] = cell;
    inputfeedback::target(r, cell);
  }

  const int slotTop = kaftStripRowTop(r);
  const Rect over(D(4), slotTop, first + free - 2 * D(4), D(40));
  kaftSetStatusSlots(free > 0 ? Rect(row.freeLeft, slotTop, row.freeRight - row.freeLeft, D(40)) : over, over);
  const char* const message = withMessage ? statusline::text() : nullptr;
  const Rect slot = message ? GUI.statusLineSlot(r) : Rect();
  const bool coversTools = message && slot.x == over.x;
  kaftCell(r, tools, onTools && !coversTools);
  if (!coversTools) {
    const int label = batteryLabelRow(r, battery, 0, 0, /*draw=*/false) + D(4);
    const int x = (first - label - icon) / 2;
    batteryLabelRow(r, battery, x, centerY, /*draw=*/true);
    drawMaskArt(r, navstrip::icon(Place::Settings), KAFT_ICON_SRC, x + label, centerY - icon / 2, icon, true);
  }
  inputfeedback::target(r, tools);
  if (message) {
    statusline::drawText(r, slot, FONT, message, statusline::tone());
    statusline::markDrawn();
    row.freeRight = row.freeLeft;
    return row;
  }
  if (SETTINGS.screenInverted && row.freeLeft + iconWidth(icon_cc_moon) + gap <= row.freeRight) {
    row.freeLeft += drawIcon(r, icon_cc_moon, row.freeLeft, centerY - ROW / 2) + gap;
  }
  char clock[10];
  if (headerClock(clock, sizeof(clock))) {
    const int w = textWidth(r, clock);
    if (row.freeRight - row.freeLeft >= w + gap) {
      drawText(r, row.freeLeft, textTop(r, centerY), clock);
      row.freeLeft += w + gap;
    }
  }
  return row;
}

void KaftTheme::drawHeaderStatusRow(const GfxRenderer& renderer, const freeink::ui::Rect&) const {
  // A title row under it has room for a status line message (KaftHeader.cpp), so the strip stays whole.
  const KaftStripRow row = kaftStripRow(renderer, navstrip::here(), /*withMessage=*/false);
  StripTapTarget::set(row.place, renderer.inkResetCount());
}
