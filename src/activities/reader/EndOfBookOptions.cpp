#include "EndOfBookOptions.h"

#include <BoardConfig.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <I18n.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "ReaderUtils.h"
// ReaderUtils.h pulls in ActivityManager.h, which only forward-declares Activity while holding
// std::unique_ptr<Activity> members. Destroying that unique_ptr needs the complete type, so the
// definition must be visible here.
#include "activities/Activity.h"
#include "components/FocusVisibility.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/themes/kaft/KaftTheme.h"
#include "fontIds.h"
#include "util/ButtonNavigator.h"
#include "util/NextBookFinder.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_ROW = 1;

// Display name without the file extension, mirroring the file browser rows
std::string displayName(const std::string& filename) {
  const auto pos = filename.rfind('.');
  return filename.substr(0, pos);
}
}  // namespace

EndOfBookOptions::EndOfBookOptions(GfxRenderer& renderer) : UiAppHost(renderer), renderer(renderer) {}

void EndOfBookOptions::loadOnce(const std::string& currentBookPath) {
  if (isLoaded.load(std::memory_order_acquire)) {
    return;
  }
  folder = FsHelpers::extractFolderPath(currentBookPath);
  names = NextBookFinder::findNextBooks(currentBookPath, MAX_SUGGESTIONS);
  // Kaft draws the covers only in portrait; a landscape page offers just Home, so no hidden
  // cover can take the cursor or a Confirm.
  if (GUI.hasRowList() && renderer.getScreenWidth() >= renderer.getScreenHeight()) {
    names.clear();
  }
  selector.store(0, std::memory_order_relaxed);
  if (!names.empty() || GUI.hasRowList()) {
    // One-time app setup on the render task, before the first render/route. Kaft always shows
    // the designed screen, which has its Home button even with no books to suggest.
    resetUi();
    app.on(ACTION_ROW, &EndOfBookOptions::onRowEvent, this);
    app.setScreen(&EndOfBookOptions::listScreen, this);
    buildRowItems();
  }
  // Release-publish so the main task, which gates all access on isLoaded, never
  // observes a partially built list (rowItems/rowLabels included)
  isLoaded.store(true, std::memory_order_release);
}

// Populates rowLabels/rowItems from names + the trailing "Home" row. Called
// once here since names never changes after loadOnce() completes.
void EndOfBookOptions::buildRowItems() {
  rowCount = 0;
  for (const auto& name : names) {
    if (rowCount >= MAX_ROWS) break;
    rowLabels[rowCount] = displayName(name);
    fui::ListItem item;
    item.label = rowLabels[rowCount].c_str();
    item.actionValue = static_cast<int16_t>(rowCount);
    rowItems[rowCount] = item;
    rowCount++;
  }
  if (rowCount < MAX_ROWS) {
    rowLabels[rowCount] = tr(STR_EOB_HOME);
    fui::ListItem item;
    item.label = rowLabels[rowCount].c_str();
    item.actionValue = static_cast<int16_t>(rowCount);
    rowItems[rowCount] = item;
    rowCount++;
  }
}

bool EndOfBookOptions::menuActive() const {
  return isLoaded.load(std::memory_order_acquire) && (!names.empty() || GUI.hasRowList());
}

std::string EndOfBookOptions::fullPath(const size_t index) const {
  if (index >= names.size()) {
    return {};
  }
  return folder == "/" ? "/" + names[index] : folder + "/" + names[index];
}

void EndOfBookOptions::onRowEvent(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<EndOfBookOptions*>(user);
  if (event.value < 0 || event.value > static_cast<int16_t>(self->names.size())) return;
  self->selector.store(event.value, std::memory_order_relaxed);
  // The tapped row leaves this screen (open book or home); a lingering flash
  // would gray an unrelated element on the next render.
  self->app.clearTapFlash();
  self->tappedRow = event.value;
}

EndOfBookOptions::Action EndOfBookOptions::handleMenuInput(const MappedInputManager& input, std::string* openPath) {
  // Touch goes through the FreeInkApp: render() registered the row hit rects;
  // route the snapshot and let onRowEvent record the tapped row.
  tappedRow = -1;
  const auto route = routeTouch(input);
  // cppcheck can't see that route() dispatches into onRowEvent (registered via
  // app.on(ACTION_ROW, ...)), which sets tappedRow, so it flags this as always false.
  // cppcheck-suppress knownConditionTrueFalse
  if (route && tappedRow >= 0) {
    if (tappedRow < static_cast<int>(names.size())) {
      if (openPath) {
        *openPath = fullPath(tappedRow);
      }
      return Action::OpenBook;
    }
    return Action::GoHome;  // "Home" row tapped
  }
  if (route.routed && app.invalidated()) {
    return Action::Redraw;
  }

  const int selectedIndex = selector.load(std::memory_order_relaxed);
  if (input.wasReleased(MappedInputManager::Button::Confirm)) {
    if (selectedIndex < static_cast<int>(names.size())) {
      if (openPath) {
        *openPath = fullPath(selectedIndex);
      }
      return Action::OpenBook;
    }
    return Action::GoHome;  // "Home" entry selected
  }

  // Short-press Back returns to the last page; a long press falls through to the
  // reader's own handler (file browser). Home is reached through the list's Home entry.
  if (input.wasReleased(MappedInputManager::Button::Back) && input.getHeldTime() < ReaderUtils::GO_HOME_MS) {
    return Action::LastPage;
  }

  // Selection movement on the standard list navigation buttons (side Up/Down plus front
  // Left/Right, orientation swap included). It follows the reader's page-turn semantics
  // (press-triggered by default, release-triggered when a long-press behavior is
  // configured, same rule as ReaderUtils::detectPageTurn). This matters on entry: with
  // press-triggered turns, the press that turned the final page already fired in the
  // reader, and its release must not double-fire into this menu.
  const bool usePress = SETTINGS.longPressButtonBehavior == CrossPointSettings::OFF;
  const auto triggered = [&](const MappedInputManager::Button button) {
    return usePress ? input.wasPressed(button) : input.wasReleased(button);
  };
  const int itemCount = static_cast<int>(names.size()) + 1;  // + "Home" entry
  if (triggered(MappedInputManager::Button::NavPrevious)) {
    selector.store(ButtonNavigator::previousIndex(selectedIndex, itemCount), std::memory_order_relaxed);
    return Action::Redraw;
  }
  if (triggered(MappedInputManager::Button::NavNext)) {
    selector.store(ButtonNavigator::nextIndex(selectedIndex, itemCount), std::memory_order_relaxed);
    return Action::Redraw;
  }
  return Action::None;
}

void EndOfBookOptions::listScreen(UiScreen& screen, void* user) {
  static_cast<EndOfBookOptions*>(user)->buildListScreen(screen);
}

void EndOfBookOptions::buildListScreen(UiScreen& screen) {
  if (GUI.hasRowList()) {
    // Kaft draws the screen itself in renderKaft(); here the covers and Home button take taps.
    for (size_t i = 0; i < kaftHitCount; ++i) {
      const Rect& r = kaftHits[i];
      screen.frame().hit(fui::Rect{static_cast<int16_t>(r.x), static_cast<int16_t>(r.y),
                                   static_cast<int16_t>(r.width), static_cast<int16_t>(r.height)},
                         ACTION_ROW, static_cast<int16_t>(i), fui::InputTouch);
    }
    return;
  }
  const auto& metrics = UITheme::getInstance().getMetrics();
  // Same layout math as render(): the list band starts under the title/subtitle it
  // draws, and stops above the button hints (the safe-area bottom edge).
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int titleY = safe.y + safe.height / 8;
  const int subtitleY = titleY + renderer.getLineHeight(UI_12_FONT_ID) + metrics.verticalSpacing;
  const int listTop = subtitleY + renderer.getLineHeight(UI_10_FONT_ID) + metrics.verticalSpacing * 2;
  screen.setContentMarginFromScreen(fui::Insets{
      static_cast<int16_t>(listTop), static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
      static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height) + metrics.verticalSpacing),
      static_cast<int16_t>(safe.x)});

  // rowLabels/rowItems were built once in loadOnce() (see buildRowItems())
  // and reused here on every repaint.
  fui::ListProps props;
  props.items = rowItems;
  props.count = static_cast<uint16_t>(rowCount);
  props.selectedIndex = static_cast<int16_t>(selector.load(std::memory_order_relaxed));
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in handleMenuInput()
  screen.list(props);
}

// Figma "End of book" (479:24354, 479:24390, 479:24426): the finished mark with "Finished reading" and
// "On to the next one!", up to three of the next books as covers with their titles, and a bottom band
// with one full-width button. Hit rects: covers 0..n-1, then Home (index names.size()).
void EndOfBookOptions::renderKaft(GfxRenderer& r) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto D = [&](const int px) { return designToLogical(r, px); };
  const Rect content = UITheme::getContentArea(r);
  const int width = r.getScreenWidth();
  const int selected = selector.load(std::memory_order_relaxed);
  const bool cursor = !focusvis::hidden();
  kaftHitCount = 0;
  for (auto& hit : kaftHits) hit = Rect();

  // Battery and icon strip, as every Kaft screen has it.
  // At HEADER_STATUS_TOP below the bezel offset, where every other Kaft screen has it.
  const int bandY = BoardConfig::ACTIVE.headerOffsetY + BaseTheme::HEADER_STATUS_TOP;
  GUI.drawHeaderStatusRow(r, fui::Rect{static_cast<int16_t>(content.x), static_cast<int16_t>(bandY),
                                       static_cast<int16_t>(content.width),
                                       static_cast<int16_t>(GUI.headerStatusRowStrip())});

  // Bottom band: one cell with the Home action, the same band as the Library's footer.
  const int footerH = GUI.segmentedFooterHeight(r);
  const int footerY = content.y + content.height - footerH;
  const char* labels[1] = {tr(STR_EOB_HOME)};
  BaseTheme::SegmentedHeaderSpec footer;
  footer.labels = labels;
  footer.count = 1;
  footer.selected = 0;
  footer.focused = cursor && selected == static_cast<int>(names.size()) ? 0 : -1;
  BaseTheme::SegmentedHeaderLayout footerHits;
  GUI.drawSegmentedFooter(r, Rect{0, footerY, width, footerH}, footer, footerHits);

  // Covers need the portrait layout; a landscape page keeps the message and the button.
  const bool covers = !names.empty() && r.getScreenWidth() < r.getScreenHeight();
  const int coversH = covers ? D(203) : 0;  // 139 cover + 8 + 40 text + 16
  const int top = D(48) + BoardConfig::ACTIVE.headerOffsetY;  // under the icon strip, which the bezel offset lowers
  // Landscape has no room for the big mark: the two lines alone.
  const bool landscape = r.getScreenWidth() >= r.getScreenHeight();
  GUI.drawEmptyState(r, Rect{content.x, top, content.width, footerY - coversH - top},
                     landscape ? BaseTheme::EmptyIcon::None : BaseTheme::EmptyIcon::Finished,
                     tr(STR_EOB_FINISHED_READING), tr(STR_EOB_NEXT_ONE));

  if (covers) {
    const int side = D(16);
    const int gap = D(16);
    const int cellW = (content.width - 2 * side - 2 * gap) / 3;
    const int coverH = cellW * 3 / 2;  // Figma 93 x 139
    const int coverY = footerY - coversH;
    constexpr int kFont = UI_10_FONT_ID;
    const int lineH = D(20);
    for (size_t i = 0; i < MAX_SUGGESTIONS; ++i) {
      const int x = content.x + side + static_cast<int>(i) * (cellW + gap);
      if (i >= names.size()) {
        // An empty slot: a dashed outline (Figma "Book Cover" placeholder).
        const int dash = D(4);
        const int line = std::max(1, D(1));
        for (int d = 0; d < cellW; d += 2 * dash) {
          const int w = std::min(dash, cellW - d);
          kaftGrayFill(r, x + d, coverY, w, line, KaftShade::TERTIARY);
          kaftGrayFill(r, x + d, coverY + coverH - line, w, line, KaftShade::TERTIARY);
        }
        for (int d = 0; d < coverH; d += 2 * dash) {
          const int h = std::min(dash, coverH - d);
          kaftGrayFill(r, x, coverY + d, line, h, KaftShade::TERTIARY);
          kaftGrayFill(r, x + cellW - line, coverY + d, line, h, KaftShade::TERTIARY);
        }
        continue;
      }
      // No cover is made here: the end screen shows the gray placeholder until the book has one.
      kaftBookCover(r, Rect(x, coverY, cellW, coverH), BaseTheme::ListRowSpec::Cover::Missing, nullptr);
      const std::string title = r.truncatedText(kFont, rowLabels[i].c_str(), cellW, EpdFontFamily::BOLD);
      const int titleW = r.getTextWidth(kFont, title.c_str(), EpdFontFamily::BOLD);
      const int textY = coverY + coverH + D(8) + (lineH - r.getLineHeight(kFont)) / 2;
      r.drawText(kFont, x + (cellW - titleW) / 2, textY, title.c_str(), true, EpdFontFamily::BOLD);
      if (cursor && static_cast<int>(i) == selected) {
        const int m = D(4);
        r.drawRoundedRect(x - m, coverY - m, cellW + 2 * m, coverH + D(8) + 2 * lineH + 2 * m, std::max(1, D(2)), D(8),
                          true);
      }
      kaftHits[i] = Rect(x, coverY, cellW, coverH + D(8) + 2 * lineH);
    }
  }
  // Home takes the index after the last cover (names.size()), as handleMenuInput expects.
  if (footerHits.count > 0) {
    kaftHits[names.size()] = footerHits.segment[0];
    kaftHitCount = names.size() + 1;
  }
  renderUi();
}

void EndOfBookOptions::render(GfxRenderer& renderer, const MappedInputManager& input) {
  const auto& metrics = UITheme::getInstance().getMetrics();

  if (GUI.hasRowList()) {
    renderKaft(renderer);
    return;
  }

  if (!menuActive()) {
    // No suggestions: the historical plain end screen. 3/8 of the screen height matches
    // the previous fixed position on the 480x800 panel and scales to other resolutions.
    renderer.drawCenteredText(UI_12_FONT_ID, renderer.getScreenHeight() * 3 / 8, tr(STR_END_OF_BOOK), true,
                              EpdFontFamily::BOLD);
    return;
  }

  // Suggestion menu: title, list (+ Home entry) and button hints. The hints are drawn at
  // the physical front buttons, which is a logical side/top edge in the rotated
  // orientations — lay out inside the safe area so nothing hides behind them. Vertical
  // positions derive from the safe-area height and font line heights so other panel
  // resolutions scale (review request on #2532).
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  const int titleY = safe.y + safe.height / 8;
  const int subtitleY = titleY + renderer.getLineHeight(UI_12_FONT_ID) + metrics.verticalSpacing;

  UITheme::drawCenteredText(renderer, safe, UI_12_FONT_ID, titleY, tr(STR_END_OF_BOOK), true, EpdFontFamily::BOLD);
  UITheme::drawCenteredText(renderer, safe, UI_10_FONT_ID, subtitleY, tr(STR_EOB_CONTINUE_WITH));

  // The list renders through the FreeInkApp so its rows register touch hit
  // rects; renderUi re-derives the device context, picking up any rotation
  // since construction (reader menu rotate).
  renderUi();

  const auto labels = input.mapLabels(tr(STR_BACK), tr(STR_OPEN), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
