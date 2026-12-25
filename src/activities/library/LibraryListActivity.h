#pragma once

#include <LibraryIndexFile.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "activities/UiListActivity.h"
#include "components/OptionPopup.h"

// The Library: every indexed book on the card. The cover of the selected book is at the top, beside it the plus
// that adds books, the filters and the orders (by title, author or date), and under it the list. A tap on a row shows its
// cover, a tap on the cover opens the book.
//
// Only the visible window of rows is materialized per render (strings and
// ListItems for at most one page). It also keeps one uint16_t per book in the list.
class LibraryListActivity final : public UiListActivity {
 public:
  LibraryListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  navstrip::Place place() const override { return navstrip::Place::Books; }
  // With nothing opened yet there is nowhere to go back to.
  bool handleHomeGesture() override;
  void setCleanInitialRefresh(bool clean) { cleanNextRefresh = clean; }
  void onExit() override;
  void loop() override;
  void requestUpdate(bool immediate = false) override;
  bool restoreState(JsonObjectConst state) override;

 protected:
  std::string rowKey(int index) const override;
  int listCount() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  void onRowAction(const freeink::ui::ActionEvent& event) override;
  bool handleCustomInput() override;
  bool handleButtons() override;
  void drawChrome() override;
  // While the book sheet is up it owns the whole frame.
  void render(RenderLock&& lock) override;

 private:
  // Walk the card and write a fresh index. Blocking, with a popup: at ~70 books
  // it is well under a second, and it only runs when the index is missing or the
  // user asks.
  bool rebuildIndex();

  void openBookByPath(const std::string& path);
  // Everything that depends on the index, after it changed.
  void resetAfterRebuild();
  void clampSelection();
  void deleteBook(const std::string& path);
  void selectBook(const std::string& path);
  void choose(int option);  // a Theme::BookOption
  // Sub-screens act on button press, so a button still held when we resume must
  // not also act here. Records what to swallow on the next release.
  void swallowHeldReleases();

  void applyFilter();
  bool recordForRow(int entry, library::ClixRecord& record) const;
  bool pathForRow(int entry, std::string& path) const;
  void rowTextFor(int entry, std::string& title, std::string& author);

  // Materializes ListItems and their strings for the visible window only.
  void buildRows(UiScreen& screen);

  mutable library::LibraryIndexFile index;  // reading a row moves its place in the file
  // Takes the render lock: do not call while holding it.
  void closeIndex();

  // Records in the list, in its order.
  std::unique_ptr<uint16_t[]> filtered;
  uint16_t filteredCount = 0;
  bool filterFailed = false;

  // Visible-window row storage, reused across renders (buildRows). Bounded by
  // the densest page, never by the library.
  std::vector<freeink::ui::ListItem> winItems;
  struct WinRow {
    std::string path;
    std::string title;
    std::string author;
    char percent[8] = {};
  };
  std::vector<WinRow> winRows;

  // The cover of the selected book. A missing one is made on an idle loop pass, then the page is drawn again.
  void findCover();
  void makeCover();
  std::string coverBook;
  std::string coverThumb;  // empty: the book has no cover thumb
  bool coverThere = false;
  std::atomic<bool> coverWork{false};  // read by loop() unlocked
  // Set by requestUpdate(), cleared when a render starts: no thumb is made
  // while a frame is waiting to be drawn.
  std::atomic<bool> updateRequested{false};

  bool lockNextConfirmRelease = false;
  bool lockNextBackRelease = false;

  // The book sheet; owned here so it outlives the touch event that opened it.
  OptionPopup optionPopup;

  void openBookSheet(int entry);
  void showBookSheet(const std::string& path, const std::string& title, const std::string& author);
  void openBookDetails(const std::string& title, const std::string& author, const std::string& path);
  bool handleScreenTap();

  // Hit rects (render writes, loop reads, under RenderLock).
  Theme::LibraryHeaderLayout headerHits;
  Theme::BookPanelLayout panelHits;
};
