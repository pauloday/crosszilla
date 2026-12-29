#pragma once

#include <memory>
#include <string>
#include <vector>

#include "WikiSources.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/ListPager.h"
#include "components/theme/Theme.h"
#include "util/ButtonNavigator.h"

// The wiki's home screen: a search over the PocketWiki archives on the card, the dictionary and the books. From top to
// bottom it has the icon strip, the search line, a list, the strip of sources and the keyboard. The list shows the
// articles read last, what a search finds, or all of the source that is chosen in the strip. The last button of the
// strip lists the sources: a check mark says that the search goes through one, and a tap on its name chooses it.
class WikiActivity final : public KeyboardEntryActivity {
 public:
  // With `resume`, the article last read opens over this screen.
  WikiActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool resume);

  void onEnter() override;
  navstrip::Place place() const override { return navstrip::Place::Wiki; }
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  bool skipLoopDelay() override { return searching_; }

 protected:
  void drawAround() override;
  bool handleAround() override;
  void onBackButton() override;
  void onKeysMoved() override;

 private:
  // The buttons of the strip, from left to right.
  enum class Button : uint8_t { Wikipedia, Dictionary, Calculator, LastChosen, Sources };
  static constexpr int BUTTONS = 5;
  struct Row {
    std::string title;
    std::string sub;
    std::string right;
    int source = 0;  // in the list of sources
  };
  struct Layout {
    Rect list;
    Rect strip;  // empty on a landscape screen
    bool twoLines = false;
    int rows = 1;        // on a page
    bool paged = false;  // there are more, and the page line is under them
  };

  Layout layout() const;
  bool twoLines() const;
  int buttonSource(Button button) const;
  bool isOn(Button button) const;
  // Those the strip has now, in `out`.
  int buttons(Button (&out)[BUTTONS]) const;

  // The caller holds the render lock for these five.
  void fillPlaceholder();
  uint32_t listSize();
  void readRows();
  // To the page with this row; false when it is the one on screen.
  bool turnTo(int64_t row);
  // Lists what the typed text and the chosen source ask for, from the top.
  void list();

  void refresh();
  void select(int source);
  void showSources(bool shown);
  void press(Button button);
  void turn(int pages);
  void moveCursor(int delta);
  void activate(int row, bool onCheck);
  void openItem(WikiItem item);
  bool openArticle(int source, uint32_t article, uint32_t position);
  bool openWord(const std::string& word, const DictLocation& location);
  void openCalculator();
  bool openLastRead();
  void start(std::unique_ptr<Activity> screen);
  bool handleTap(int x, int y);
  bool handlePager();
  void drawRows(const Layout& at);
  void drawStrip(const Rect& strip);
  void drawEmpty(const Rect& area);

  const bool resume_;
  WikiSources sources_;
  int source_ = WikiSources::ALL;
  bool inSources_ = false;
  std::string searchBefore_;  // the text before the list of sources was opened
  std::string listed_;        // the text the list is for
  std::string seen_;          // the text on the last pass
  uint32_t typedAt_ = 0;
  bool searching_ = false;    // later words are still looked for
  uint32_t sizeBefore_ = 0;   // of the list, when that began

  uint32_t top_ = 0;
  uint32_t size_ = 0;
  int cursor_ = 0;  // the row that the buttons are on
  std::vector<Row> rows_;       // on screen
  std::vector<WikiItem> items_;  // the same, unless they are sources
  std::vector<int> listedSources_;

  Theme::LibraryHeaderLayout header_;
  ListPager pager_;
};
