#include "components/ThemedRowList.h"

#include <GfxRenderer.h>

#include <algorithm>

#include "components/FocusVisibility.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"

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
  if (hasHeading && options.headingIcon) spec.headingIcon = options.headingIcon(i);
  if (hasHeading && options.headingDevice) spec.headingDevice = options.headingDevice(i);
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

// Whether the rows from the first on are higher than the area.
bool overflows(const GfxRenderer& renderer, const fui::ListProps& props, const ThemedRowOptions& options,
               const fui::Rect& area) {
  if (props.topIndex > 0) return true;
  int height = 0;
  for (uint16_t i = 0; i < props.count; ++i) {
    if (!haveRow(props, i)) return true;
    fui::ListItem scratch;
    if (props.rowProvider) props.rowProvider(props.rowProviderCtx, i, scratch);
    height += GUI.rowListHeight(
        renderer, rowSpec(props, options, i, props.rowProvider ? scratch : props.items[i - props.itemsWindowFirst]),
        area.width);
    if (height > area.height) return true;
  }
  return false;
}
}  // namespace

void setThemedListMargins(const GfxRenderer& renderer, UiAppHost::UiScreen& screen) {
  const auto& metrics = UITheme::getMetrics();
  const Rect safe = UITheme::getContentArea(renderer);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), 0});
}

int rowsForSwipeTravel(const int travel, const int pitch, const int pageRows) {
  const int page = std::max(1, pageRows);
  return pitch > 0 ? std::clamp((travel + pitch / 2) / pitch, 1, page) : page;
}

void prepareThemedRowList(const GfxRenderer& renderer, fui::ListProps& props) {
  // The theme's row is the minimum height; it grows rows with descriptions.
  props.rowHeight = static_cast<int16_t>(GUI.rowListMinHeight(renderer));
  props.rowGap = 0;
}

// Same contract as fui::list for what the activities rely on: virtualized from
// topIndex, one hit rect per fully drawn row, viewport feedback to props.nav,
// scroll indicator. A section heading becomes a band above its row;
// options.partialRow draws a clipped trailing row.
int drawThemedRowList(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const fui::ListProps& props,
                       const ThemedRowOptions& options) {
  if (options.scrollbar) options.scrollbar->hide();
  if (props.count == 0 || (!props.items && !props.rowProvider)) return 0;
  auto& frame = screen.frame();
  const fui::Rect area = screen.body();
  const uint16_t top = std::min<uint16_t>(props.topIndex, props.count - 1);
  const fui::Rect previousClip = frame.target().clipRect();
  const bool bar = options.scrollbar && props.scrollIndicator && overflows(renderer, props, options, area);
  const int touchWidth = area.width - (bar ? ListScrollbar::width(renderer) : 0);
  // The end of the rows goes under the scrollbar's column, which covers it.
  const int width = touchWidth + (bar ? designToLogical(renderer, ListScrollbar::ROW_OVERLAP) : 0);
  int y = area.y;
  uint16_t drawn = 0;
  bool selectedDrawn = false;
  for (uint16_t i = top; i < props.count; ++i) {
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
    const bool hasHeading = spec.heading != nullptr;
    const int height = GUI.rowListHeight(renderer, spec, width);
    const bool partial = y + height > area.bottom();
    if (partial && (!options.partialRow || area.bottom() - y < props.partialTrailingMinHeight)) break;
    const int rowOffset = GUI.rowListHeadingHeight(renderer, spec);  // the row proper starts below its heading
    if (partial) {
      // Inside any clip already set, as the SDK list does.
      const int cx0 = std::max<int>(area.x, previousClip.x);
      const int cy0 = std::max<int>(y, previousClip.y);
      const int cx1 = std::min<int>(area.x + area.width, previousClip.x + previousClip.width);
      const int cy1 = std::min<int>(area.bottom(), previousClip.y + previousClip.height);
      const fui::Rect clip{static_cast<int16_t>(cx0), static_cast<int16_t>(cy0),
                           static_cast<int16_t>(std::max(0, cx1 - cx0)), static_cast<int16_t>(std::max(0, cy1 - cy0))};
      frame.target().setClipRect(clip);
    } else {
      ++drawn;
    }
    const bool selected = !partial && props.selectedIndex == static_cast<int16_t>(i);
    selectedDrawn = selectedDrawn || selected;

    const fui::Rect full{area.x, static_cast<int16_t>(y), static_cast<int16_t>(width), static_cast<int16_t>(height)};
    const fui::Rect row{area.x, static_cast<int16_t>(y + rowOffset), static_cast<int16_t>(touchWidth),
                        static_cast<int16_t>(height - rowOffset)};
    fui::State state = selected ? fui::StateSelected : fui::StateNormal;
    if (props.action != fui::NO_ACTION && item.enabled && !own) {
      // A clipped preview takes taps on its visible part only.
      const fui::Rect hit =
          partial ? fui::Rect{row.x, row.y, row.width, static_cast<int16_t>(area.bottom() - row.y)} : row;
      if (hit.height > 0)
        frame.hit(hit, props.action, item.actionValue, partial ? fui::InputTouch : props.inputMask, state);
    }
    if (!partial) state = frame.stateFor(props.action, item.actionValue, state);
    // A touch hides the cursor row; a finger's press (focus/active) still shows.
    const bool highlight =
        !partial && !options.currentDot &&
                    (fui::hasState(state, fui::StateFocused) || fui::hasState(state, fui::StateActive) ||
                     (fui::hasState(state, fui::StateSelected) && !focusvis::hidden()));
    GUI.drawRowListRow(renderer, Rect(full.x, full.y, full.width, full.height), spec, highlight);
    if (own) options.drawOwnRow(i, Rect(row.x, row.y, row.width, row.height), !partial);
    if (partial) {
      frame.target().setClipRect(previousClip);
      break;
    }
    y += height;
  }
  if (bar) {
    options.scrollbar->draw(renderer, Rect(area.x, area.y, area.width, area.height), props.count, drawn, top,
                            options.letters);
  }
  if (props.nav) {
    props.nav->onListRendered(top, drawn, selectedDrawn);
    if (drawn > 0) props.nav->drawnCount = props.count;
  }
  return drawn > 0 ? (y - area.y) / drawn : 0;
}
