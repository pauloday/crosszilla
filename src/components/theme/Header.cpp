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
constexpr int DIVIDER_LEVEL = Shade::DIVIDER;  // border/subtle
constexpr int VALUE_LEVEL = Shade::SECONDARY;  // text/secondary
int D(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

constexpr int CONTENT = 40;  // design px
constexpr int CHEVRON = 18;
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
              const int padDesign) {
  int t, right, b, left;
  r.getOrientedViewableTRBL(&t, &right, &b, &left);
  GUI.drawHeaderStatusRow(r);

  const int bottom = rect.y + rect.height;
  const int divider = D(r, 1);
  if (withDivider) themeGrayFill(r, rect.x, bottom - divider, rect.width, divider, DIVIDER_LEVEL);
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

// Path segments are not terminated, so measure and draw a bounded copy.
struct Segment {
  char text[160];
  Segment(const char* s, const int len) {
    const int n = std::min(len, static_cast<int>(sizeof(text)) - 1);
    memcpy(text, s, n);
    text[n] = '\0';
  }
};

// Next segment of "/a/b": advances `p` past it. false at the end.
bool nextSegment(const char*& p, const char*& start, int& len) {
  while (*p == '/') ++p;
  if (!*p) return false;
  start = p;
  while (*p && *p != '/') ++p;
  len = static_cast<int>(p - start);
  return true;
}

void drawChevron(const GfxRenderer& r, const Band& band, const int x) {
  const int size = D(r, CHEVRON);
  drawMaskIcon(r, icon_k_chevronRight.ink, UI_ICON_SRC, UI_ICON_SRC, true, x, band.top + (band.height - size) / 2, size,
               size, true, MASK_SECONDARY_LEVEL);
}
}  // namespace

namespace {
// Figma "Back Button": a 40 px box at x=8 with the 24 px chevron-left; the
// title text starts 4 px after the box. Returns where the text starts, and
// records the tap rect. Without touch there is no box and the text keeps band.x0.
int drawBackBox(const GfxRenderer& renderer, const Band& band, const bool backButton) {
  if (backButton && gpio.hasTouch()) {
    const int box = D(renderer, CONTENT);
    const int boxX = band.x0 - D(renderer, 16) + D(renderer, 8);
    const int icon = D(renderer, 24);
    drawMaskArt(renderer, icon_k_back, UI_ICON_SRC, boxX + (box - icon) / 2, band.top + (band.height - icon) / 2, icon,
                true);
    HeaderBackTapTarget::set(boxX, band.top, box, box);
    inputfeedback::target(renderer, Rect(boxX, band.top, box, box));
    return boxX + box + D(renderer, 4);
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
    renderer.drawText(SMALL_FONT_ID, band.x1 - w, band.top + (band.height - renderer.getLineHeight(SMALL_FONT_ID)) / 2,
                      subtitle);
    textRight -= w + D(renderer, 12);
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
                       const bool backButton) const {
  drawTitleRow(renderer, drawBand(renderer, rect, 0, true, 4), title, subtitle, backButton, 0);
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
// outlined in gray, a ring in the one with the button cursor.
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
    const bool selected = i == spec.selected;
    themeCell(r, rc, selected);
    const int textW = rc.width - 2 * D(r, 8);
    const auto lines = r.wrappedText(PILL_FONT, spec.labels[i], textW, 2, BOLD);
    const int lineH = r.getLineHeight(PILL_FONT);
    const int textH = lineH * static_cast<int>(lines.size());
    const int startY = rc.y + (rc.height - textH) / 2;
    for (size_t j = 0; j < lines.size(); ++j) {
      const int lineW = r.getTextWidth(PILL_FONT, lines[j].c_str(), BOLD);
      r.drawText(PILL_FONT, rc.x + (rc.width - lineW) / 2, startY + static_cast<int>(j) * lineH, lines[j].c_str(), true,
                 BOLD);
    }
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

// Catalog screens: the Header title row with back, plus a 40 px search box at the right.
void Theme::drawSearchHeader(const GfxRenderer& r, Rect rect, const char* title, const bool search,
                             Rect& searchHit) const {
  searchHit = Rect();
  const Band band = drawBand(r, rect, 0, true, 4);
  int reserve = 0;
  if (search) {
    const int box = D(r, CONTENT);
    const int icon = D(r, 24);
    const int x = band.x1 - box;
    searchHit = Rect(x, band.top, box, band.height);
    drawMaskArt(r, icon_k_search, UI_ICON_SRC, x + (box - icon) / 2, band.top + (band.height - icon) / 2, icon, true);
    inputfeedback::target(r, searchHit);
    reserve = box + D(r, 8);  // 8 px between a long title and the icon
  }
  drawTitleRow(r, band, title ? title : "", nullptr, true, reserve);
}

// OPDS servers: the Header title row with back, plus a 40 px box with the 24 px plus at the right.
void Theme::drawAddHeader(const GfxRenderer& r, Rect rect, const char* title, Rect& addHit) const {
  const Band band = drawBand(r, rect, 0, true, 4);
  const int box = D(r, CONTENT);
  const int icon = D(r, 24);
  const int x = band.x1 - box;
  addHit = Rect(x, band.top, box, band.height);
  drawMaskArt(r, icon_cc_plus, CC_ICON_SRC, x + (box - icon) / 2, band.top + (band.height - icon) / 2, icon, true);
  drawTitleRow(r, band, title ? title : "", nullptr, true, box + D(r, 8));
}

int Theme::libraryHeaderHeight(const GfxRenderer& r) const {
  return stripHeaderHeight(r) - UITheme::getMetrics().topPadding;
}

// The top row of the screens the icon strip leads to. It takes the status bar's place.
void Theme::drawLibraryHeader(const GfxRenderer& r, Rect rect, const char* title, const bool divider,
                              const navstrip::Place here, LibraryHeaderLayout& layout) const {
  layout = LibraryHeaderLayout();
  HeaderBackTapTarget::clear();
  StripTapTarget::clear();  // these screens take the taps themselves
  const Band band{0, 0, stripRowTop(r), D(r, CONTENT)};
  const StripRow row = stripRow(r, here);
  std::copy(std::begin(row.place), std::end(row.place), layout.place);
  // Left out where it is too long: better than a word cut to a letter.
  if (title && row.freeLeft + D(r, 16) + r.getTextWidth(TITLE_FONT, title, BOLD) <= row.freeRight) {
    r.drawText(TITLE_FONT, row.freeLeft + D(r, 16), band.textTop(r, TITLE_FONT), title, true, BOLD);
  }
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

// Figma "Folder: empty" breadcrumb: a 57 design px bar (1 px top border, 16 px padding) of 15 px
// SemiBold names with an 18 px chevron between them, 8 px either side. Short paths show at
// their natural width. Otherwise the last name keeps its width, the others share what is left
// equally and are cut with an ellipsis, and a path of more than five pieces drops its middle
// folders behind a "more" icon.
constexpr int CRUMB_BAR = 57;
constexpr int CRUMB_PAD = 16;
constexpr int CRUMB_GAP = 8;
constexpr int CRUMB_SHOWN = 5;  // root, first folder, more, parent, current

int Theme::breadcrumbBarHeight(const GfxRenderer& r) const { return D(r, CRUMB_BAR); }

void Theme::drawBreadcrumbBar(const GfxRenderer& r, Rect rect, const char* root, const char* path,
                              BreadcrumbLayout& layout) const {
  layout.count = 0;
  themeGrayFill(r, rect.x, rect.y, rect.width, D(r, 1), DIVIDER_LEVEL);

  struct Piece {
    char text[160] = "";  // empty for the "more" icon
    int depth = 0;
    bool more = false;
  };
  const auto set = [](Piece& piece, const char* s, const int n, const int depth, const bool more) {
    const Segment seg(s, n);
    memcpy(piece.text, seg.text, sizeof(piece.text));
    piece.depth = depth;
    piece.more = more;
  };
  Piece pieces[BREADCRUMB_MAX_PIECES + 1];
  set(pieces[0], root, static_cast<int>(strlen(root)), 0, false);
  int count = 1;
  const char* p = path;
  const char* start;
  int len;
  int folders = 0;
  while (nextSegment(p, start, len)) ++folders;
  const bool collapse = 1 + folders > CRUMB_SHOWN;
  p = path;
  for (int k = 1; nextSegment(p, start, len); ++k) {
    if (collapse && k == 2) set(pieces[count++], "", 0, folders - 2, true);
    if (collapse && k >= 2 && k < folders - 1) continue;
    set(pieces[count++], start, len, k, false);
  }

  int left, top, right, bottom;
  r.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int x0 = rect.x + left + D(r, CRUMB_PAD);
  const int avail = rect.x + rect.width - right - D(r, CRUMB_PAD) - x0;
  const int chevron = D(r, CHEVRON);
  const int joint = D(r, CRUMB_GAP) + chevron + D(r, CRUMB_GAP);
  const int more = D(r, CHEVRON);

  int natural[BREADCRUMB_MAX_PIECES + 1];
  int total = joint * (count - 1);
  int flexCount = 0;
  int fixed = joint * (count - 1);
  for (int i = 0; i < count; ++i) {
    natural[i] = pieces[i].more ? more : r.getTextWidth(PILL_FONT, pieces[i].text, BOLD);
    total += natural[i];
    if (pieces[i].more || i == count - 1)
      fixed += natural[i];
    else
      ++flexCount;
  }
  const bool fits = total <= avail;
  const int share = flexCount > 0 ? std::max(0, (avail - fixed) / flexCount) : 0;

  const int lineH = r.getLineHeight(PILL_FONT);
  const int barBody = rect.height - D(r, 1);
  const int textY = rect.y + D(r, 1) + (barBody - lineH) / 2;
  const int iconY = rect.y + D(r, 1) + (barBody - chevron) / 2;
  const int pad = joint / 2;  // taps cover the label and half of each joint, so neighbours leave no dead space
  int x = x0;
  for (int i = 0; i < count; ++i) {
    const bool last = i == count - 1;
    int w = natural[i];
    if (!fits && !pieces[i].more && !last) w = share;
    if (last) w = std::min(w, x0 + avail - x);
    if (pieces[i].more) {
      drawMaskIcon(r, icon_k_more.ink, UI_ICON_SRC, UI_ICON_SRC, true, x, iconY, chevron, chevron, true,
                   MASK_SECONDARY_LEVEL);
    } else {
      const std::string shown = r.truncatedText(PILL_FONT, pieces[i].text, w, BOLD);
      r.drawText(PILL_FONT, x, textY, shown.c_str(), true, BOLD);
    }
    if (layout.count < BREADCRUMB_MAX_PIECES) {
      // The ends reach the bar's edges; the bar is 57 design px tall, above the 40 px minimum.
      const int hitLeft = i == 0 ? rect.x : x - pad;
      const int hitRight = last ? rect.x + rect.width : x + w + pad;
      layout.rect[layout.count] = Rect(hitLeft, rect.y, hitRight - hitLeft, rect.height);
      // The last name is the folder that is open: nothing to tap.
      if (!last) inputfeedback::target(r, layout.rect[layout.count]);
      layout.depth[layout.count++] = pieces[i].depth;
    }
    x += w;
    if (!last) {
      x += D(r, CRUMB_GAP);
      drawMaskIcon(r, icon_k_chevronRight.ink, UI_ICON_SRC, UI_ICON_SRC, true, x, iconY, chevron, chevron, true,
                   MASK_SECONDARY_LEVEL);
      x += chevron + D(r, CRUMB_GAP);
    }
  }
}
