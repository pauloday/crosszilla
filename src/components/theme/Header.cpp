// Screen header, from the Figma "Header" component: the status bar, then
// a 52 design px title row (16 left, 8 right, 12 below, 40 of content) and a
// 1 design px divider. Sizes are design px (designToLogical).
#include <BoardConfig.h>
#include <FreeInkUIGfxRenderer.h>
#include <FreeInkUIIcon.h>
#include <GfxRenderer.h>
#include <HalGPIO.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <string>

#include "UiFontIds.h"
#include "components/HeaderBackTapTarget.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/StatusLine.h"
#include "components/StripTapTarget.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"

namespace {
// Title and path: the largest bold UI face (the design's 22 px is not built in).
constexpr int TITLE_FONT = UI_12_FONT_ID;
constexpr int PILL_FONT = UI_10_FONT_ID;  // Medium 14 as bold, like the status bar
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr int VALUE_LEVEL = Shade::SECONDARY;  // text/secondary
int D(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

constexpr int CONTENT = 40;  // design px
constexpr int CHEVRON = 24;
constexpr int SEGMENT_GAP = 8;  // name to the next chevron
constexpr int CHEVRON_GAP = 4;  // chevron to its name

struct Band {
  int x0, x1;  // text edges
  int top;     // top of the 40 px content
  int height;
  int textTop(const GfxRenderer& r, const int fontId) const {
    return top + D(r, 6) + (D(r, 28) - r.getLineHeight(fontId)) / 2;
  }
};

// Status row, divider and the geometry of the title row inside `rect`.
// `belowDesign` design px of extra content (the filter row) sit between the
// title row and the bottom padding. `withDivider` false leaves the line out (the
// Library home); the row keeps its place.
Band drawBand(const GfxRenderer& r, const Rect& rect, const int belowDesign, const bool withDivider,
              const int padDesign, const bool battery = false) {
  int t, right, b, left;
  r.getOrientedViewableTRBL(&t, &right, &b, &left);
  GUI.drawHeaderStatusRow(r, battery);

  const int bottom = rect.y + rect.height;
  const int divider = D(r, 1);
  if (withDivider) themeDottedHLine(r, rect.x, bottom - divider, rect.width, divider);
  const int height = D(r, CONTENT);
  return Band{rect.x + left + D(r, 16), rect.x + rect.width - right - D(r, 8),
              bottom - divider - D(r, padDesign) - D(r, belowDesign) - height, height};
}

void drawFit(const GfxRenderer& r, const int x, const int y, const char* text, const int maxW) {
  if (maxW <= 0) return;
  if (r.getTextWidth(TITLE_FONT, text, BOLD) <= maxW) {
    r.drawText(TITLE_FONT, x, y, text, true, BOLD);
  } else {
    r.drawText(TITLE_FONT, x, y, r.truncatedText(TITLE_FONT, text, maxW, BOLD).c_str(), true, BOLD);
  }
}

}  // namespace

namespace {
// A 40 px box at the edge with the 24 px chevron-left, whose narrow arrow starts at the 16 px padding; the
// title text starts 12 px after the box. Returns where the text starts, and
// records the tap rect. Without touch there is no box and the text keeps band.x0.
int drawBackBox(const GfxRenderer& renderer, const Band& band, const bool backButton) {
  if (backButton && gpio.hasTouch()) {
    const int box = D(renderer, CONTENT);
    const int boxX = band.x0 - D(renderer, 16);
    const int icon = D(renderer, 24);
    drawMaskArt(renderer, icon_k_chevron_left, UI_ICON_SRC, boxX + (box - icon) / 2, band.top + (band.height - icon) / 2, icon,
                true);
    HeaderBackTapTarget::set(boxX, band.top, box, box);
    inputfeedback::target(renderer, Rect(boxX, band.top, box, box));
    return boxX + box + D(renderer, 12);
  }
  HeaderBackTapTarget::clear();
  return band.x0;
}

// Back arrow (touch boards), title and optional subtitle on the title row.
// `reserveRight` keeps room for the actions.
void drawTitleRow(const GfxRenderer& renderer, const Band& band, const char* title, const char* subtitle,
                  const bool backButton, const int reserveRight) {
  const int textX = drawBackBox(renderer, band, backButton);

  int textRight = band.x1 - reserveRight;
  if (subtitle && subtitle[0]) {
    const int w = renderer.getTextWidth(SMALL_FONT_ID, subtitle);
    renderer.drawText(SMALL_FONT_ID, band.x1 - D(renderer, 8) - w, band.top + (band.height - renderer.getLineHeight(SMALL_FONT_ID)) / 2,
                      subtitle);
    textRight -= D(renderer, 8) + w + D(renderer, 12);
  }

  // A status line message goes to the right of the title, or in its place where it needs the room.
  const int titleRight = textX + renderer.getTextWidth(TITLE_FONT, title, BOLD) + D(renderer, 12);
  const Rect beside(titleRight, band.top, std::max(0, textRight - titleRight), band.height);
  const Rect over(textX, band.top, std::max(0, textRight - textX), band.height);
  setStatusSlots(beside, over);
  if (statusline::text()) {
    const Rect slot = GUI.statusLineSlot(renderer);
    statusline::drawText(renderer, slot, GUI.statusLineFont(), statusline::text(), statusline::tone());
    statusline::markDrawn();
    if (slot.x == over.x) return;
  }
  drawFit(renderer, textX, band.textTop(renderer, TITLE_FONT), title, textRight - textX);
}
}  // namespace

void Theme::drawHeader(const GfxRenderer& renderer, Rect rect, const char* title, const char* subtitle,
                       const bool backButton, const bool battery) const {
  const Band band = drawBand(renderer, rect, 0, true, 4, battery);
  drawTitleRow(renderer, band, title, subtitle, backButton,
               battery ? band.x1 - themeBatteryLeft(renderer) + D(renderer, 24) : 0);
}

// The reader sub-header's value style (16 SemiBold, secondary gray), ending 16
// design px from the edge like the row values below it.
void Theme::drawValueHeader(const GfxRenderer& r, Rect rect, const char* title, const char* value) const {
  const Band band = drawBand(r, rect, 0, true, 4);
  const int w = r.getTextWidth(UI_HEADING_FONT_ID, value, BOLD);
  const int h = r.getLineHeight(UI_HEADING_FONT_ID);
  const int x = band.x1 - D(r, 8) - w;
  const int y = band.top + (band.height - h) / 2;
  r.drawText(UI_HEADING_FONT_ID, x, y, value, true, BOLD);
  if (r.isGrayFrame()) r.tintGray(x, y, w, h, VALUE_LEVEL);
  drawTitleRow(r, band, title, nullptr, true, band.x1 - x + D(r, 8));
}

namespace {
// One row of a grid that fills `band` from edge to edge, a cell for each label, the selected one
// underlined, a ring in the one with the button cursor.
void drawSegments(const GfxRenderer& r, const Rect& band, const Theme::SegmentedHeaderSpec& spec,
                  Theme::SegmentedHeaderLayout& layout) {
  const int count = std::min(spec.count, Theme::SEGMENTED_HEADER_MAX);
  if (count <= 0) return;
  const int ring = D(r, 3);
  layout.count = count;
  // Equal cells, unless a label would be cut and there is room elsewhere: then each gets its label's width and an
  // equal part of what is left.
  int need[Theme::SEGMENTED_HEADER_MAX];
  int spare = band.width;
  bool cut = false;
  for (int i = 0; i < count; ++i) {
    need[i] = r.getTextWidth(PILL_FONT, spec.labels[i], BOLD) + 2 * D(r, 8);
    spare -= need[i];
    cut |= need[i] > band.width / count;
  }
  const bool byLabel = cut && spare >= 0;
  int before = 0;  // the labels' widths up to this cell
  for (int i = 0; i < count; ++i) {
    const int sx = band.x + (byLabel ? before + spare * i / count : band.width * i / count);
    before += need[i];
    const int ex = band.x + (byLabel ? before + spare * (i + 1) / count : band.width * (i + 1) / count);
    const Rect rc(sx, band.y, ex - sx, band.height);
    layout.segment[i] = rc;
    themeCell(r, rc);
    const int textW = rc.width - 2 * D(r, 8);
    const auto lines = r.wrappedText(PILL_FONT, spec.labels[i], textW, 2, BOLD);
    const int lineH = r.getLineHeight(PILL_FONT);
    const int textH = lineH * static_cast<int>(lines.size());
    const int startY = rc.y + (rc.height - textH) / 2;
    int widest = 0;
    for (size_t j = 0; j < lines.size(); ++j) {
      const int lineW = r.getTextWidth(PILL_FONT, lines[j].c_str(), BOLD);
      r.drawText(PILL_FONT, rc.x + (rc.width - lineW) / 2, startY + static_cast<int>(j) * lineH, lines[j].c_str(), true,
                 BOLD);
      widest = std::max(widest, lineW);
    }
    if (i == spec.selected) themeUnderline(r, rc, widest);
    inputfeedback::target(r, rc);
    if (i == spec.focused) {
      r.drawRoundedRect(rc.x + ring, rc.y + ring, rc.width - 2 * ring, rc.height - 2 * ring, 2, D(r, 8), true);
    }
  }
}
}  // namespace

// Book details (Figma 456:70050): a segmented control under the title row.
namespace {
constexpr int CONTROL_BELOW = 12 + 40;  // title row to the control's bottom edge: the gap and the control
constexpr int CONTROL_CELLS = 49;       // the grid at the header's bottom edge
constexpr int CONTROL_EXTRA = 56;       // Figma: 105 px header less the 49 px plain one
}  // namespace

int Theme::segmentedHeaderHeight(const GfxRenderer& renderer) const {
  return UITheme::getMetrics().headerHeight + D(renderer, CONTROL_EXTRA);
}

void Theme::drawSegmentedHeader(const GfxRenderer& r, Rect rect, const SegmentedHeaderSpec& spec,
                                SegmentedHeaderLayout& layout) const {
  layout = SegmentedHeaderLayout();
  const Band band = drawBand(r, rect, CONTROL_BELOW, true, 8);

  drawTitleRow(r, band, spec.title, nullptr, true, 0);

  const int height = D(r, CONTROL_CELLS);
  drawSegments(r, Rect(rect.x, rect.y + rect.height - height, rect.width, height), spec, layout);
}

Rect headerActionRect(const GfxRenderer& r, const int beforeLast) {
  int t, right, b, left;
  r.getOrientedViewableTRBL(&t, &right, &b, &left);
  const Rect rect = UITheme::getHeaderRect(r);
  const int box = D(r, CONTENT);
  return Rect(rect.x + rect.width - right - D(r, 8) - (beforeLast + 1) * box,
              rect.y + rect.height - D(r, 1) - D(r, 4) - box, box, box);
}

bool headerActionTapped(const GfxRenderer& r, const int x, const int y, const int beforeLast) {
  const Rect box = headerActionRect(r, beforeLast);
  return x >= box.x && x < box.x + box.width && y >= box.y && y < box.y + box.height;
}

void Theme::drawActionHeader(const GfxRenderer& r, const char* title,
                             const std::initializer_list<const MaskArt*> actions) const {
  const Band band = drawBand(r, UITheme::getHeaderRect(r), 0, true, 4);
  const int icon = D(r, 24);
  int before = static_cast<int>(actions.size());
  for (const MaskArt* art : actions) {
    const Rect box = headerActionRect(r, --before);
    drawMaskArt(r, *art, UI_ICON_SRC, box.x + (box.width - icon) / 2, box.y + (box.height - icon) / 2, icon, true);
    inputfeedback::target(r, box);
  }
  // 8 px between a long title and the first icon
  const int reserve = actions.size() == 0 ? 0 : static_cast<int>(actions.size()) * D(r, CONTENT) + D(r, 8);
  drawTitleRow(r, band, title ? title : "", nullptr, true, reserve);
}

int Theme::libraryHeaderHeight(const GfxRenderer& r) const {
  return stripHeaderHeight(r) - UITheme::getMetrics().topPadding;
}

// The top row of the screens the icon strip leads to. It takes the status bar's place.
void Theme::drawLibraryHeader(const GfxRenderer& r, Rect rect, const bool divider,
                              const navstrip::Place here, LibraryHeaderLayout& layout, const bool battery) const {
  layout = LibraryHeaderLayout();
  HeaderBackTapTarget::clear();
  StripTapTarget::clear();  // these screens take the taps themselves
  const StripRow row = stripRow(r, here, /*withMessage=*/true, battery);
  std::copy(std::begin(row.place), std::end(row.place), layout.place);
}

// Bottom band of the Library, in the tab bar's place: a grid as high as the icon strip. Only the segments are drawn; the
// title is not.
namespace {
constexpr int FOOTER_HEIGHT = 57;  // design px
}  // namespace

int Theme::segmentedFooterHeight(const GfxRenderer& renderer) const { return D(renderer, FOOTER_HEIGHT); }

void Theme::drawSegmentedFooter(const GfxRenderer& r, Rect rect, const SegmentedHeaderSpec& spec,
                                SegmentedHeaderLayout& layout) const {
  layout = SegmentedHeaderLayout();
  drawSegments(r, rect, spec, layout);
}

