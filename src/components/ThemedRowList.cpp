#include "components/ThemedRowList.h"

#include <GfxRenderer.h>

#include <algorithm>

#include "components/FocusVisibility.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"

namespace fui = freeink::ui;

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
  if (props.count == 0 || (!props.items && !props.rowProvider)) return 0;
  auto& frame = screen.frame();
  const fui::Rect area = screen.body();
  const int headingHeight = GUI.rowListHeadingHeight(renderer);
  const uint16_t top = std::min<uint16_t>(props.topIndex, props.count - 1);
  const fui::Rect previousClip = frame.target().clipRect();
  int y = area.y;
  uint16_t drawn = 0;
  bool selectedDrawn = false;
  for (uint16_t i = top; i < props.count; ++i) {
    if (!props.rowProvider &&
        (i < props.itemsWindowFirst ||
         (props.itemsWindowCount > 0 && i - props.itemsWindowFirst >= props.itemsWindowCount)))
      break;
    fui::ListItem scratch;
    if (props.rowProvider) props.rowProvider(props.rowProviderCtx, i, scratch);
    const fui::ListItem& item = props.rowProvider ? scratch : props.items[i - props.itemsWindowFirst];
    const bool hasHeading = item.sectionHeading && item.sectionHeading[0];
    Theme::ListRowSpec spec{item.label,
                            item.subtitle,
                            item.value,
                            options.icon ? options.icon(i) : UIIcon::None,
                            hasHeading ? item.sectionHeading : nullptr,
                            options.subtitleLines};
    spec.trailingIcon = options.trailingIcon ? options.trailingIcon(i) : UIIcon::None;
    spec.valueMedium = options.valueMedium && options.valueMedium(i);
    spec.muted = options.muted && options.muted(i);
    spec.child = options.child && options.child(i);
    spec.mark = options.mark ? options.mark(i) : UIIcon::None;
    spec.markColumn = static_cast<bool>(options.mark);
    if (options.cover) spec.cover = options.cover(i, spec.coverPath);
    spec.squareCover = options.squareCovers;
    spec.compact = options.compact;
    spec.current = options.currentBar && props.selectedIndex == static_cast<int16_t>(i);
    spec.inkValue = options.inkValue;
    spec.divider = options.lastDivider || i + 1 < props.count;
    spec.toggle = item.toggle;
    spec.toggleOn = item.toggleChecked;
    const int height = GUI.rowListHeight(renderer, spec, area.width);
    const bool partial = y + height > area.bottom();
    if (partial && (!options.partialRow || area.bottom() - y < props.partialTrailingMinHeight)) break;
    const int rowOffset = hasHeading ? headingHeight : 0;  // the row proper starts below its heading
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

    const fui::Rect full{area.x, static_cast<int16_t>(y), area.width, static_cast<int16_t>(height)};
    const fui::Rect row{area.x, static_cast<int16_t>(y + rowOffset), area.width,
                        static_cast<int16_t>(height - rowOffset)};
    fui::State state = selected ? fui::StateSelected : fui::StateNormal;
    if (props.action != fui::NO_ACTION && item.enabled) {
      // A clipped preview takes taps on its visible part only.
      const fui::Rect hit =
          partial ? fui::Rect{row.x, row.y, row.width, static_cast<int16_t>(area.bottom() - row.y)} : row;
      if (hit.height > 0)
        frame.hit(hit, props.action, item.actionValue, partial ? fui::InputTouch : props.inputMask, state);
    }
    if (!partial) state = frame.stateFor(props.action, item.actionValue, state);
    // A touch hides the cursor row; a finger's press (focus/active) still shows.
    const bool highlight =
        !partial && !options.currentBar &&
                    (fui::hasState(state, fui::StateFocused) || fui::hasState(state, fui::StateActive) ||
                     (fui::hasState(state, fui::StateSelected) && !focusvis::hidden()));
    GUI.drawRowListRow(renderer, Rect(full.x, full.y, full.width, full.height), spec, highlight);
    if (partial) {
      frame.target().setClipRect(previousClip);
      break;
    }
    y += height;
  }
  if (props.scrollIndicator && drawn > 0 && (top > 0 || drawn < props.count)) {
    fui::drawListScrollIndicator(frame.target(), area, props.count, drawn, top,
                                 std::max<int16_t>(props.scrollIndicatorWidth, 0),
                                 props.scrollIndicatorSide == 1 ? 1 : 0,
                                 std::max<int16_t>(props.scrollIndicatorInset, 0));
  }
  if (props.nav) {
    props.nav->onListRendered(top, drawn, selectedDrawn);
    if (drawn > 0) props.nav->drawnCount = props.count;
  }
  return drawn > 0 ? (y - area.y) / drawn : 0;
}
