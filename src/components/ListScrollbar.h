#pragma once

#include <cstdint>
#include <string_view>
#include <vector>

#include "components/theme/Theme.h"

class GfxRenderer;
class MappedInputManager;

// The scrollbar of a list, in a column of its own that lines up with the last icon of the strip: a dotted line with a
// bar on it as long as the part of the list on screen, a chevron at each end that turns a page, and to the right of the
// line the first letters of the names, each where it starts in the list.
//
// All of the column takes the finger. A tap goes to the letter or place under it. A drag shows where the bar will be, as
// a slider does (DragLine.h), and the list is drawn once, when the finger lifts.
class ListScrollbar {
 public:
  // A letter and the first row it stands for.
  struct Letter {
    int row = 0;
    char text[5] = {};
  };
  using Letters = std::vector<Letter>;

  // Adds the first letter of `name` when it is another than that of the row before. Call it for all rows in order.
  // Names that start with a digit or a sign have none.
  static void addLetter(Letters& letters, int row, std::string_view name);

  static int width(const GfxRenderer& r);
  // The rows keep this much less space to it than to the side of the screen, design px. It covers what is under it.
  static constexpr int ROW_OVERLAP = 12;

  // Render task, or holding the render lock. A frame without the bar calls hide().
  void hide() { count_ = 0; }
  // In the last columns of `list`, over what the rows have drawn there. `shown` rows from `top` on are on screen.
  void draw(const GfxRenderer& r, const Rect& list, int count, int shown, int top, const Letters* letters = nullptr);

  // Loop task: true when the finger is on the bar. `rows` is how far the list has to scroll, 0 while the finger is down.
  bool handle(const GfxRenderer& r, const MappedInputManager& input, int& rows);
  bool dragging() const { return dragging_; }

  // Loop task, on every pass that nothing else has taken: a finger that drags the list itself shows on the line where
  // the bar will be, as one on the bar does. True from when it is far enough until it lifts; `rows` then says how far
  // the list has to scroll. `rowsFor` gives the rows for a travel in pixels.
  bool draggingList() const { return listDragged_; }
  template <class RowsFor>
  bool dragList(const GfxRenderer& r, const MappedInputManager& input, const RowsFor& rowsFor, int& rows) {
    rows = 0;
    const int travel = listTravel(r, input);
    if (!listDragged_) return false;
    if (listHeld_) {
      showListTarget(travel == 0 ? 0 : travel < 0 ? rowsFor(-travel) : -rowsFor(travel));
      return true;
    }
    listDragged_ = false;
    rows = listRows_;
    return true;
  }

 private:
  struct Mark {
    int row = 0;
    int y = 0;  // its middle
  };
  static constexpr int MAX_MARKS = 32;

  int most() const { return count_ - shown_; }  // the last row that can be at the top
  int barTop(int top) const;
  int rowAt(int y) const;
  int permille(int y) const;
  void follow(int y);
  // How far the finger dragged the list, 0 where that is no scroll. Keeps the two flags below.
  int listTravel(const GfxRenderer& r, const MappedInputManager& input);
  void showListTarget(int rows);

  // Written by draw(), read by the loop task under the render lock.
  Rect list_;  // without the column
  Rect column_;
  Rect up_;
  Rect down_;
  Rect line_;
  int bar_ = 0;  // its length
  int count_ = 0;
  int shown_ = 0;
  int top_ = 0;
  Mark marks_[MAX_MARKS];
  int markCount_ = 0;

  // Loop task.
  bool dragging_ = false;
  bool moved_ = false;
  int landedY_ = 0;
  int hold_ = 0;  // from the top of the bar to the finger, when it landed on the bar
  int target_ = 0;
  bool listLanded_ = false;   // on the list, not on the bar
  bool listDragged_ = false;  // and went up or down
  bool listHeld_ = false;
  int listX_ = 0;
  int listY_ = 0;
  int listRows_ = 0;
};
