#include "UiListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>

#include <algorithm>

#include "MappedInputManager.h"
#include "components/FocusVisibility.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#if FREEINK_CAP_TOUCH
#include "components/UiAppHelpers.h"
#endif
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
#if FREEINK_CAP_TOUCH
  revealedIndex.store(-1);
  app.on(ACTION_SWIPE_DELETE, &UiListActivity::swipeDeleteTrampoline, this);
#endif
  app.setScreen(&UiListActivity::screenTrampoline, this);
  requestUpdate();
}

void UiListActivity::screenTrampoline(UiScreen& screen, void* user) {
  static_cast<UiListActivity*>(user)->buildScreen(screen);
}

void UiListActivity::rowActionTrampoline(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<UiListActivity*>(user);
  if (event.value < 0 || event.value >= self->listCount()) return;
#if FREEINK_CAP_TOUCH
  if (self->revealedIndex.load() >= 0) {
    self->closeSwipeDelete();
    self->app.clearTapFlash();
    return;
  }
#endif
  self->onRowAction(event);
}

#if FREEINK_CAP_TOUCH
void UiListActivity::swipeDeleteTrampoline(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<UiListActivity*>(user);
  if (event.value != self->revealedIndex.load() || !self->canSwipeDelete(event.value)) return;
  self->closeSwipeDelete();
  self->app.clearTapFlash();
  self->swipeDelete(event.value);
}

void UiListActivity::closeSwipeDelete() {
  if (revealedIndex.exchange(-1) >= 0) requestUpdate();
}

void UiListActivity::configureSwipeDelete(UiScreen& screen, fui::ListProps& props) {
  const int row = revealedIndex.load();
  if (row < 0 || row >= listCount() || !canSwipeDelete(row)) return;
  swipeReveal.index = static_cast<int16_t>(row);
  swipeReveal.action = ACTION_SWIPE_DELETE;
  swipeReveal.icon = fui::bitmapFromIcon(icon_trash_2_24);
  swipeReveal.width = static_cast<int16_t>(screen.theme().rowHeight + screen.theme().spaceSm * 2);
  props.reveal = &swipeReveal;
}

bool UiListActivity::handleSwipeDeleteInput() {
  // Kaft has no swipe actions: delete lives in the long-press sheet. No row is
  // ever revealed, so the rest of the swipe-to-delete code stays idle.
  if (!mappedInput.hasTouch() || UITheme::getInstance().isKaft()) return false;
  const int openRow = revealedIndex.load();
  if (openRow >= 0) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
        mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      closeSwipeDelete();
      return true;
    }
    int x = 0;
    int y = 0;
    if (mappedInput.wasScreenTapped(x, y)) {
      fui::Interaction hit;
      bool onDelete;
      {
        RenderLock lock(*this);
        onDelete = routingReady() && app.hitPublished(x, y, ACTION_SWIPE_DELETE, hit) && hit.value == openRow;
        if (!onDelete && routingReady())
          app.route(fui::InputSnapshot{.touchReleased = true, .touchX = -1, .touchY = -1});
      }
      if (!onDelete) {
        closeSwipeDelete();
        return true;
      }
    }
  }

  int x = 0;
  int y = 0;
  const auto swipe = mappedInput.wasSwipe(&x, &y);
  if (swipe == MappedInputManager::SwipeDir::Right && openRow >= 0) {
    UiAppHost::routeTouch(mappedInput, wantsTouchLongPress);
    closeSwipeDelete();
    return true;
  }
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    closeSwipeDelete();
    return false;
  }
  if (swipe != MappedInputManager::SwipeDir::Left) return false;

  fui::Interaction hit;
  {
    RenderLock lock(*this);
    if (!routingReady() || !app.hitPublished(x, y, ACTION_ROW, hit) || !canSwipeDelete(hit.value)) return false;
  }
  UiAppHost::routeTouch(mappedInput, wantsTouchLongPress);
  revealedIndex.store(hit.value);
  requestUpdate();
  return true;
}
#endif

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
#if FREEINK_CAP_TOUCH
  closeSwipeDelete();
#endif
  activeNav().requestSelection(index);
  requestUpdate();
}

void UiListActivity::loop() {
  if (handleCustomInput()) return;
#if FREEINK_CAP_TOUCH
  if (handleSwipeDeleteInput()) return;
#endif
  if (handleButtons()) return;
  if (routeListTouch()) return;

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
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, title,
                 nullptr, headerBackButton());
}

bool UiListActivity::headerBackButton() const {
  return navTab() == NavTabBar::Tab::None || GUI.tabRootsHaveBack();
}

bool UiListActivity::prepareThemedRows(fui::ListProps& props) { return prepareThemedRowList(renderer, props); }

// Themed rows: the shared drawThemedRowList keeps the hit rects, viewport and
// partial trailing row; this supplies the subclass's icons and subtitle wrap.
void UiListActivity::drawRows(UiScreen& screen, const fui::ListProps& props, const bool themed) {
  if (!themed) {
    screen.list(props);
    return;
  }
  ThemedRowOptions options;
  options.icon = [this](const int index) { return rowIcon(index); };
  options.trailingIcon = [this](const int index) { return rowTrailingIcon(index); };
  options.muted = [this](const int index) { return rowMuted(index); };
  options.valueMedium = [this](const int index) { return rowValueMedium(index); };
  options.child = [this](const int index) { return rowChild(index); };
  if (hasRowMarks()) options.mark = [this](const int index) { return rowMark(index); };
  options.cover = [this](const int index, const char*& path) { return rowCover(index, path); };
  options.squareCovers = squareCovers();
  options.lastDivider = lastRowDivider();
  options.subtitleLines = rowSubtitleLines();
  options.partialRow = themedPartialRow();
  drawThemedRows(screen, props, options);
}

void UiListActivity::drawThemedRows(UiScreen& screen, const fui::ListProps& props, const ThemedRowOptions& options) {
  rowPitch_ = drawThemedRowList(screen, renderer, props, options);
}

void UiListActivity::drawFooter() {
  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

int UiListActivity::listBottomInset() const {
  return UITheme::getInstance().getMetrics().buttonHintsHeight + navTabHeight();
}

void UiListActivity::render(RenderLock&&) {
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
  NavTabBar::draw(renderer, navTab());
#if CROSSPOINT_GRAY_UI_4TONE
  // Same list, moved view: a scroll step. Another tab or another list is not.
  const void* const navShown = &activeNav();
  const int top = activeNav().top;
  const int count = listCount();
  if (navShown == lastNav_ && count == lastCount_ && top != lastTop_) renderer.markScrollFrame();
  lastNav_ = navShown;
  lastTop_ = top;
  lastCount_ = count;
#endif
  const bool contact = app.touchActive();
  const bool clean = cleanNextRefresh;
  cleanNextRefresh = false;
  if (contact && !clean) {
    renderer.displayBufferQuick();
  } else {
    renderer.displayBuffer(clean ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
  }
}
