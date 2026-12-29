#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "components/theme/Theme.h"

class GfxRenderer;
class MappedInputManager;

// The pages of a list: which row each starts at.
class ListPages {
 public:
  // `perPage` rows on every page.
  static ListPages even(int count, int perPage);
  // Where the pages start, from 0 up.
  static ListPages from(int count, std::vector<int> starts);

  int rows() const { return count_; }
  int count() const { return perPage_ > 0 ? std::max(1, (count_ + perPage_ - 1) / perPage_) : static_cast<int>(starts_.size()); }
  int start(int page) const { return perPage_ > 0 ? page * perPage_ : starts_[page]; }
  // One past the last row.
  int end(int page) const { return page + 1 < count() ? start(page + 1) : count_; }
  int of(int row) const;

 private:
  int count_ = 0;
  int perPage_ = 1;  // 0: starts_ has them
  std::vector<int> starts_;
};

// The page line at the foot of a list that has more than one page: a part of the line for each page, the page on screen
// solid and the others dotted, with a dot where one page ends and the next begins, under each part the letters its names
// start with, or its number, and at the ends an arrow to the page before and after. With more pages than fit, small dots
// at an end of the line stand for the others, and a tap on them or on the solid part opens a grid of all the letters
// (or numbers) over the rows, which goes to any page in one tap.
//
// The line of the settings has a part for each section, with its icon under it.
//
// A page is drawn at once and nothing moves, as e-paper has it.
class ListPager {
 public:
  // A letter and the first row it stands for.
  struct Letter {
    int row = 0;
    char text[5] = {};
  };
  using Letters = std::vector<Letter>;
  struct Section {
    int row = 0;  // the first
    UIIcon icon = UIIcon::None;
  };
  using Sections = std::vector<Section>;

  // Adds the first letter of `name` when it is another than that of the row before. Call it for all rows in order.
  // Names that start with a digit or a sign have none.
  static void addLetter(Letters& letters, int row, std::string_view name);

  static int height(const GfxRenderer& r);

  // Render task, or holding the render lock. A frame without the line calls hide().
  void hide() { shown_ = false; }
  void setPages(ListPages pages) { pages_ = std::move(pages); }
  const ListPages& pages() const { return pages_; }
  // Of the line, where it is not to be height(). Its parts stay in the middle.
  void setLineHeight(int height) { lineHeight_ = height; }
  int lineHeight(const GfxRenderer& r) const { return lineHeight_ > 0 ? lineHeight_ : height(r); }
  // Without them only the line shows which page this is, for a list of a few pages.
  void setNumbers(bool on) { numbers_ = on; }
  // Where the rows on screen start, for the next draw(): the grid covers whole ones.
  void setRowTops(std::vector<int> tops) { rowTops_ = std::move(tops); }
  // `page` of the pages set, in the last lineHeight() of `list`. The grid, when it is open, covers rows that are drawn.
  void draw(const GfxRenderer& r, const Rect& list, int page, const Letters* letters = nullptr,
            const Sections* sections = nullptr);

  // Loop task, before anything else takes a tap.
  enum class Touch : uint8_t {
    None,
    Redraw,  // the grid opened or closed
    Turn,    // to `row`
    Taken,   // nothing to do
  };
  Touch handle(const GfxRenderer& r, const MappedInputManager& input, int& row);
  // Loop task, for a swipe that nothing else has taken: to the page after or before.
  Touch swipe(const MappedInputManager& input, int& row);
  bool gridOpen() const { return gridOpen_; }
  void closeGrid() { gridOpen_ = false; }

 private:
  static constexpr int PARTS = 5;       // of the line, unless they are sections
  static constexpr int MAX_PARTS = 24;  // the pages of all sections
  struct Part {
    Rect hit;
    int page = 0;
  };
  // A letter or number of the grid, and the rows it is for.
  struct Target {
    std::string text;
    int row = 0;
    int end = 0;
  };

  void drawParts(const GfxRenderer& r, const Rect& line, const Letters* letters);
  void drawSections(const GfxRenderer& r, const Rect& line, const Sections& sections);
  void drawGrid(const GfxRenderer& r, const Rect& rows, const Letters* letters);
  Touch turn(int page, int& row) const;

  // Written by the render task, read by the loop task under the render lock.
  ListPages pages_;
  int lineHeight_ = 0;  // 0: height()
  bool numbers_ = true;
  bool shown_ = false;
  bool hasGrid_ = false;
  std::atomic<bool> gridOpen_{false};
  int page_ = 0;
  std::vector<int> rowTops_;
  Rect band_;
  Rect before_;
  Rect after_;
  Rect more_[2];  // the dots for the pages off the line
  Part parts_[MAX_PARTS];
  int partCount_ = 0;
  Rect grid_;
  std::vector<Part> cells_;
};
