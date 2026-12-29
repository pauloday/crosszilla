#include "components/ThemedRowList.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <utility>

#include "components/FocusVisibility.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;

namespace {
Theme::ListRowSpec rowSpec(const fui::ListProps& props, const ThemedRowOptions& options, const uint16_t i,
                           const fui::ListItem& item) {
  const bool hasHeading = item.sectionHeading && item.sectionHeading[0];
  Theme::ListRowSpec spec{item.label,
                          item.subtitle,
                          item.value,
                          options.icon ? options.icon(i) : UIIcon::None,
                          hasHeading ? item.sectionHeading : nullptr};
  spec.descriptionLines = options.subtitleLines;
  spec.trailingIcon = options.trailingIcon ? options.trailingIcon(i) : UIIcon::None;
  spec.valueMedium = options.valueMedium && options.valueMedium(i);
  spec.muted = options.muted && options.muted(i);
  spec.child = options.child && options.child(i);
  spec.mark = options.mark ? options.mark(i) : UIIcon::None;
  spec.markColumn = static_cast<bool>(options.mark);
  if (options.cover) spec.cover = options.cover(i, spec.coverPath);
  spec.squareCover = options.squareCovers;
  spec.compact = options.compact;
  spec.current = options.currentDot ? props.selectedIndex == static_cast<int16_t>(i)
                                    : options.chosen && options.chosen(i);
  spec.inkValue = options.inkValue;
  spec.divider = options.lastDivider || i + 1 < props.count;
  spec.toggle = item.toggle;
  spec.toggleOn = item.toggleChecked;
  return spec;
}

bool haveRow(const fui::ListProps& props, const uint16_t i) {
  return props.rowProvider ||
         (i >= props.itemsWindowFirst &&
          (props.itemsWindowCount == 0 || i - props.itemsWindowFirst < props.itemsWindowCount));
}

}  // namespace

void setThemedListMargins(const GfxRenderer& renderer, UiAppHost::UiScreen& screen) {
  const auto& metrics = UITheme::getMetrics();
  const Rect safe = UITheme::getContentArea(renderer);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), 0});
}

void prepareThemedRowList(const GfxRenderer& renderer, fui::ListProps& props) {
  // The theme's row is the minimum height; it grows rows with descriptions.
  props.rowHeight = static_cast<int16_t>(GUI.rowListMinHeight(renderer));
  props.rowGap = 0;
}

int themedRowHeight(const GfxRenderer& renderer, const fui::ListProps& props, const ThemedRowOptions& options,
                    const int index, const int width) {
  const auto i = static_cast<uint16_t>(index);
  if ((!props.items && !props.rowProvider) || !haveRow(props, i)) return props.rowHeight;
  fui::ListItem scratch;
  if (props.rowProvider) props.rowProvider(props.rowProviderCtx, i, scratch);
  const fui::ListItem& item = props.rowProvider ? scratch : props.items[i - props.itemsWindowFirst];
  return GUI.rowListHeight(renderer, rowSpec(props, options, i, item), width);
}

int pagedRowsHeight(const GfxRenderer& renderer, const int height) {
  return height - ListPager::height(renderer) + designToLogical(renderer, 1);
}

ListPages pageRows(const GfxRenderer& renderer, const int count, const int height,
                   const std::function<int(int index)>& heightOf, const ListPager::Sections* sections) {
  std::vector<int> heights(static_cast<size_t>(std::max(0, count)));
  int sum = 0;
  for (int i = 0; i < count; ++i) sum += heights[i] = heightOf(i);
  const bool divided = sections && !sections->empty();
  if (!divided && sum <= height) return ListPages::even(count, count);
  const int room = pagedRowsHeight(renderer, height);
  std::vector<int> starts;
  int used = 0;
  for (int i = 0; i < count; ++i) {
    const bool section =
        divided && std::any_of(sections->begin(), sections->end(), [i](const auto& s) { return s.row == i; });
    if (starts.empty() || section || used + heights[i] > room) {
      starts.push_back(i);
      used = 0;
    }
    used += heights[i];
  }
  return ListPages::from(count, std::move(starts));
}

void syncToPage(UiAppHost::UiScreen& screen, fui::ListNav& nav, fui::ListProps& props, const int count,
                const int selectionOffset, const ListPager& pager) {
  const int before = nav.top;
  nav.followPending = false;
  screen.syncListViewport(nav, props, count, selectionOffset);
  const bool follow = std::exchange(nav.followPending, false);
  const ListPages& pages = pager.pages();
  const int page = pages.of(follow ? props.selectedIndex : std::clamp(before, 0, std::max(0, count - 1)));
  nav.top = pages.start(page);
  nav.visibleRows = std::max(1, pages.end(page) - nav.top);
  props.topIndex = static_cast<uint16_t>(nav.top);
}

// Same contract as fui::list for what the activities rely on: virtualized from topIndex, one hit rect per row, viewport
// feedback to props.nav. A section heading becomes a band above its row.
void drawThemedRowList(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const fui::ListProps& props,
                       const ThemedRowOptions& options) {
  if (options.pager) options.pager->hide();
  if (props.count == 0 || (!props.items && !props.rowProvider)) return;
  auto& frame = screen.frame();
  const fui::Rect area = screen.body();
  const uint16_t top = std::min<uint16_t>(props.topIndex, props.count - 1);
  const int page = options.pager ? options.pager->pages().of(top) : 0;
  const int end = options.pager ? std::min<int>(options.pager->pages().end(page), props.count) : props.count;
  const bool line =
      options.pager && (options.pager->pages().count() > 1 || (options.sections && !options.sections->empty()));
  const int bottom = area.y + (line ? area.height - options.pager->lineHeight(renderer) + designToLogical(renderer, 1) : area.height);
  int y = area.y;
  uint16_t drawn = 0;
  bool selectedDrawn = false;
  std::vector<int> tops;
  for (uint16_t i = top; i < end; ++i) {
    if (!haveRow(props, i)) break;
    fui::ListItem scratch;
    if (props.rowProvider) props.rowProvider(props.rowProviderCtx, i, scratch);
    const fui::ListItem& item = props.rowProvider ? scratch : props.items[i - props.itemsWindowFirst];
    Theme::ListRowSpec spec = rowSpec(props, options, i, item);
    const bool own = options.ownRow && options.ownRow(i);
    if (own) {
      spec.title = "";
      spec.value = nullptr;
    }
    const int height = GUI.rowListHeight(renderer, spec, area.width);
    // A row that alone is higher than the page is cut off by the page line.
    if (y + height > bottom && drawn > 0) break;
    const int rowOffset = GUI.rowListHeadingHeight(renderer, spec);  // the row proper starts below its heading
    ++drawn;
    const bool selected = props.selectedIndex == static_cast<int16_t>(i);
    selectedDrawn = selectedDrawn || selected;
    const Rect full(area.x, y, area.width, height);
    const Rect row(area.x, y + rowOffset, area.width, height - rowOffset);
    fui::State state = selected ? fui::StateSelected : fui::StateNormal;
    if (props.action != fui::NO_ACTION && item.enabled && !own) {
      frame.hit(fui::Rect{fui::clampI16(row.x), fui::clampI16(row.y), fui::clampI16(row.width),
                          fui::clampI16(row.height)},
                props.action, item.actionValue, props.inputMask, state);
    }
    state = frame.stateFor(props.action, item.actionValue, state);
    // A touch hides the cursor row; a finger's press (focus/active) still shows.
    const bool highlight = !options.currentDot &&
                           (fui::hasState(state, fui::StateFocused) || fui::hasState(state, fui::StateActive) ||
                            (fui::hasState(state, fui::StateSelected) && !focusvis::hidden()));
    GUI.drawRowListRow(renderer, full, spec, highlight);
    if (own) options.drawOwnRow(i, row);
    tops.push_back(y);
    y += height;
  }
  if (line) {
    options.pager->setRowTops(std::move(tops));
    options.pager->draw(renderer, Rect(area.x, area.y, area.width, area.height), page, options.letters,
                        options.sections);
  }
  if (props.nav) {
    props.nav->onListRendered(top, drawn, selectedDrawn);
    if (drawn > 0) props.nav->drawnCount = props.count;
  }
}
