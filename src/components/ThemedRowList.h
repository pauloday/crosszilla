#pragma once

#include <cstdint>
#include <functional>

#include "components/ListPager.h"
#include "components/UiAppHost.h"
#include "components/theme/Theme.h"

class GfxRenderer;

// Per-row inputs of drawThemedRowList. Unset callbacks mean no icon.
struct ThemedRowOptions {
  std::function<UIIcon(int index)> icon;          // leading icon of row `index`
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
  // takes no taps.
  std::function<bool(int index)> ownRow;
  std::function<void(int index, const Rect& row)> drawOwnRow;
  ListPager* pager = nullptr;                      // the pages, from pageThemedRowList(), and the line that shows them
  const ListPager::Letters* letters = nullptr;     // under the line
  const ListPager::Sections* sections = nullptr;   // the parts of the line; each starts a page
};

// List screens: the content area under the header, flush with it and
// running to the bottom bezel inset (the designs have no hint bar).
void setThemedListMargins(const GfxRenderer& renderer, UiAppHost::UiScreen& screen);

// Sizes the rows of `props` for the theme's designed rows.
void prepareThemedRowList(const GfxRenderer& renderer, freeink::ui::ListProps& props);

// The height of row `index`, when `props` has it; otherwise the least height of a row.
int themedRowHeight(const GfxRenderer& renderer, const freeink::ui::ListProps& props, const ThemedRowOptions& options,
                    int index, int width);

// What the page line leaves for the rows in an area of `height`. The line on top of it is that under the last row.
int pagedRowsHeight(const GfxRenderer& renderer, int height);

// Divides `count` rows, of the heights that `heightOf` gives, into pages for an area of `height`. All rows on one page
// need no page line; with `sections` there always is one.
ListPages pageRows(const GfxRenderer& renderer, int count, int height, const std::function<int(int index)>& heightOf,
                   const ListPager::Sections* sections = nullptr);

// Instead of screen.syncListViewport(): the same for a list in `pages`, of which it shows the one with the row that the
// view was at or, when the selection has just moved, the one with the selection.
void syncToPage(UiAppHost::UiScreen& screen, freeink::ui::ListNav& nav, freeink::ui::ListProps& props, int count,
                int selectionOffset, const ListPager& pager);

// Draws the themed rows of `props` (call prepareThemedRowList() first) that are on its page, with a hit rect for each,
// the selection highlight, the viewport feedback to props.nav and the page line.
void drawThemedRowList(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const freeink::ui::ListProps& props,
                       const ThemedRowOptions& options);
