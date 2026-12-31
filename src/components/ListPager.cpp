#include "ListPager.h"

#include <GfxRenderer.h>
#include <Utf8.h>

#include <algorithm>
#include <string>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "activities/RenderLock.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "fontIds.h"

namespace {
// Design px.
constexpr int HEIGHT = 47;
constexpr int LINE_Y = 13;       // the middle of the line, from the top
constexpr int LABEL_Y = 32;      // the middle of what is under it
constexpr int ARROW_CELL = 44;   // from the side of the list to the end of the line
constexpr int ARROW_X = 19;      // its middle
constexpr int ARROW = 24;
constexpr int DOT_STEP = 7;      // as in the status line of a book
constexpr int MORE_DOTS = 3;
constexpr int PAGE_DOT = 5;      // where a page of a section ends
constexpr int SECTION_ICON = 22;
constexpr int LABEL_GAP = 4;     // the least room between two labels
constexpr int GRID_CELL_W = 46;
constexpr int GRID_CELL_H = 40;  // four rows, for all letters, fit over the three books of the books screen
constexpr int GRID_COLUMNS = 7;  // and more on a wide screen
constexpr int NUMBER_ROWS = 6;   // of page numbers; with more pages it goes in steps
constexpr int FONT = UI_10_FONT_ID;
constexpr int GRID_FONT = UI_SECTION_FONT_ID;
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr auto REGULAR = EpdFontFamily::REGULAR;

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

void dot(const GfxRenderer& r, const int x, const int y, const int size) {
  r.fillRoundedRect(x - size / 2, y - size / 2, size, size, size / 2, Color::Black);
}

// One part of the line, without the dots at its ends.
void drawPart(const GfxRenderer& r, const int from, const int to, const int y, const bool current) {
  const int small = D(r, DOT_SMALL);
  if (current) {
    r.fillRect(from, y - small / 2, to - from, small, true);
    return;
  }
  const int gaps = std::max(1, (to - from) / D(r, DOT_STEP));
  for (int k = 1; k < gaps; ++k) dot(r, from + (to - from) * k / gaps, y, small);
}

// So that dots of all sizes have the same middle.
int dotSize(const GfxRenderer& r, const int px) {
  const int size = D(r, px);
  return size + ((size - D(r, DOT_SMALL)) & 1);
}

// Where what is on the line starts, in a line that is higher than it.
int contentTop(const GfxRenderer& r, const Rect& line) { return line.y + (line.height - D(r, HEIGHT)) / 2; }

// The letter of the row, or a sign for the names that start with none.
const char* letterOf(const ListPager::Letters& letters, const int row) {
  const char* text = "#";
  for (const auto& letter : letters) {
    if (letter.row > row) break;
    text = letter.text;
  }
  return text;
}
}  // namespace

ListPages ListPages::even(const int count, const int perPage) {
  ListPages pages;
  pages.count_ = count;
  pages.perPage_ = std::max(1, perPage);
  return pages;
}

ListPages ListPages::from(const int count, std::vector<int> starts) {
  if (starts.empty()) return even(count, count);
  ListPages pages;
  pages.count_ = count;
  pages.perPage_ = 0;
  pages.starts_ = std::move(starts);
  return pages;
}

int ListPages::of(const int row) const {
  if (row <= 0) return 0;
  if (perPage_ > 0) return std::min(row / perPage_, count() - 1);
  return static_cast<int>(std::upper_bound(starts_.begin() + 1, starts_.end(), row) - starts_.begin()) - 1;
}

void ListPager::addLetter(Letters& letters, const int row, const std::string_view name) {
  // Books without an author are after the last letter.
  if (name.empty()) {
    if (!letters.empty() && std::string_view(letters.back().text) != "#") letters.push_back(Letter{row, "#"});
    return;
  }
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

int ListPager::height(const GfxRenderer& r) { return D(r, HEIGHT); }

void ListPager::draw(const GfxRenderer& r, const Rect& list, const int page, const Letters* letters,
                     const Sections* sections) {
  shown_ = true;
  page_ = std::clamp(page, 0, pages_.count() - 1);
  const int height = std::min(lineHeight(r), list.height);
  band_ = Rect(list.x, list.y + list.height - height, list.width, height);
  r.fillRect(band_.x, band_.y, band_.width, band_.height, false);
  themeDottedHLine(r, band_.x, band_.y, band_.width, D(r, 1));

  const int cell = D(r, ARROW_CELL);
  before_ = after_ = Rect();
  const auto arrow = [&](const MaskArt& art, const int middle) {
    const int size = D(r, ARROW);
    drawMaskArt(r, art, UI_ICON_SRC, middle - size / 2, band_.y + (band_.height - size) / 2, size, true);
  };
  if (page_ > 0) {
    before_ = Rect(band_.x, band_.y, cell, band_.height);
    arrow(icon_k_chevron_left, band_.x + D(r, ARROW_X));
    inputfeedback::target(r, before_);
  }
  if (page_ + 1 < pages_.count()) {
    after_ = Rect(band_.x + band_.width - cell, band_.y, cell, band_.height);
    arrow(icon_k_chevron_right, band_.x + band_.width - D(r, ARROW_X));
    inputfeedback::target(r, after_);
  }

  partCount_ = 0;
  hasGrid_ = false;
  more_[0] = more_[1] = Rect();
  const Rect line(band_.x + cell, band_.y, band_.width - 2 * cell, band_.height);
  if (sections && !sections->empty()) {
    drawSections(r, line, *sections);
  } else {
    drawParts(r, line, letters && !letters->empty() ? letters : nullptr);
  }
  if (!hasGrid_) gridOpen_ = false;
  if (gridOpen_) {
    drawGrid(r, Rect(list.x, list.y, list.width, list.height - height), letters && !letters->empty() ? letters : nullptr);
  }
}

void ListPager::drawParts(const GfxRenderer& r, const Rect& line, const Letters* letters) {
  const int count = pages_.count();
  const int shown = std::min(PARTS, count);
  const int first = std::clamp(page_ - PARTS / 2, 0, count - shown);
  hasGrid_ = count > PARTS;
  const int small = D(r, DOT_SMALL);
  const int big = dotSize(r, DOT_MEDIUM);
  const int step = D(r, DOT_STEP);
  const bool labels = letters || numbers_;
  const int y = labels ? contentTop(r, line) + D(r, LINE_Y) : line.y + line.height / 2;
  int from = line.x + big / 2;
  int to = line.x + line.width - big / 2;
  if (first > 0) {
    for (int i = 0; i < MORE_DOTS; ++i) dot(r, line.x + small / 2 + i * step, y, small);
    from += MORE_DOTS * step;
    more_[0] = Rect(line.x, line.y, from - line.x, line.height);
  }
  if (first + shown < count) {
    for (int i = 0; i < MORE_DOTS; ++i) dot(r, line.x + line.width - small / 2 - i * step, y, small);
    to -= MORE_DOTS * step;
    more_[1] = Rect(to, line.y, line.x + line.width - to, line.height);
  }

  const auto partX = [&](const int i) { return from + (to - from) * i / shown; };
  const auto label = [&](const int page) {
    if (!letters) return std::to_string(page + 1);
    const std::string low = letterOf(*letters, pages_.start(page));
    const std::string high = letterOf(*letters, pages_.end(page) - 1);
    return low == high ? low : low + "\xE2\x80\x93" + high;
  };
  dot(r, from, y, big);
  int taken[2] = {};  // by the label of this page, which has the first right to its room
  for (const bool current : {true, false}) {
    int last = line.x - D(r, ARROW_CELL);
    for (int i = 0; i < shown; ++i) {
      const int page = first + i;
      if ((page == page_) != current) continue;
      const int x = partX(i);
      const int next = partX(i + 1);
      drawPart(r, x, next, y, current);
      dot(r, next, y, big);
      const Rect hit(x, line.y, next - x, line.height);
      parts_[partCount_++] = Part{hit, page};
      inputfeedback::target(r, hit);
      if (!labels) continue;
      const std::string text = label(page);
      const auto style = current ? BOLD : REGULAR;
      const int width = r.getTextWidth(FONT, text.c_str(), style);
      const int left = (x + next - width) / 2;
      const int gap = D(r, LABEL_GAP);
      if (current) {
        taken[0] = left;
        taken[1] = left + width;
      } else if (left < last + gap || (left < taken[1] + gap && left + width > taken[0] - gap)) {
        continue;
      }
      last = current ? last : left + width;
      r.drawText(FONT, left, contentTop(r, line) + D(r, LABEL_Y) - r.getLineHeight(FONT) / 2, text.c_str(), true, style);
    }
  }
}

void ListPager::drawSections(const GfxRenderer& r, const Rect& line, const Sections& sections) {
  const int count = static_cast<int>(sections.size());
  const int big = dotSize(r, DOT_MEDIUM);
  const int y = contentTop(r, line) + D(r, LINE_Y);
  const int from = line.x + big / 2;
  const int to = line.x + line.width - big / 2;
  for (int s = 0; s < count; ++s) {
    const int x = from + (to - from) * s / count;
    const int next = from + (to - from) * (s + 1) / count;
    const int firstPage = pages_.of(sections[s].row);
    const int pages = (s + 1 < count ? pages_.of(sections[s + 1].row) : pages_.count()) - firstPage;
    for (int p = 0; p < pages; ++p) {
      const int start = x + (next - x) * p / pages;
      drawPart(r, start, x + (next - x) * (p + 1) / pages, y, firstPage + p == page_);
      if (p > 0) dot(r, start, y, dotSize(r, PAGE_DOT));
    }
    dot(r, x, y, big);
    dot(r, next, y, big);
    const int size = D(r, SECTION_ICON);
    GUI.drawInkIcon(r, sections[s].icon, (x + next - size) / 2, contentTop(r, line) + D(r, LABEL_Y) - size / 2, size);
    // A tap goes to the section, and in the section that is open to its next page.
    if (partCount_ == MAX_PARTS) continue;
    const bool open = page_ >= firstPage && page_ < firstPage + pages;
    const Rect hit(x, line.y, next - x, line.height);
    parts_[partCount_++] = Part{hit, open && pages > 0 ? firstPage + (page_ - firstPage + 1) % pages : firstPage};
    inputfeedback::target(r, hit);
  }
}

void ListPager::drawGrid(const GfxRenderer& r, const Rect& rows, const Letters* letters) {
  const int columns = std::max(GRID_COLUMNS, rows.width / D(r, GRID_CELL_W));
  const int most = std::max(1, rows.height / D(r, GRID_CELL_H));
  std::vector<Target> targets;
  if (letters) {
    // Only what is there. A letter that comes twice goes to where it is first.
    if (letters->front().row > 0) targets.push_back(Target{"#", 0, 0});
    for (const auto& letter : *letters) {
      if (std::any_of(targets.begin(), targets.end(), [&](const Target& t) { return t.text == letter.text; })) continue;
      targets.push_back(Target{letter.text, letter.row, 0});
    }
    const size_t room = static_cast<size_t>(columns * most);
    if (targets.size() > room) {
      std::vector<Target> some;
      for (size_t i = 0; i < room; ++i) some.push_back(targets[i * targets.size() / room]);
      targets.swap(some);
    }
  } else {
    const int count = pages_.count();
    const int room = columns * std::min(most, NUMBER_ROWS);
    int step = 1;
    for (int unit = 1; 1 + count / step > room; unit *= 10) {
      for (const int times : {1, 2, 5}) {
        step = unit * times;
        if (1 + count / step <= room) break;
      }
    }
    targets.push_back(Target{"1", 0, pages_.end(0)});
    for (int page = step == 1 ? 2 : step; page <= count; page += step) {
      targets.push_back(Target{std::to_string(page), pages_.start(page - 1), pages_.end(page - 1)});
    }
  }
  const int count = static_cast<int>(targets.size());
  for (int i = 0; letters && i < count; ++i) targets[i].end = i + 1 < count ? targets[i + 1].row : pages_.rows();

  const int lines = (count + columns - 1) / columns;
  // It covers whole rows of the list.
  int from = rows.y;
  const int least = rows.y + rows.height - D(r, GRID_CELL_H) * lines - D(r, 4);
  for (const int top : rowTops_) {
    if (top <= least) from = std::max(from, top);
  }
  grid_ = Rect(rows.x, from, rows.width, rows.y + rows.height - from);
  inputfeedback::coverTargets(grid_);
  r.fillRect(grid_.x, grid_.y, grid_.width, grid_.height, false);
  // On the line under the row above, where there is one.
  themeDottedHLine(r, grid_.x, grid_.y - D(r, 1), grid_.width, D(r, 1));
  const int font = targets.back().text.size() > 3 && !letters ? FONT : GRID_FONT;
  const int side = D(r, 8);
  const int width = grid_.width - 2 * side;
  const int top = grid_.y + D(r, 2);
  const int pageStart = pages_.start(page_);
  const int pageEnd = pages_.end(page_);
  cells_.clear();
  for (int i = 0; i < count; ++i) {
    const int column = i % columns;
    const int x = grid_.x + side + width * column / columns;
    const int cellHeight = (grid_.height - D(r, 4)) / lines;
    const Rect cell(x, top + i / columns * cellHeight, grid_.x + side + width * (column + 1) / columns - x, cellHeight);
    const Target& target = targets[i];
    const bool current = target.row < pageEnd && target.end > pageStart;
    const auto style = current ? BOLD : REGULAR;
    const int textWidth = r.getTextWidth(font, target.text.c_str(), style);
    r.drawText(font, cell.x + (cell.width - textWidth) / 2, cell.y + (cell.height - r.getLineHeight(font)) / 2,
               target.text.c_str(), true, style);
    if (current) themeUnderline(r, cell, textWidth);
    cells_.push_back(Part{cell, pages_.of(target.row)});
    inputfeedback::target(r, cell);
  }
}

ListPager::Touch ListPager::turn(const int page, int& row) const {
  if (page < 0 || page >= pages_.count() || page == page_) return Touch::Taken;
  row = pages_.start(page);
  return Touch::Turn;
}

ListPager::Touch ListPager::handle(const GfxRenderer& r, const MappedInputManager& input, int& row) {
  int x = 0;
  int y = 0;
  const bool tapped = input.wasScreenTapped(x, y);
  const bool back = !tapped && gridOpen_ && input.wasReleased(MappedInputManager::Button::Back);
  if (!tapped && !back) return Touch::None;
  RenderLock lock;
  if (!shown_) return Touch::None;
  if (back) {
    gridOpen_ = false;
    return Touch::Redraw;
  }

  const bool wasOpen = gridOpen_;
  const auto go = [&](const int page) {
    const Touch touch = turn(page, row);
    if (touch == Touch::Turn || wasOpen) haptic_feedback::touchAction();
    gridOpen_ = false;
    return touch == Touch::Taken && wasOpen ? Touch::Redraw : touch;
  };
  if (wasOpen && contains(grid_, x, y)) {
    for (const Part& cell : cells_) {
      if (contains(cell.hit, x, y)) return go(cell.page);
    }
    return Touch::Taken;
  }
  if (!contains(band_, x, y)) {
    if (!wasOpen) return Touch::None;
    gridOpen_ = false;  // a tap anywhere else puts it away
    return Touch::Redraw;
  }
  if (contains(before_, x, y)) return go(page_ - 1);
  if (contains(after_, x, y)) return go(page_ + 1);
  const bool more = contains(more_[0], x, y) || contains(more_[1], x, y);
  for (int i = 0; i < partCount_; ++i) {
    if (contains(parts_[i].hit, x, y) && parts_[i].page != page_) return go(parts_[i].page);
    if (contains(parts_[i].hit, x, y) && !hasGrid_) return Touch::Taken;
  }
  if (!hasGrid_ || (!more && (x < parts_[0].hit.x || x >= parts_[0].hit.x + parts_[0].hit.width))) return go(page_);
  haptic_feedback::touchAction();
  gridOpen_ = !gridOpen_;
  return Touch::Redraw;
}

ListPager::Touch ListPager::swipe(const MappedInputManager& input, int& row) {
  using Dir = MappedInputManager::SwipeDir;
  const Dir dir = input.wasSwipe();
  if (dir == Dir::None) return Touch::None;
  RenderLock lock;
  if (!shown_) return Touch::None;
  const bool wasOpen = gridOpen_.exchange(false);
  const Touch touch = turn(page_ + (dir == Dir::Left || dir == Dir::Up ? 1 : -1), row);
  return touch == Touch::Taken && wasOpen ? Touch::Redraw : touch;
}
