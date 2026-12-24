#pragma once

#include <LibraryIndexFile.h>

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "RecentBooksStore.h"
#include "activities/UiListActivity.h"
#include "components/FloatingButton.h"
#include "components/OptionPopup.h"

// The Library: every indexed book on the card, on three shelves. Reading is a
// carousel of recent books that the theme draws; Unread and Finished are a list
// or a grid of covers, in title order. The icon strip is at the top and the
// shelves are picked in the band at the bottom.
//
// Only the visible window of rows is materialized per render (strings and
// ListItems for at most one page). A list shelf also keeps one uint16_t per
// book on it.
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
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;

 protected:
  std::string rowKey(int index) const override;
  int listCount() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  // Each shelf keeps its own selection and place.
  freeink::ui::ListNav& activeNav() override { return shelfNavs[static_cast<size_t>(activeTabIndex)]; }
  Theme::ListRowSpec::Cover rowCover(int index, const char*& path) const override;
  uint8_t rowSubtitleLines() const override { return 1; }
  // The grid moves by whole rows of covers.
  int swipeRows(int travel) override;
  bool handleCustomInput() override;
  bool handleButtons() override;
  void drawChrome() override;
  void drawFooter() override;
  // While the book sheet is up it owns the whole frame.
  void render(RenderLock&& lock) override;

 private:
  static constexpr int SHELVES = 3;

  // Walk the card and write a fresh index. Blocking, with a popup: at ~70 books
  // it is well under a second, and it only runs when the index is missing or the
  // user asks.
  bool rebuildIndex();

  void openBookByPath(const std::string& path);
  // Everything that depends on the index, after it changed.
  void resetAfterRebuild();
  void clampSelection();
  void deleteBook(const std::string& path);
  void selectTab(int index);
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
  int activeTabIndex = 0;
  std::array<freeink::ui::ListNav, SHELVES> shelfNavs{};

  // Records on the active shelf (Unread or Finished), in title order.
  std::unique_ptr<uint16_t[]> filtered;
  uint16_t filteredCount = 0;
  bool filterFailed = false;

  // Visible-window row storage, reused across renders (buildRows). Bounded by
  // the densest page, never by the library.
  std::vector<freeink::ui::ListItem> winItems;
  std::vector<std::string> winTitles;
  std::vector<std::string> winAuthors;
  // The entry the window starts at.
  int winFirst = 0;

  // Book covers: per window entry the book, its list thumb and whether the thumb is there. Thumbs are made on the card,
  // one per idle loop pass, then the page redraws once (makeNextListCover). Grid view (Settings > Library): Unread and
  // Finished as a grid of covers.
  bool gridView() const;
  // The grid scrolls by rows: the viewport starts on the first book of a row.
  void alignGridRow(freeink::ui::ListProps& props, int perPage, int columns, int previousTop);
  // Books across the grid and the distance between its rows, at the last build.
  std::atomic<int> gridColumns{0};  // 0: not the grid
  std::atomic<int> gridRowPitch{0};
  void drawGrid(UiScreen& screen, const freeink::ui::ListProps& props, const freeink::ui::Rect& area);
  void makeNextListCover();
  struct WinCover {
    std::string book;
    std::string thumb;  // empty: the book has no cover thumb
    Theme::ListRowSpec::Cover state = Theme::ListRowSpec::Cover::None;
  };
  std::vector<WinCover> winCovers;
  int winCoverCount = 0;
  int winCoverPixels = 0;  // thumb size of this build's covers (list or grid)
  std::atomic<bool> coverWork{false};  // a window entry is Pending (read by loop() unlocked)
  bool coversMade = false;  // thumbs made since the last build
  // Set by requestUpdate(), cleared when a render starts: no thumb is made
  // while a frame is waiting to be drawn.
  std::atomic<bool> updateRequested{false};

  bool lockNextConfirmRelease = false;
  bool lockNextBackRelease = false;

  // The book sheet; owned here so it outlives the touch event that opened it.
  OptionPopup optionPopup;

  bool readingTab() const;
  bool onShelf(const std::string& path) const;
  // Recomputes the Reading books and the front book's progress caption. Call
  // whenever the store, the read state or the front book changes.
  void refreshReading();
  // Reading shelf covers are made like list covers, one per quiet loop pass,
  // after the shelf is on screen. The covers it shows come first and appear
  // together in one redraw; the rest are made without one.
  void startShelfCovers();
  void makeNextShelfCover();
  bool shelfCoverMissing(const RecentBook& book) const;
  // The next book that needs a cover, nearest the front first, or nullptr.
  // `shown` says whether the shelf draws it right now.
  const RecentBook* nextShelfCover(bool& shown) const;
  bool shelfCoverWork = false;
  bool shelfRedraw = false;  // a shown cover, or the status line, changed
  // Books whose cover could not be made this session (at most the 10
  // recents), so one without a usable cover is not parsed again on each visit.
  static std::vector<std::string> failedShelfCovers;
  void cycleReading(int step);
  void openFrontBook();
  void openBookSheet(int entry);
  void openFrontBookSheet();
  void showBookSheet(const std::string& path, const std::string& title, const std::string& author);
  void openBookDetails(const std::string& title, const std::string& author, const std::string& path);
  bool handleScreenTap();

  // Reading shelf: indexes into RECENT_BOOKS of the books still being read, in
  // recent order, and the one in front. Fixed arrays, so no heap.
  static_assert(RecentBooksStore::MAX_RECENT_BOOKS <= 255, "readingIdx holds uint8_t indices");
  uint8_t readingIdx[RecentBooksStore::MAX_RECENT_BOOKS] = {};
  uint8_t readingCount = 0;
  uint8_t readingFront = 0;
  // Progress caption of the front book, read once per change: loadBookProgress
  // opens the book's cache. The path is a copy, since the store can change under it.
  std::string progressPath;
  char progressText[40] = {};
  int progressPercent = -1;  // front book, -1 unknown
  // Hit rects of the icon strip, bottom band and shelf (render writes,
  // loop reads, under RenderLock).
  Theme::LibraryHeaderLayout libraryHits;
  FloatingButton addButton;
  Theme::SegmentedHeaderLayout footerHits;
  Theme::ReadingShelfLayout shelfHits;
};
