#include "UiListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>

#include "MappedInputManager.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

UiListActivity::UiListActivity(const char* name, GfxRenderer& renderer, MappedInputManager& mappedInput,
                               const bool wantsTouchLongPress)
    : Activity(name, renderer, mappedInput), UiAppHost(renderer), wantsTouchLongPress(wantsTouchLongPress) {}

void UiListActivity::onEnter() {
  Activity::onEnter();
  activeNav().reset();
  resetUi();
  app.on(ACTION_ROW, &UiListActivity::rowActionTrampoline, this);
  app.setScreen(&UiListActivity::screenTrampoline, this);
  requestUpdate();
}

void UiListActivity::screenTrampoline(UiScreen& screen, void* user) {
  static_cast<UiListActivity*>(user)->buildScreen(screen);
}

void UiListActivity::rowActionTrampoline(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<UiListActivity*>(user);
  if (event.value < 0 || event.value >= self->listCount()) return;
  self->onRowAction(event);
}

void UiListActivity::onRowAction(const fui::ActionEvent& event) {
  activeNav().selected = event.value;
  if (event.longPress) {
    longPressRow(event.value);
    return;
  }
  activateRow(event.value);
}

void UiListActivity::activateRow(const int index) {
  pager.closeGrid();
  noteStep({screenstate::Step::Kind::Row, index, rowKey(index)});
  activateIndex(index);
}

void UiListActivity::longPressRow(const int index) {
  noteStep({screenstate::Step::Kind::LongPress, index, rowKey(index)});
  onRowLongPress(index);
}

bool UiListActivity::repeat(const screenstate::Step& step, const std::string& child) {
  using Kind = screenstate::Step::Kind;
  if (step.kind != Kind::Row && step.kind != Kind::LongPress) return Activity::repeat(step, child);
  if (step.index < 0 || step.index >= listCount() || rowKey(step.index) != step.what) return false;
  if (step.kind == Kind::Row) {
    activateIndex(step.index);
  } else {
    onRowLongPress(step.index);
  }
  return true;
}

void UiListActivity::saveNav(const fui::ListNav& nav, const JsonArray out) {
  out.add(static_cast<int>(nav.selected));
  out.add(static_cast<int>(nav.top));
}

void UiListActivity::restoreNav(fui::ListNav& nav, const JsonArrayConst in) {
  if (in.isNull()) return;
  nav.reset();
  nav.selected = std::max(0, in[0] | 0);
  nav.top = std::max(0, in[1] | 0);
  nav.followOnBuild = false;  // the list may have been scrolled away from the selection
}

void UiListActivity::saveState(const JsonObject state) const { saveNav(nav, state["nav"].to<JsonArray>()); }

bool UiListActivity::restoreState(const JsonObjectConst state) {
  RenderLock lock(*this);
  restoreNav(nav, state["nav"]);
  return true;
}

bool UiListActivity::handleButtons() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    onBackButton();
    return true;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    const int selected = activeNav().selected;
    if (selected >= 0 && selected < listCount()) activateRow(selected);
    return true;
  }
  return false;
}

bool UiListActivity::routeListTouch() {
  // Touch goes through the FreeInkApp: render() registered the row hit rects;
  // route the snapshot and let the action trampoline dispatch.
  const auto route = UiAppHost::routeTouch(mappedInput, wantsTouchLongPress);
  if (route.routed && app.invalidated()) requestUpdate();
  return static_cast<bool>(route);  // dispatched to the action handler
}

void UiListActivity::moveSelectionTo(const int index) {
  pager.closeGrid();
  activeNav().requestSelection(index);
  requestUpdate();
}

bool UiListActivity::follow(const ListPager::Touch touch, const int row) {
  if (touch == ListPager::Touch::None) return false;
  if (touch == ListPager::Touch::Taken) return true;
  if (touch == ListPager::Touch::Turn) {
    RenderLock lock(*this);
    // The selection stays where it is, and the page buttons turn back to it.
    auto& n = activeNav();
    n.top = row;
    n.followOnBuild = false;
    LOG_DBG("LIST", "%s page from row %d of %d", name.c_str(), row, listCount());
  }
  requestUpdate();
  return true;
}

void UiListActivity::loop() {
  int row = 0;
  // While the grid of the page line is open, the rows under it take no touch.
  if (pager.gridOpen()) {
    if (const auto touch = pager.handle(renderer, mappedInput, row); follow(touch, row)) return;
    if (const auto touch = pager.swipe(mappedInput, row); follow(touch, row)) return;
    navigateButtons();
    return;
  }
  if (handleCustomInput()) return;
  if (const auto touch = pager.handle(renderer, mappedInput, row); follow(touch, row)) return;
  if (handleButtons()) return;
  if (routeListTouch()) return;
  // To the left or up is the next page.
  if (const auto touch = pager.swipe(mappedInput, row); follow(touch, row)) return;

  navigateButtons();
}

void UiListActivity::navigateButtons() {
  buttonNavigator.onNextPress(
      [this] { moveSelectionTo(ButtonNavigator::nextIndex(activeNav().selected, listCount())); });
  buttonNavigator.onPreviousPress(
      [this] { moveSelectionTo(ButtonNavigator::previousIndex(activeNav().selected, listCount())); });
  // Held, a page at a time: to the first row of the next one.
  const auto turn = [this](const int by) {
    int row = 0;
    {
      RenderLock lock(*this);
      const ListPages& pages = pager.pages();
      const int count = listCount();
      if (pages.rows() != count) return;  // not drawn yet
      const int page = pages.of(activeNav().selected) + by;
      row = page < 0 ? 0 : page < pages.count() ? pages.start(page) : std::max(0, count - 1);
    }
    moveSelectionTo(row);
  };
  buttonNavigator.onNextContinuous([&turn] { turn(1); });
  buttonNavigator.onPreviousContinuous([&turn] { turn(-1); });
}

int UiListActivity::rowHeight(const fui::ListProps& props, const ThemedRowOptions& options, const int index,
                              const int width) {
  return themedRowHeight(renderer, props, options, index, width);
}

void UiListActivity::syncListViewport(UiScreen& screen, fui::ListProps& props, const int selectionOffset) {
  const fui::Rect area = screen.body();
  const int count = props.count;
  const RowHeights heights = rowHeights(props);
  if (count == 0) {
    syncToPages(screen, props, ListPages::even(0, 1), selectionOffset);
    return;
  }
  const ThemedRowOptions options = rowOptions();
  if (heights == RowHeights::Same) {
    const int height = std::max(1, rowHeight(props, options, 0, area.width));
    const bool fits = height * count <= area.height;
    syncToPages(screen, props,
                ListPages::even(count, fits ? count : pagedRowsHeight(renderer, area.height) / height),
                selectionOffset);
    return;
  }
  KeptPages& kept = keptPages_;
  if (heights == RowHeights::Kept && kept.count == count && kept.width == area.width && kept.height == area.height) {
    syncToPages(screen, props, kept.pages, selectionOffset);
    return;
  }
  ListPages pages = pageRows(renderer, count, area.height,
                             [&](const int index) { return rowHeight(props, options, index, area.width); }, &sections);
  if (heights == RowHeights::Kept) kept = KeptPages{pages, count, area.width, area.height};
  syncToPages(screen, props, std::move(pages), selectionOffset);
}

void UiListActivity::syncToPages(UiScreen& screen, fui::ListProps& props, ListPages pages, const int selectionOffset) {
  props.toggleCheckbox = true;
  props.toggleWidth = 28;
  props.toggleHeight = 28;
  pager.setPages(std::move(pages));
  syncToPage(screen, activeNav(), props, listCount(), selectionOffset, pager);
}

void UiListActivity::drawChrome() {
  const char* title = headerTitle();
  if (!title) return;
  const auto& metrics = UITheme::getMetrics();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, title,
                 nullptr, /*backButton=*/true, headerBattery());
}

void UiListActivity::prepareThemedRows(fui::ListProps& props) { prepareThemedRowList(renderer, props); }

// The shared drawThemedRowList keeps the hit rects, the viewport and the page
// line; this supplies the subclass's icons and subtitle wrap.
ThemedRowOptions UiListActivity::rowOptions() {
  ThemedRowOptions options;
  options.icon = [this](const int index) { return rowIcon(index); };
  options.trailingIcon = [this](const int index) { return rowTrailingIcon(index); };
  options.muted = [this](const int index) { return rowMuted(index); };
  options.valueMedium = [this](const int index) { return rowValueMedium(index); };
  options.child = [this](const int index) { return rowChild(index); };
  options.chosen = [this](const int index) { return rowChosen(index); };
  if (hasRowMarks()) options.mark = [this](const int index) { return rowMark(index); };
  options.cover = [this](const int index, const char*& path) { return rowCover(index, path); };
  options.ownRow = [this](const int index) { return ownRow(index); };
  options.drawOwnRow = [this](const int index, const Rect& row) { drawOwnRow(index, row); };
  options.squareCovers = squareCovers();
  options.lastDivider = lastRowDivider();
  options.subtitleLines = rowSubtitleLines();
  return options;
}

void UiListActivity::drawRows(UiScreen& screen, const fui::ListProps& props) {
  drawThemedRows(screen, props, rowOptions());
}

void UiListActivity::drawThemedRows(UiScreen& screen, const fui::ListProps& props, const ThemedRowOptions& options) {
  ThemedRowOptions own = options;
  own.pager = &pager;
  own.letters = &letters;
  own.sections = &sections;
  drawThemedRowList(screen, renderer, props, own);
}

void UiListActivity::render(RenderLock&&) {
  pager.hide();  // for a screen that draws no list now
  renderer.clearScreen();
  drawChrome();
  renderUi();
  drawFooter();
  const bool contact = app.touchActive();
  const bool clean = cleanNextRefresh;
  cleanNextRefresh = false;
  if (contact && !clean) {
    renderer.displayBufferQuick();
  } else {
    renderer.displayBuffer(clean ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  }
}
