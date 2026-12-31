#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "LocalStrip.h"
#include "WikiSources.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/ListPager.h"
#include "components/MaskIcon.h"
#include "components/theme/Theme.h"
#include "util/ButtonNavigator.h"

// The home screen of the local internet: a search over the mails, texts, saved sites, wikis, the dictionary and the
// books and the map on the card. From top to bottom it has the icon strip, the search line, a list, the bar of its parts
// (LocalStrip.h) and the keyboard. The list shows what is unread and the articles read last, what a search finds, or all
// of a source: Communication and Reference are several together. Sources lists them: a check mark says that the search
// goes through one, and a tap on its name chooses it. The keyboard is closed for what is read rather than searched, and
// beside the line of the mails and texts are the ways to write one and to get new ones.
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
  Entry entry() const override;

 private:
  using Button = localstrip::Button;
  struct Row {
    std::string title;
    std::string sub;
    std::string right;
    int source = 0;  // in the list of sources
    const MaskArt* icon = nullptr;
    bool unread = false;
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
  // The two icons between the search line and the clock; empty where there is none.
  Rect writeButton() const;
  Rect refreshButton() const;
  bool hasKeys() const;
  // Lists the chosen source with the keys open or closed as it has them.
  void showChosen();
  // The part of the strip that the chosen source is in.
  Button part() const;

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
  void openCalculator(const std::string& sum = {});
  void openConnections();
  bool openConversation(const std::string& name);
  void getMail();
  // Asks for something in steps, on a keyboard of its own.
  void ask(int step, const std::string& before, const char* title, const std::string& text, InputType type,
           std::function<void(const std::string&)> then);
  void askWhom();
  std::unique_ptr<Activity> chooseFrom();
  void askSubject(const std::string& address);
  bool writeMail(const std::string& address, const std::string& subject);
  void note(const char* text);
  bool openLastRead();
  // `keeps`: nothing in the list changes while the screen is open.
  void start(std::unique_ptr<Activity> screen, bool keeps = false);
  // The next part of the search.
  void searchOn();
  bool handleTap(int x, int y);
  bool handlePager();
  void drawRows(const Layout& at);
  void drawEmpty(const Rect& area);

  const bool resume_;
  WikiSources sources_;
  int source_ = WikiSources::ALL;
  bool inSources_ = false;
  std::string searchBefore_;  // the text before the list of sources was opened
  std::string listed_;        // the text the list is for
  std::string from_;          // the address that new mails go from
  std::string seen_;          // the text on the last pass
  uint32_t typedAt_ = 0;
  Button next_ = localstrip::NONE;  // tapped on the screen over this one
  bool searching_ = false;    // the slow part of the search is still going on
  uint32_t shownAt_ = 0;      // when the list was last drawn with what that found

  uint32_t top_ = 0;
  uint32_t size_ = 0;
  int cursor_ = 0;  // the row that the buttons are on
  std::vector<Row> rows_;       // on screen
  std::vector<WikiItem> items_;  // the same, unless they are sources
  std::vector<int> listedSources_;

  Theme::LibraryHeaderLayout header_;
  ListPager pager_;
};
