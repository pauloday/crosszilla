#pragma once

#include <LibraryIndexFile.h>

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "RecentBooksStore.h"
#include "activities/UiTabListActivity.h"
#include "components/FloatingButton.h"
#include "components/OptionPopup.h"

// One Library screen: every indexed book on the card shown by recency, title,
// or author. The Recent shelf orders by file modification time (when a book
// landed on the card) and pins the recently OPENED books from RecentBooksStore
// on top, so active reads and fresh arrivals share one list.
//
// The two-slot row is the whole point rather than a styling choice: the problem
// being solved is "I cannot find my books because I do not know the authors",
// and that is answered by a column the eye can sweep, not by a tidier filename.
//
// Rows render through fui::list on the UiTabListActivity ring (0 = the sort
// strip, 1..N = the books), which is what brings touch to rows and tabs. Titles
// wrap to two lines and are ellipsized beyond that; only rows with a long
// title grow taller.
//
// Only the visible window of rows is materialized per render (strings and
// ListItems for at most one page). The ordinary shelf therefore keeps one page
// of strings; an active search additionally uses one fallible uint16_t slot per
// indexed book so an allocation failure remains recoverable on the C3.
class LibraryListActivity final : public UiTabListActivity {
 public:
  LibraryListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  NavTabBar::Tab navTab() const override { return NavTabBar::Tab::Library; }
  navstrip::Place place() const override { return navstrip::Place::Books; }
  // Kaft: with nothing opened yet there is nowhere to go back to.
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
  // --- UiListActivity / UiTabListActivity contract ---------------------------
  int listCount() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  // Themed rows (BaseTheme::hasRowList): one-line authors.
  UIIcon rowIcon(int index) const override;
  BaseTheme::ListRowSpec::Cover rowCover(int index, const char*& path) const override;
  uint8_t rowSubtitleLines() const override { return 1; }
  // The grid moves by whole rows of covers.
  int swipeRows(int travel) override;
#if FREEINK_CAP_TOUCH
  bool canSwipeDelete(int index) const override {
    return !groupsCollapsed && !gridView() && index >= 0 && index < listCount();
  }
  void swipeDelete(int index) override;
#endif
  int tabCount() const override;
  int activeTab() const override;
  const char* tabLabel(int index) const override;
  freeink::ui::TabIndicator tabIndicator(int index) const override;
  void onTabAction(int index) override;
  void stepTab(int direction) override;
  bool handleCustomInput() override;
  bool handleButtons() override;
  void navigateButtons() override;
  // Themes with a segmented header draw it here; otherwise the FreeInkUI header
  // (buildHeader) owns both the title and the search touch target.
  void drawChrome() override;
  void drawFooter() override;
  // OptionPopup is a self-contained modal: it owns rendering (and the button
  // hints) whenever it is up.
  void render(RenderLock&& lock) override;

 private:
  // The screen's own actions, after the base's ACTION_ROW / ACTION_TAB.
  static constexpr freeink::ui::ActionId ACTION_SEARCH = ACTION_TAB_USER;
  static constexpr freeink::ui::ActionId ACTION_REBUILD = ACTION_SEARCH + 1;
  static constexpr freeink::ui::ActionId ACTION_BACK = ACTION_REBUILD + 1;

  // Walk the card and write a fresh index. Blocking, with a popup: at ~70 books
  // it is well under a second, and it only runs when the index is missing or the
  // user asks.
  bool rebuildIndex();

  // Input
  void openSelectedBook();
  void openSearch();
  // Shared tail of row activation and the options menu's Open entry.
  void openBookByPath(const std::string& path);
  void promptRebuildIndex();
  void resetAfterRebuild();
  // Recent-row long-press menu: open / remove from recents / delete / rebuild.
  void showRecentBookOptions(int entry);
  void promptRemoveRecentBook(const std::string& path, const std::string& title);
  // Long-press delete owns the gesture where grouping does not apply: the
  // Recent sort, degraded lists, and any active search result.
  bool deleteEligible() const;
  // Resolves the row's path and title, then confirms via promptDeleteBookByPath.
  void promptDeleteBook(int entry);
  void promptDeleteBookByPath(const std::string& path, const std::string& title);
  bool collapseGroups(int bookEntry);
  void expandGroup(int groupEntry);
  void restoreExpandedList();
  void selectTab(int index, bool toggleIfActive);
  void toggleSortDirection();
  // Sub-screens act on button press, so a button still held when we resume must
  // not also act here. Records what to swallow on the next release.
  void swallowHeldReleases();
  // Staged back-out shared by Button::Back and the header back arrow.
  void handleBackAction();
  static void searchActionTrampoline(const freeink::ui::ActionEvent& event, void* user);
  static void rebuildActionTrampoline(const freeink::ui::ActionEvent& event, void* user);
  static void backActionTrampoline(const freeink::ui::ActionEvent& event, void* user);

  // Data
  void applyFilter();
  int bookRowCount() const;
  int rowFor(int entry) const;
  // fileName, when asked for, is the on-card name the row's icon derives from
  // (the display title may come from metadata and carry no extension).
  bool rowTextFor(int entry, std::string& title, std::string& author, std::string* fileName = nullptr);
  uint32_t titleInitialFor(int entry);
  bool buildGroupStarts();
  int groupForBook(int bookEntry) const;
  bool groupable() const;

  // Screen building
  void buildHeader(UiScreen& screen);
  // The theme draws the title, actions and tabs as one band (not degraded).
  bool themedFilterHeader() const;
  bool handleHeaderTap();
  // Materializes ListItems and their strings for the visible window only.
  void buildRows(UiScreen& screen);
  static void formatInitialHeading(uint32_t initial, std::string& out);
  void formatAuthorHeading(const std::string& author, std::string& out) const;
  void drawPositionReadout() const;
  void drawHoldHelp() const;
  const char* headerTitle() const override;

  // Ring 0 is the strip; the selected BOOK is ring - 1, with the strip keeping
  // row 0 as the working selection exactly as the pre-ring code did.
  int selectedEntry() const;
  bool tabsFocused() const { return ringPos() == 0; }

  // --- pinned recently-opened overlay ---------------------------------------
  // On the unfiltered Recent shelf the RecentBooksStore entries sit on top, in
  // read order; the modification-time list follows with those books skipped.
  // Entries below pinnedCount() are store rows; the rest go through rowFor().
  int pinnedCount() const;
  // Setting: the Recent tab lists opened books only.
  bool openedOnly() const;
  const RecentBook* storeBook(int entry) const;
  // Re-match the store against the index (chunked scan). Call whenever the
  // index or the store changes.
  void resolvePinned();
  // Direction-space translation of the matched rows. Call on sort toggles.
  void refreshOverlap();

  mutable library::LibraryIndexFile index;  // reading a row moves its place in the file
  // Takes the render lock: do not call while holding it.
  void closeIndex();
  int activeTabIndex = 0;
  library::SortOrder sortOrder = library::SortOrder::RecentDesc;
  // One bit per tab; Recent starts descending (newest first).
  uint8_t descendingTabs = 1u << 0;
  // Set when the walk finished but the sort did not, so the screen can say the
  // order is discovery order rather than silently showing a wrong one.
  bool degraded = false;

  // Rows surviving the current query, as positions in the active sort order.
  // Empty query means no filtering and this owns no allocation, so the ordinary
  // shelf pays nothing proportional to the library for the feature.
  std::string query;
  // The active query, pre-quoted for the header: headerTitle() returns a
  // stable c_str the render task can hold across a build.
  std::string headerSearchTitle;
  std::unique_ptr<uint16_t[]> filtered;
  uint16_t filteredCount = 0;
  bool filterFailed = false;

  // One start row per group. Grouping is only offered for the sorted <=512-book
  // index, so this fallible allocation is at most 1 KiB and is reused after its
  // first successful allocation.
  std::unique_ptr<uint16_t[]> groupStarts;
  uint16_t groupCapacity = 0;
  uint16_t groupCount = 0;
  bool groupsCollapsed = false;
  freeink::ui::ListNav expandedNav;

  // Visible-window row storage, reused across renders (buildRows). Bounded by
  // the densest page, never by the library. Headings get their own storage:
  // the surname-first inversion must not overwrite the author slot, whose raw
  // value the next row's group comparison reads.
  std::vector<freeink::ui::ListItem> winItems;
  std::vector<std::string> winTitles;
  std::vector<std::string> winAuthors;
  std::vector<std::string> winHeaders;
  // Themed rows: icon per window entry, and the entry the window starts at.
  std::vector<UIIcon> winIcons;
  int winFirst = 0;

  // Kaft book covers (Unread, Finished): per window entry the book, its list
  // thumb and whether the thumb is there. Thumbs are made on the card, one
  // per idle loop pass, then the page redraws once (makeNextListCover).
  bool listCovers() const;
  // Grid view (Settings > Library): Unread and Finished as a grid of covers.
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
    BaseTheme::ListRowSpec::Cover state = BaseTheme::ListRowSpec::Cover::None;
  };
  std::vector<WinCover> winCovers;
  int winCoverCount = 0;
  int winCoverPixels = 0;  // thumb size of this build's covers (list or grid)
  std::atomic<bool> coverWork{false};  // a window entry is Pending (read by loop() unlocked)
  bool coversMade = false;  // thumbs made since the last build
  // Set by requestUpdate(), cleared when a render starts: no thumb is made
  // while a frame is waiting to be drawn.
  std::atomic<bool> updateRequested{false};

  // Pinned overlay state: per store entry its RecentAsc row (0xFFFF when the
  // book is not in the index), and the current-direction rows to skip, sorted
  // ascending, so unpinned entries map to sort rows with a <=10-step walk.
  uint16_t pinnedAscRows[RecentBooksStore::MAX_RECENT_BOOKS] = {};
  uint16_t overlapRows[RecentBooksStore::MAX_RECENT_BOOKS] = {};
  uint8_t pinnedTotal = 0;
  uint8_t overlapCount = 0;

  bool lockNextConfirmRelease = false;
  bool lockNextBackRelease = false;

  // Row options modal (Recent long-press menu); owned here so it outlives the
  // touch event that opened it.
  OptionPopup optionPopup;

  // Hit rects of the theme-drawn header (render task writes, loop task reads).
  BaseTheme::SegmentedHeaderLayout headerHits;

  // --- Kaft Library home (GUI.hasLibraryHeader) ------------------------------
  // The Reading, Unread and Finished shelves are tabs 0..2 of the tab machinery.
  // Unread and Finished are title-sorted lists without groups, filtered by read
  // state; Reading draws the shelf (BaseTheme::drawReadingShelf) instead of rows.
  bool kaftShelves() const;
  bool readingTab() const;
  // A list filter is active: a search query, or the Unread / Finished shelf.
  bool filterActive() const;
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
  bool pathForRow(int entry, std::string& path) const;
  void openBookSheet(int entry);
  void openFrontBookSheet();
  void showBookSheet(const std::string& path, const std::string& title, const std::string& author);
  void openBookDetails(const std::string& title, const std::string& author, const std::string& path);
  bool handleKaftInput();
  bool handleKaftButtons();
  void navigateKaftRows();
  void drawKaftChrome();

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
  // Hit rects of the Kaft title row, bottom band and shelf (render writes,
  // loop reads, under RenderLock).
  BaseTheme::LibraryHeaderLayout libraryHits;
  FloatingButton addButton;
  BaseTheme::SegmentedHeaderLayout footerHits;
  BaseTheme::ReadingShelfLayout shelfHits;
};
