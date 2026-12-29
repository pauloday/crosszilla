#pragma once

#include <cstdint>
#include <functional>

#include "components/ListScrollbar.h"
#include "components/UiAppHost.h"
#include "components/theme/Theme.h"

class GfxRenderer;

// Per-row inputs of drawThemedRowList. Unset callbacks mean no icon.
struct ThemedRowOptions {
  std::function<UIIcon(int index)> icon;          // leading icon of row `index`
  std::function<UIIcon(int index)> headingIcon;   // makes the heading above row `index` a large title behind this icon
  std::function<bool(int index)> headingDevice;   // the device drawing under that title
  std::function<UIIcon(int index)> trailingIcon;  // trailing icon of row `index`
  std::function<bool(int index)> valueMedium;     // row `index` draws its value in Medium
  std::function<bool(int index)> muted;           // row `index` in the secondary gray
  std::function<bool(int index)> child;           // row `index` belongs to a row above
  std::function<UIIcon(int index)> mark;          // icon left of the title of row `index`; keeps a column
  // Cover of row `index`; sets `path` to its thumb when it returns Art.
  std::function<Theme::ListRowSpec::Cover(int index, const char*& path)> cover;
  bool squareCovers = false;                      // the covers are square (music, podcasts)
  bool lastDivider = true;                        // false: the last row has no line under it
  uint8_t subtitleLines = 2;                      // wrap limit of a row subtitle (1 truncates)
  bool compact = false;                           // rows of the title and one line, close together
  std::function<bool(int index)> chosen;          // row `index` has the dot, whatever the selection is
  bool currentDot = false;                        // the selected row has a dot at its left, by touch and by button
  bool inkValue = false;                          // values in black
  // Draws row `index` itself, without its heading, in `row`: the list draws only the plate and the line, and the row
  // takes no taps. `whole`: false for the preview of a row that does not fit.
  std::function<bool(int index)> ownRow;
  std::function<void(int index, const Rect& row, bool whole)> drawOwnRow;
  bool partialRow = false;                        // draw a clipped preview of a row that does not fit
  ListScrollbar* scrollbar = nullptr;             // drawn when the rows do not all fit
  const ListScrollbar::Letters* letters = nullptr;  // beside it
};

// List screens: the content area under the header, flush with it and
// running to the bottom bezel inset (the designs have no hint bar).
void setThemedListMargins(const GfxRenderer& renderer, UiAppHost::UiScreen& screen);

// Whole rows of height `pitch` covered by a swipe of `travel` pixels, at least
// one and at most the `pageRows` on screen.
int rowsForSwipeTravel(int travel, int pitch, int pageRows);

// Sizes the rows of `props` for the theme's designed rows.
void prepareThemedRowList(const GfxRenderer& renderer, freeink::ui::ListProps& props);

// Draws the visible themed rows of `props` (call prepareThemedRowList() first), with one hit rect per fully drawn row,
// the selection highlight, the viewport feedback to props.nav and the scroll indicator. Returns the average height of
// the fully drawn rows (0 when none).
int drawThemedRowList(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const freeink::ui::ListProps& props,
                       const ThemedRowOptions& options);
