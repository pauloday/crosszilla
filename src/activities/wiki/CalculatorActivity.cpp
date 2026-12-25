#include "CalculatorActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "activities/ActivityManager.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "fontIds.h"

namespace {
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr auto REGULAR = EpdFontFamily::REGULAR;
constexpr uint32_t PAUSE_MS = 900;

// Design px, the middles of the lines from the top of the screen.
constexpr int SIDE = 16;
constexpr int BEFORE_Y = 123;
constexpr int BEFORE_LINE = 26;
constexpr int DIVIDER_Y = 172;
constexpr int SUM_Y = 199;
constexpr int RESULT_Y = 237;
constexpr int KEYS_TOP = 272;
constexpr int ICON = 24;

constexpr int COLUMNS = 4;
constexpr int ROWS = 5;
struct Key {
  char press;  // as Calculator::press() takes it
  const char* label;
};
constexpr Key KEYS[ROWS][COLUMNS] = {{{'c', "C"}, {'p', "( )"}, {'%', "%"}, {'/', "÷"}},
                                     {{'7', "7"}, {'8', "8"}, {'9', "9"}, {'*', "×"}},
                                     {{'4', "4"}, {'5', "5"}, {'6', "6"}, {'-', "−"}},
                                     {{'1', "1"}, {'2', "2"}, {'3', "3"}, {'+', "+"}},
                                     {{'0', "0"}, {'.', "."}, {'b', nullptr}, {'=', "="}}};
}  // namespace

void CalculatorActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

Rect CalculatorActivity::key(const int column, const int row) const {
  const int top = designToLogical(renderer, KEYS_TOP);
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight() - top;
  const int x = width * column / COLUMNS;
  const int y = top + height * row / ROWS;
  return Rect(x, y, width * (column + 1) / COLUMNS - x, top + height * (row + 1) / ROWS - y);
}

void CalculatorActivity::press(const char key) {
  {
    RenderLock lock(*this);
    // A sum that is done goes up when the next one begins.
    if (calculator_.finished() && key != '=' && key != 'b') {
      before_[0] = std::move(before_[1]);
      before_[1] = calculator_.sum() + " = " + calculator_.result();
    }
    calculator_.press(key);
    quick_ = true;
  }
  pressedAt_ = millis();
  requestUpdate();
}

void CalculatorActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
    return;
  }
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTouchPressed(x, y)) renderer.powerUpSoon();
  if (!mappedInput.wasScreenTapped(x, y)) {
    if (settle_ && millis() - pressedAt_ >= PAUSE_MS && !mappedInput.isScreenTouchHeld(x, y)) {
      settle_ = false;
      requestUpdate();
    }
    return;
  }
  Theme::LibraryHeaderLayout header;
  {
    RenderLock lock(*this);
    header = header_;
  }
  navstrip::Place place;
  if (header.placeAt(x, y, place)) {
    haptic_feedback::touchAction();
    if (place == navstrip::Place::Wiki) {
      finish();
    } else {
      activityManager.goToPlace(place);
    }
    return;
  }
  const int top = designToLogical(renderer, KEYS_TOP);
  if (y < top) return;
  haptic_feedback::touchAction();
  const int column = std::clamp(x * COLUMNS / renderer.getScreenWidth(), 0, COLUMNS - 1);
  const int row = std::clamp((y - top) * ROWS / (renderer.getScreenHeight() - top), 0, ROWS - 1);
  press(KEYS[row][column].press);
}

void CalculatorActivity::drawSums() {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int right = renderer.getScreenWidth() - D(SIDE);
  const int width = right - D(SIDE);
  const auto line = [&](const std::string& text, const int font, const EpdFontFamily::Style style, const int middle,
                        const bool left = false) {
    if (text.empty()) return;
    if (left) {
      // Left-aligned history: the end of a long sum gives way.
      std::string shown = text;
      while (!shown.empty() && renderer.getTextWidth(font, shown.c_str(), style) > width) {
        const size_t at = shown.find_last_of(" )");
        shown.resize(at == std::string::npos ? shown.size() - 1 : at);
      }
      renderer.drawText(font, D(SIDE), D(middle) - renderer.getLineHeight(font) / 2, shown.c_str(), true, style);
      return;
    }
    // The end of a long sum is where it is typed: the start gives way.
    size_t from = 0;
    while (renderer.getTextWidth(font, text.c_str() + from, style) > width && from < text.size()) {
      from = text.find_first_of(" (", from + 1);
      if (from == std::string::npos) from = text.size();
    }
    const char* const shown = text.c_str() + from;
    renderer.drawText(font, right - renderer.getTextWidth(font, shown, style),
                      D(middle) - renderer.getLineHeight(font) / 2, shown, true, style);
  };
  for (int i = 0; i < BEFORE; ++i) line(before_[i], UI_10_FONT_ID, REGULAR, BEFORE_Y + i * BEFORE_LINE, true);
  themeDottedHLine(renderer, D(SIDE), D(DIVIDER_Y), width, D(1));
  line(calculator_.sum(), UI_KEY_FONT_ID, REGULAR, SUM_Y);
  const std::string result = calculator_.result();
  if (result.empty()) {
    line(tr(STR_CALCULATOR_ERROR), UI_KEY_FONT_ID, REGULAR, RESULT_Y);
  } else {
    const bool fits = renderer.getTextWidth(UI_RESULT_FONT_ID, result.c_str(), BOLD) <= width;
    line(result, fits ? UI_RESULT_FONT_ID : UI_KEYBOARD_FONT_ID, BOLD, RESULT_Y);
  }
}

void CalculatorActivity::drawKeys() {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  constexpr int FONT = UI_KEYBOARD_FONT_ID;
  themeDottedHLine(renderer, 0, D(KEYS_TOP), renderer.getScreenWidth(), D(1));
  for (int row = 0; row < ROWS; ++row) {
    for (int column = 0; column < COLUMNS; ++column) {
      const Key& what = KEYS[row][column];
      const Rect cell = key(column, row);
      const int x = cell.x + cell.width / 2;
      const int y = cell.y + cell.height / 2;
      if (what.label) {
        const auto style = column == COLUMNS - 1 || row == 0 ? BOLD : REGULAR;
        renderer.drawText(FONT, x - renderer.getTextWidth(FONT, what.label, style) / 2,
                          y - renderer.getLineHeight(FONT) / 2, what.label, true, style);
      } else {
        drawMaskArt(renderer, icon_k_backspace, UI_ICON_SRC, x - D(ICON) / 2, y - D(ICON) / 2, D(ICON), true);
      }
      inputfeedback::target(renderer, cell);
    }
  }
}

void CalculatorActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const auto& metrics = UITheme::getMetrics();
  GUI.drawLibraryHeader(renderer,
                        Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/false, navstrip::Place::Wiki, header_, /*battery=*/true);
  drawSums();
  drawKeys();
  if (quick_) {
    quick_ = false;
    settle_ = true;
    renderer.displayBufferQuick();
  } else {
    renderer.displayBuffer();
  }
}

void CalculatorActivity::saveState(const JsonObject state) const {
  state["sum"] = calculator_.typed();
  state["finished"] = calculator_.finished();
  const JsonArray before = state["before"].to<JsonArray>();
  for (const std::string& sum : before_) before.add(sum);
}

bool CalculatorActivity::restoreState(const JsonObjectConst state) {
  RenderLock lock(*this);
  calculator_.restore(state["sum"] | "", state["finished"] | false);
  for (int i = 0; i < BEFORE; ++i) before_[i] = state["before"][i] | "";
  return true;
}
