#include "UiListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>

#include "MappedInputManager.h"
#include "components/DragLine.h"
#include "components/FocusVisibility.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"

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
  activeNav().requestSelection(index);
  requestUpdate();
}

bool UiListActivity::dragScrollbar() {
  int rows = 0;
  if (!scrollbar_.handle(renderer, mappedInput, rows)) return false;
  if (!scrollbar_.dragging()) {
    if (rows != 0) activeNav().requestScroll(rows);
    if (rows != 0 || dragline::shown()) requestUpdate();
  }
  return true;
}

void UiListActivity::loop() {
  if (scrollbar_.dragging() && dragScrollbar()) return;
  if (handleCustomInput()) return;
  if (dragScrollbar()) return;
  if (handleButtons()) return;
  if (routeListTouch()) return;

  // So does a drag of the list, which the scrollbar shows, at any speed.
  int rows = 0;
  if (scrollbar_.dragList(renderer, mappedInput, [this](const int moved) { return swipeRows(moved); }, rows)) {
    if (rows != 0) activeNav().requestScroll(rows);
    if (rows != 0 || (dragline::shown() && !scrollbar_.draggingList())) requestUpdate();
    return;
  }

  // Swipes scroll the viewport; the selection stays put (it may scroll
  // off-screen) and button navigation pulls the view back to it.
  int travel = 0;
  const auto swipe = mappedInput.wasSwipe(nullptr, nullptr, &travel);
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    auto& n = activeNav();
    const int rows = swipeRows(travel);
    const int delta = swipe == MappedInputManager::SwipeDir::Up ? rows : -rows;
    LOG_DBG("LIST", "%s swipe delta=%d count=%d", name.c_str(), delta, listCount());
    n.requestScroll(delta);
    requestUpdate();
    return;
  }

  navigateButtons();
}

int UiListActivity::swipeRows(const int travel) {
  const int pageRows = std::max(1, activeNav().inputPageRows());
  // Rows can differ in height; the page's average is close enough.
  int pitch = rowPitch_.load();
  if (pitch <= 0) pitch = listHeight_.load() / pageRows;
  return rowsForSwipeTravel(travel, pitch, pageRows);
}

void UiListActivity::navigateButtons() {
  buttonNavigator.onNextPress(
      [this] { moveSelectionTo(ButtonNavigator::nextIndex(activeNav().selected, listCount())); });
  buttonNavigator.onPreviousPress(
      [this] { moveSelectionTo(ButtonNavigator::previousIndex(activeNav().selected, listCount())); });
  // Page by the rows the last build actually drew (pageRows), not the
  // fixed-height visibleRows estimate: with wrapped labels the estimate
  // overshoots and rows between pages would never be shown. The measurement
  // can be one build old while a refresh is in flight; the next layout's
  // feedback corrects the viewport.
  buttonNavigator.onNextContinuous([this] {
    const auto& n = activeNav();
    moveSelectionTo(ButtonNavigator::nextPageIndex(n.selected, listCount(), n.inputPageRows()));
  });
  buttonNavigator.onPreviousContinuous([this] {
    const auto& n = activeNav();
    moveSelectionTo(ButtonNavigator::previousPageIndex(n.selected, listCount(), n.inputPageRows()));
  });
}

void UiListActivity::syncListViewport(UiScreen& screen, fui::ListProps& props, const int selectionOffset) {
  props.toggleCheckbox = true;
  props.toggleWidth = 28;
  props.toggleHeight = 28;
  props.partialTrailingRow = true;
  auto& n = activeNav();
  const int prevTop = n.top;
  const bool trusted = n.trusts(listCount());
  const int drawn = n.drawnRows;
  listHeight_ = screen.body().height;
  rowPitch_ = 0;

  screen.syncListViewport(n, props, listCount(), selectionOffset);

  // When the selection is already visible in the current viewport (based on
  // the measured drawnRows rather than the unweighted visibleRows estimate),
  // keep selection-follow anchored instead of jumping to top. Explicit swipe
  // scrolling clears followPending and must retain its new viewport.
  if (n.followPending && trusted && drawn > 0) {
    const int sel = props.selectedIndex;
    if (sel >= prevTop && sel < prevTop + drawn) {
      n.top = prevTop;
      props.topIndex = static_cast<uint16_t>(prevTop);
    }
  }
}

void UiListActivity::drawChrome() {
  const char* title = headerTitle();
  if (!title) return;
  const auto& metrics = UITheme::getMetrics();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, title,
                 nullptr, /*backButton=*/true, headerBattery());
}

void UiListActivity::prepareThemedRows(fui::ListProps& props) { prepareThemedRowList(renderer, props); }

// Themed rows: the shared drawThemedRowList keeps the hit rects, viewport and
// partial trailing row; this supplies the subclass's icons and subtitle wrap.
void UiListActivity::drawRows(UiScreen& screen, const fui::ListProps& props) {
  ThemedRowOptions options;
  options.icon = [this](const int index) { return rowIcon(index); };
  options.headingIcon = [this](const int index) { return rowHeadingIcon(index); };
  options.headingDevice = [this](const int index) { return rowHeadingDevice(index); };
  options.trailingIcon = [this](const int index) { return rowTrailingIcon(index); };
  options.muted = [this](const int index) { return rowMuted(index); };
  options.valueMedium = [this](const int index) { return rowValueMedium(index); };
  options.child = [this](const int index) { return rowChild(index); };
  options.chosen = [this](const int index) { return rowChosen(index); };
  if (hasRowMarks()) options.mark = [this](const int index) { return rowMark(index); };
  options.cover = [this](const int index, const char*& path) { return rowCover(index, path); };
  options.ownRow = [this](const int index) { return ownRow(index); };
  options.drawOwnRow = [this](const int index, const Rect& row, const bool whole) { drawOwnRow(index, row, whole); };
  options.squareCovers = squareCovers();
  options.lastDivider = lastRowDivider();
  options.subtitleLines = rowSubtitleLines();
  options.partialRow = themedPartialRow();
  drawThemedRows(screen, props, options);
}

void UiListActivity::drawThemedRows(UiScreen& screen, const fui::ListProps& props, const ThemedRowOptions& options) {
  ThemedRowOptions own = options;
  own.scrollbar = &scrollbar_;
  own.letters = &letters;
  rowPitch_ = drawThemedRowList(screen, renderer, props, own);
}

void UiListActivity::render(RenderLock&&) {
  scrollbar_.hide();  // for a screen that draws no list now
  renderer.clearScreen();
  drawChrome();
  renderUi();
  // Wrapped labels grow rows, so fewer rows can fit than the fixed-height
  // estimate ListNav plans with. list() reports the real layout back
  // (ListNav::onListRendered); when the selection landed past the drawn rows
  // the nav advanced the viewport and asked for another build. Bounded: top
  // strictly advances toward the selection each pass.
  for (int pass = 0; activeNav().consumeRebuildNeeded() && pass < 8; ++pass) {
    renderer.clearScreen();
    drawChrome();
    renderUi();
  }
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
