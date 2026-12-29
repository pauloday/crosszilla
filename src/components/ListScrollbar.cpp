#include "ListScrollbar.h"

#include <GfxRenderer.h>
#include <Utf8.h>

#include <algorithm>
#include <cstdlib>
#include <string>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/RenderLock.h"
#include "components/DragLine.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/icons/uiIcons.h"
#include "fontIds.h"

namespace {
// Design px.
constexpr int WIDTH = 57;        // a column of the icon strip
constexpr int CHEVRON_CELL = 44;
constexpr int CHEVRON = 24;
constexpr int LINE_PAD = 2;      // between a chevron's cell and the line
constexpr int BAR = 6;           // thicker than the line that a drag fills in
constexpr int BAR_LEAST = 16;    // its least length
constexpr int LINE_LEAST = 60;   // a list with less room than this for the line has no chevrons
constexpr int LETTER_X = 46;     // their middle, from the left side of the column
constexpr int LETTER_STEP = 19;  // the least distance between two
constexpr int LETTER_REACH = 10; // a tap this near to a letter means it
constexpr int DRAG_LEAST = 12;   // a finger that moves less is a tap, as in DragLine
constexpr int LIST_LEAST = 45;   // the travel of a swipe (InputManager::TOUCH_SWIPE_MIN_PX)
constexpr int FONT = UI_10_FONT_ID;

int D(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

// Letters and ideographs, no digits, signs or spaces.
bool isLetter(const uint32_t cp) {
  if (cp < 0x80) return (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z');
  return cp >= 0xC0 && cp != 0xD7 && cp != 0xF7 && !(cp >= 0x2000 && cp < 0x2E80) && !(cp >= 0x3000 && cp < 0x3040) &&
         cp != 0xFFFD;
}
}  // namespace

void ListScrollbar::addLetter(Letters& letters, const int row, const std::string_view name) {
  char first[5] = {};
  name.copy(first, sizeof(first) - 1);
  const auto* at = reinterpret_cast<const unsigned char*>(first);
  const uint32_t cp = utf8NextCodepoint(&at);
  if (!isLetter(cp)) return;
  Letter letter;
  letter.row = row;
  *utf8AppendCodepoint(letter.text, utf8SmallCapsUpper(cp)) = '\0';
  if (!letters.empty() && std::string_view(letters.back().text) == letter.text) return;
  letters.push_back(letter);
}

int ListScrollbar::width(const GfxRenderer& r) { return D(r, WIDTH); }

int ListScrollbar::barTop(const int top) const {
  return line_.y + static_cast<int>(static_cast<int64_t>(line_.height - bar_) * top / std::max(1, most()));
}

int ListScrollbar::rowAt(const int y) const {
  return std::clamp(static_cast<int>(static_cast<int64_t>(y - line_.y) * count_ / std::max(1, line_.height)), 0, most());
}

// As themeSliderFill() has it.
int ListScrollbar::permille(const int y) const {
  return std::clamp((y - line_.y) * 1000 / std::max(1, line_.height), 0, 1000);
}

void ListScrollbar::draw(const GfxRenderer& r, const Rect& list, const int count, const int shown, const int top,
                         const Letters* letters) {
  count_ = 0;
  markCount_ = 0;
  if (shown <= 0 || count <= shown) return;
  count_ = count;
  shown_ = shown;
  top_ = std::clamp(top, 0, most());

  const int columnWidth = width(r);
  column_ = Rect(list.x + list.width - columnWidth, list.y, columnWidth, list.height);
  list_ = Rect(list.x, list.y, list.width - columnWidth, list.height);
  // The lines of the rows end before it; the one above the list does not.
  r.fillRect(column_.x, column_.y + D(r, 2), column_.width, column_.height - D(r, 2), false);

  int cell = D(r, CHEVRON_CELL);
  if (list.height - 2 * cell < D(r, LINE_LEAST)) cell = 0;
  up_ = Rect(column_.x, column_.y, column_.width, cell);
  down_ = Rect(column_.x, column_.y + column_.height - cell, column_.width, cell);
  const int middle = column_.x + column_.width / 2;
  if (cell > 0) {
    const int icon = D(r, CHEVRON);
    drawMaskArt(r, icon_k_chevron_up, UI_ICON_SRC, middle - icon / 2, up_.y + (cell - icon) / 2, icon, true);
    drawMaskArt(r, icon_k_chevron_down, UI_ICON_SRC, middle - icon / 2, down_.y + (cell - icon) / 2, icon, true);
    inputfeedback::target(r, up_);
    inputfeedback::target(r, down_);
  }

  const int pad = D(r, cell > 0 ? LINE_PAD : 8);
  const int thick = D(r, DOT_SMALL);
  line_ = Rect(middle - thick / 2, column_.y + cell + pad, thick, std::max(1, column_.height - 2 * (cell + pad)));
  themeDots(r, line_);
  bar_ = std::clamp(static_cast<int>(static_cast<int64_t>(line_.height) * shown_ / count_),
                    std::min(D(r, BAR_LEAST), line_.height), line_.height);
  const int bar = D(r, BAR);
  r.fillRoundedRect(line_.x + (thick - bar) / 2, barTop(top_), bar, bar_, bar / 2, Color::Black);
  dragline::knobDrawn(r, line_, permille(barTop(top_)));

  if (!letters) return;
  const int half = r.getLineHeight(FONT) / 2;
  int last = line_.y - D(r, LETTER_STEP);
  for (const Letter& letter : *letters) {
    if (markCount_ == MAX_MARKS) break;
    const int start = line_.y + static_cast<int>(static_cast<int64_t>(line_.height) * letter.row / count_);
    const int y = std::max(start, line_.y + D(r, 4));
    if (y - last < D(r, LETTER_STEP) || y > line_.y + line_.height) continue;
    r.drawText(FONT, column_.x + D(r, LETTER_X) - r.getTextWidth(FONT, letter.text) / 2, y - half, letter.text);
    marks_[markCount_++] = Mark{letter.row, y};
    last = y;
  }
}

void ListScrollbar::follow(const int y) {
  target_ = rowAt(y - hold_);
  // The fill goes under the bar: down to its end after the lift, or up to its top.
  dragline::moveTo(permille(barTop(target_) + (target_ > top_ ? bar_ : 0)));
}

int ListScrollbar::listTravel(const GfxRenderer& r, const MappedInputManager& input) {
  int x = 0;
  int y = 0;
  if (input.wasScreenTouchPressed(x, y)) {
    RenderLock lock;
    listDragged_ = false;
    listRows_ = 0;
    listLanded_ = count_ > 0 && contains(list_, x, y);
    if (!listLanded_) return 0;
    listX_ = x;
    listY_ = y;
    dragline::begin(r, line_, permille(barTop(top_)));
  }
  if (!listLanded_) return 0;
  listHeld_ = input.isScreenTouchHeld(x, y);
  if (!listHeld_) {
    listLanded_ = false;
    return 0;
  }
  const int dx = std::abs(x - listX_);
  const int dy = std::abs(y - listY_);
  const bool scrolls = dy >= D(r, LIST_LEAST) && dy > dx;
  if (scrolls) listDragged_ = true;
  return scrolls ? y - listY_ : 0;
}

void ListScrollbar::showListTarget(const int rows) {
  RenderLock lock;
  if (count_ == 0) return;
  const int target = std::clamp(top_ + rows, 0, most());
  listRows_ = target - top_;
  dragline::moveTo(permille(barTop(target) + (target > top_ ? bar_ : 0)));
}

bool ListScrollbar::handle(const GfxRenderer& r, const MappedInputManager& input, int& rows) {
  rows = 0;
  int x = 0;
  int y = 0;
  if (dragging_) {
    RenderLock lock;
    if (count_ == 0) {  // the list has changed under the finger
      dragging_ = false;
      return true;
    }
    if (input.isScreenTouchHeld(x, y)) {
      if (std::abs(y - landedY_) >= D(r, DRAG_LEAST)) moved_ = true;
      if (moved_) follow(y);
      return true;
    }
    dragging_ = false;
    if (!moved_) {
      hold_ = 0;
      target_ = rowAt(landedY_);
      int nearest = D(r, LETTER_REACH) + 1;
      for (int i = 0; i < markCount_; ++i) {
        const int distance = std::abs(marks_[i].y - landedY_);
        if (distance >= nearest) continue;
        nearest = distance;
        target_ = std::min(marks_[i].row, most());
      }
    }
    rows = target_ - top_;
    return true;
  }

  if (input.wasScreenTapped(x, y)) {
    RenderLock lock;
    if (count_ == 0 || !contains(column_, x, y)) return false;
    if (contains(up_, x, y)) {
      rows = -std::min(shown_, top_);
    } else if (contains(down_, x, y)) {
      rows = std::min(shown_, most() - top_);
    }
    haptic_feedback::touchAction();
    return true;
  }
  if (!input.wasScreenTouchPressed(x, y)) return false;
  RenderLock lock;
  if (count_ == 0 || !contains(column_, x, y) || contains(up_, x, y) || contains(down_, x, y)) return false;
  const int bar = barTop(top_);
  hold_ = y >= bar && y < bar + bar_ ? y - bar : 0;
  landedY_ = y;
  moved_ = false;
  target_ = top_;
  dragging_ = true;
  dragline::begin(r, line_, permille(bar));
  return true;
}
