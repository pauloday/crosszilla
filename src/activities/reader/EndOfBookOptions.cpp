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
#include "components/theme/Theme.h"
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
  // The covers are drawn only in portrait; a landscape page offers just Home, so no hidden
  // cover can take the cursor or a Confirm.
  if (renderer.getScreenWidth() >= renderer.getScreenHeight()) {
    names.clear();
  }
  selector.store(0, std::memory_order_relaxed);
  // One-time app setup on the render task, before the first render/route. It always shows
  // the designed screen, which has its Home button even with no books to suggest.
  resetUi();
  app.on(ACTION_ROW, &EndOfBookOptions::onRowEvent, this);
  app.setScreen(&EndOfBookOptions::listScreen, this);
  buildRowItems();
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

bool EndOfBookOptions::menuActive() const { return isLoaded.load(std::memory_order_acquire); }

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
  // The screen is drawn in renderDesigned(); here the covers and Home button take taps.
  for (size_t i = 0; i < tapRectCount; ++i) {
    const Rect& r = tapRects[i];
    screen.frame().hit(fui::Rect{static_cast<int16_t>(r.x), static_cast<int16_t>(r.y), static_cast<int16_t>(r.width),
                                 static_cast<int16_t>(r.height)},
                       ACTION_ROW, static_cast<int16_t>(i), fui::InputTouch);
  }
}

// Figma "End of book" (479:24354, 479:24390, 479:24426): the finished mark with "Finished reading" and
// "On to the next one!", up to three of the next books as covers with their titles, and a bottom band
// with one full-width button. Hit rects: covers 0..n-1, then Home (index names.size()).
void EndOfBookOptions::renderDesigned(GfxRenderer& r) {
  const auto& metrics = UITheme::getMetrics();
  const auto D = [&](const int px) { return designToLogical(r, px); };
  const Rect content = UITheme::getContentArea(r);
  const int width = r.getScreenWidth();
  const int selected = selector.load(std::memory_order_relaxed);
  const bool cursor = !focusvis::hidden();
  tapRectCount = 0;
  for (auto& hit : tapRects) hit = Rect();

  // Battery and icon strip, as every screen has it.
  GUI.drawHeaderStatusRow(r);

  // Bottom band: one cell with the Home action, the same band as the Library's footer.
  const int footerH = GUI.segmentedFooterHeight(r);
  const int footerY = content.y + content.height - footerH;
  const char* labels[1] = {tr(STR_EOB_HOME)};
  Theme::SegmentedHeaderSpec footer;
  footer.labels = labels;
  footer.count = 1;
  footer.selected = 0;
  footer.focused = cursor && selected == static_cast<int>(names.size()) ? 0 : -1;
  Theme::SegmentedHeaderLayout footerHits;
  GUI.drawSegmentedFooter(r, Rect{0, footerY, width, footerH}, footer, footerHits);

  // Covers need the portrait layout; a landscape page keeps the message and the button.
  const bool covers = !names.empty() && r.getScreenWidth() < r.getScreenHeight();
  const int coversH = covers ? D(203) : 0;  // 139 cover + 8 + 40 text + 16
  const int top = D(48);                    // under the icon strip
  // Landscape has no room for the big mark: the two lines alone.
  const bool landscape = r.getScreenWidth() >= r.getScreenHeight();
  GUI.drawEmptyState(r, Rect{content.x, top, content.width, footerY - coversH - top},
                     landscape ? Theme::EmptyIcon::None : Theme::EmptyIcon::Finished, tr(STR_EOB_FINISHED_READING),
                     tr(STR_EOB_NEXT_ONE));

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
          themeGrayFill(r, x + d, coverY, w, line, Shade::TERTIARY);
          themeGrayFill(r, x + d, coverY + coverH - line, w, line, Shade::TERTIARY);
        }
        for (int d = 0; d < coverH; d += 2 * dash) {
          const int h = std::min(dash, coverH - d);
          themeGrayFill(r, x, coverY + d, line, h, Shade::TERTIARY);
          themeGrayFill(r, x + cellW - line, coverY + d, line, h, Shade::TERTIARY);
        }
        continue;
      }
      // No cover is made here: the end screen shows the gray placeholder until the book has one.
      bookCover(r, Rect(x, coverY, cellW, coverH), Theme::ListRowSpec::Cover::Missing, nullptr);
      const std::string title = r.truncatedText(kFont, rowLabels[i].c_str(), cellW, EpdFontFamily::BOLD);
      const int titleW = r.getTextWidth(kFont, title.c_str(), EpdFontFamily::BOLD);
      const int textY = coverY + coverH + D(8) + (lineH - r.getLineHeight(kFont)) / 2;
      r.drawText(kFont, x + (cellW - titleW) / 2, textY, title.c_str(), true, EpdFontFamily::BOLD);
      if (cursor && static_cast<int>(i) == selected) {
        const int m = D(4);
        r.drawRoundedRect(x - m, coverY - m, cellW + 2 * m, coverH + D(8) + 2 * lineH + 2 * m, std::max(1, D(2)), D(8),
                          true);
      }
      tapRects[i] = Rect(x, coverY, cellW, coverH + D(8) + 2 * lineH);
    }
  }
  // Home takes the index after the last cover (names.size()), as handleMenuInput expects.
  if (footerHits.count > 0) {
    tapRects[names.size()] = footerHits.segment[0];
    tapRectCount = names.size() + 1;
  }
  renderUi();
}

void EndOfBookOptions::render(GfxRenderer& renderer, const MappedInputManager& input) {
  const auto& metrics = UITheme::getMetrics();

  renderDesigned(renderer);
}
