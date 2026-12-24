#include "LibraryListActivity.h"

#include <Epub.h>
#include <FreeInkUIIcon.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <Memory.h>
#include <Txt.h>

#include <algorithm>
#include <cstdio>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "ReadStateStore.h"
#include "RecentBooksStore.h"
#include "activities/ActivityManager.h"
#include "activities/library/BookDetailsActivity.h"
#include "components/FocusVisibility.h"
#include "components/StatusLine.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "util/BookCacheUtils.h"
#include "util/BookProgress.h"

namespace fui = freeink::ui;

namespace {
constexpr unsigned long LONG_PRESS_MS = 1000;

// For repeat().
constexpr int32_t STEP_FRONT_BOOK = 1;

// The shelves, in the order of the bottom band.
constexpr int READING_TAB = 0;
constexpr int UNREAD_TAB = 1;
constexpr int FINISHED_TAB = 2;

using Cover = Theme::ListRowSpec::Cover;

// Books that get cover thumbs.
bool hasCoverThumb(const std::string& book) {
  return FsHelpers::hasReflowableBookExtension(book) && !Txt::isTxtOrMd(book);
}

// The list thumb of `book`, named by the book's own cache folder; empty when
// the book has none.
std::string listThumbPath(const std::string& book, const int pixels) {
  if (!hasCoverThumb(book)) return {};
  const auto epub = makeUniqueNoThrow<Epub>(book, "/.crosspoint");
  return epub ? epub->getThumbBmpPath(pixels) : std::string();
}

// Makes the list thumb of `book`. The book parser exceeds the stack budget.
// NoMemory is worth another try later; Failed is not.
enum class ThumbResult : uint8_t { Made, Failed, NoMemory };
ThumbResult makeListThumb(const std::string& book, const int pixels) {
  const auto epub = makeUniqueNoThrow<Epub>(book, "/.crosspoint");
  if (!epub) return ThumbResult::NoMemory;
  const bool made = epub->load(false, true) ? epub->generateThumbBmp(pixels) : epub->generateThumbBmpFromSource(pixels);
  return made ? ThumbResult::Made : ThumbResult::Failed;
}

}  // namespace

LibraryListActivity::LibraryListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("Library", renderer, mappedInput, true) {}

void LibraryListActivity::onEnter() {
  // One lock across the base lifecycle AND the data phase: the base onEnter
  // schedules a paint, and the render task must not read the index or the
  // filter before they are in place. The rebuild also needs the lock: the
  // render task's SD-loaded fonts read glyph data at draw time, and the walk
  // needs the card to itself.
  RenderLock lock(*this);
  UiListActivity::onEnter();
  shelfNavs.fill({});

  // Reading is backed by the resident store. Prune before opening the index so
  // its persistence write never overlaps the long-lived index reader.
  if (RECENT_BOOKS.pruneMissing()) RECENT_BOOKS.saveToFile();

  // Rebuild when the index is missing, invalid, or was built with the other
  // metadata mode. Otherwise entering the screen stays instant.
  const bool readMetadata = SETTINGS.libraryUseMetadata != 0;
  const bool rebuildNeeded = library::isLibraryIndexDirty() || !index.open(library::libraryIndexPath()) ||
                             index.header().metadataEnabled != readMetadata;
  if (rebuildNeeded) {
    index.close();
    GUI.releaseReadingShelf();  // books changed, so covers kept from the last visit may be old
    statusline::show(renderer, tr(STR_STATUS_FINDING_BOOKS));
    rebuildIndex();
    statusline::clear();
    if (!index.open(library::libraryIndexPath())) LOG_ERR("LIB", "cannot open library index");
  }
  if (index.isOpen() && index.dedupDegraded()) {
    LOG_ERR("LIB", "index was built without duplicate detection");
  }
  refreshReading();
  startShelfCovers();

  // Entered while Confirm was still held (typical when launched from the home
  // menu): ignore its release, or we would open whatever sits at row 0.
  lockNextConfirmRelease = mappedInput.isPressed(MappedInputManager::Button::Confirm);
  requestUpdate(true);
}

void LibraryListActivity::saveState(const JsonObject state) const {
  const JsonArray navs = state["navs"].to<JsonArray>();
  for (const auto& shelf : shelfNavs) saveNav(shelf, navs.add<JsonArray>());
  state["tab"] = activeTabIndex;
  state["front"] = readingFront;
}

bool LibraryListActivity::restoreState(const JsonObjectConst state) {
  RenderLock lock(*this);
  const JsonArrayConst navs = state["navs"];
  for (size_t i = 0; i < std::min(shelfNavs.size(), navs.size()); ++i) restoreNav(shelfNavs[i], navs[i]);
  activeTabIndex = std::clamp(state["tab"] | 0, 0, SHELVES - 1);
  readingFront = state["front"] | uint8_t{0};
  applyFilter();
  refreshReading();
  startShelfCovers();
  clampSelection();
  return true;
}

// Reading draws its own shelf, so it has no rows.
int LibraryListActivity::listCount() const { return readingTab() ? 0 : static_cast<int>(filteredCount); }

void LibraryListActivity::clampSelection() {
  auto& nav = activeNav();
  nav.selected = std::clamp<int>(nav.selected, 0, std::max(0, listCount() - 1));
}

bool LibraryListActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action) return UiListActivity::repeat(step, child);
  const auto& books = RECENT_BOOKS.getBooks();
  if (step.index != STEP_FRONT_BOOK || readingCount == 0 || books[readingIdx[readingFront]].path != step.what) {
    return false;
  }
  openFrontBookSheet();
  return true;
}

std::string LibraryListActivity::rowKey(const int index) const {
  std::string path;
  pathForRow(index, path);
  return path;
}

void LibraryListActivity::requestUpdate(const bool immediate) {
  updateRequested = true;
  UiListActivity::requestUpdate(immediate);
}

// Missing covers are made only on a quiet pass: no frame waiting, no popup,
// no button or finger down. One per pass, so input between books stays live.
void LibraryListActivity::loop() {
  int x = 0;
  int y = 0;
  if ((coverWork || shelfCoverWork) && !updateRequested && !optionPopup.isActive() && !gpio.wasAnyPressed() &&
      !gpio.wasAnyReleased() && !gpio.wasTouchActivity() && !mappedInput.isScreenTouchHeld(x, y) &&
      !mappedInput.hasRemoteClick() && !gpio.rawInputActive()) {
    if (coverWork) {
      makeNextListCover();
    } else {
      makeNextShelfCover();
    }
    return;
  }
  UiListActivity::loop();
}

void LibraryListActivity::onExit() {
  if (shelfRedraw) statusline::clear();  // the covers' message stays behind
  shelfRedraw = false;
  index.close();
  Activity::onExit();
}

// close() frees the in-memory index, which the render task may be reading.
void LibraryListActivity::closeIndex() {
  RenderLock lock(*this);
  index.close();
}

bool LibraryListActivity::rebuildIndex() {
  library::BuildStats stats;
  const bool ok = library::buildLibraryIndex("/", stats, SETTINGS.libraryUseMetadata != 0);
  if (!ok) {
    LOG_ERR("LIB", "index build failed");
    return false;
  }
  LOG_INF("LIB", "reconciled: %u unchanged, %u added, %u renamed, %u removed, %u enriched (%u dup, %u unreadable)",
          static_cast<unsigned>(stats.unchanged), static_cast<unsigned>(stats.added),
          static_cast<unsigned>(stats.renamed), static_cast<unsigned>(stats.removed),
          static_cast<unsigned>(stats.enriched), static_cast<unsigned>(stats.duplicatesDropped),
          static_cast<unsigned>(stats.unreadableSkipped));
  if (stats.dedupDegraded) LOG_ERR("LIB", "rebuild completed without duplicate detection");
  return true;
}

void LibraryListActivity::swallowHeldReleases() {
  lockNextConfirmRelease = mappedInput.isPressed(MappedInputManager::Button::Confirm);
  lockNextBackRelease = mappedInput.isPressed(MappedInputManager::Button::Back);
}

// Shared by row activation and the options menu: the reader screen this opens
// has its own surfaces; a lingering tap flash would gray an unrelated element
// there. The index handle is released first — on hardware only one reader can
// hold a file open at a time, and the reader is about to open files of its own.
void LibraryListActivity::openBookByPath(const std::string& path) {
  app.clearTapFlash();
  closeIndex();
  onSelectBook(path);
}

void LibraryListActivity::activateIndex(const int index) {
  std::string path;
  if (!pathForRow(index, path)) {
    LOG_ERR("LIB", "cannot resolve path for row %d", index);
    return;
  }
  openBookByPath(path);
}

void LibraryListActivity::onRowLongPress(const int index) { openBookSheet(index); }

void LibraryListActivity::resetAfterRebuild() {
  applyFilter();
  refreshReading();
  clampSelection();
  activeNav().followOnBuild = true;
}

// The long-press sheet is the only step: there is no second question.
void LibraryListActivity::deleteBook(const std::string& path) {
  {
    // Same lock rationale as onEnter: the delete and the walk want the card to
    // themselves, and the render task must not read the index around the rebuild.
    RenderLock lock(*this);
    index.close();
    LOG_DBG("LIB", "deleting %s", path.c_str());
    if (!removeBookFile(path)) LOG_ERR("LIB", "cannot delete %s", path.c_str());
    RECENT_BOOKS.removeByPath(path);  // saves on removal
    READ_STATE.markUnread(path);      // a deleted book is no longer finished
    statusline::show(renderer, tr(STR_STATUS_FINDING_BOOKS));
    rebuildIndex();
    statusline::clear();
    if (!index.open(library::libraryIndexPath())) LOG_ERR("LIB", "cannot reopen library index");
    resetAfterRebuild();
  }
  closeRouting();
  requestUpdate(true);
}

void LibraryListActivity::selectTab(const int index) {
  activeTabIndex = index;
  applyFilter();
  refreshReading();
  activeNav().reset();
  requestUpdate();
}

// Fills `filtered` with the records on the active shelf. The array is allocated
// once with the exact upper bound and fails back to an explicit message rather
// than letting vector growth abort the firmware.
void LibraryListActivity::applyFilter() {
  filtered.reset();
  filteredCount = 0;
  filterFailed = false;
  if (readingTab()) return;

  const int total = static_cast<int>(index.bookCount());
  if (total <= 0) return;

  auto matches = makeUniqueNoThrow<uint16_t[]>(static_cast<size_t>(total));
  if (!matches) {
    LOG_ERR("LIB", "cannot allocate %u-byte shelf buffer", static_cast<unsigned>(total * sizeof(uint16_t)));
    filterFailed = true;
    return;
  }

  uint16_t matchCount = 0;
  // Read once per book. Reserved here so the loop does not regrow it.
  std::string path;
  path.reserve(128);
  for (int ordinal = 0; ordinal < total; ordinal++) {
    library::ClixRecord record{};
    if (!index.readRecord(static_cast<uint16_t>(ordinal), record)) continue;
    if (index.readPath(record, path) && onShelf(path)) matches[matchCount++] = static_cast<uint16_t>(ordinal);
  }
  filtered = std::move(matches);
  filteredCount = matchCount;
}

// Title and author for one entry, read straight from the index. Only ever
// called for rows about to be drawn, so at most a screenful of strings exists
// at once.
void LibraryListActivity::rowTextFor(const int entry, std::string& title, std::string& author) {
  title.clear();
  author.clear();
  library::ClixRecord record{};
  if (recordForRow(entry, record)) {
    // The build already decided both fields: from the book's own metadata when
    // it has any, and with one spelling chosen per author across the library.
    // Re-parsing the name here would throw that away, and only works while the
    // name still looks like "Title - Author".
    if (!index.readAuthor(record, author)) author.clear();
    // The stored title when the book gave one, the filename otherwise.
    if (!index.readTitle(record, title) || title.empty()) index.readName(record, title);
  }
  if (title.empty()) title = tr(STR_LIBRARY_UNKNOWN_TITLE);
}

bool LibraryListActivity::recordForRow(const int entry, library::ClixRecord& record) const {
  return index.isOpen() && entry >= 0 && entry < listCount() && index.readRecord(filtered[entry], record);
}

bool LibraryListActivity::handleCustomInput() {
  if (optionPopup.handleInput(mappedInput, [this] { requestUpdate(); })) return true;
  if (addButton.tapped(renderer, mappedInput)) {
    app.clearTapFlash();
    activityManager.goToFileTransfer(navstrip::Place::Books);
    return true;
  }
  if (handleScreenTap()) return true;

  if (lockNextConfirmRelease && mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    lockNextConfirmRelease = false;
    return true;
  }
  if (lockNextBackRelease && mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    lockNextBackRelease = false;
    return true;
  }

  return false;
}

void LibraryListActivity::buildRows(UiScreen& screen) {
  auto& nav = activeNav();
  const int count = listCount();

  fui::ListProps props;
  props.count = static_cast<uint16_t>(count);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch | fui::InputLongPress;
  props.labelText = screen.theme().bodyText;
  props.labelText.maxLines = 2;
  // Breathing room between rows; the dense theme default packs the two-line
  // rows edge-to-edge.
  props.rowGap = std::max<int16_t>(screen.theme().listRowGap, 6);
  props.headerUnderline = false;
  prepareThemedRows(props);  // theme rows: full width, no gap
  const fui::Rect body = screen.body();
  const Rect gridArea(body.x, body.y, body.width, body.height);
  const int perPage = gridView() ? GUI.bookGridPageSize(renderer, gridArea) : 0;
  const bool grid = perPage > 0;
  // Cells in the first row of the theme's grid.
  int columns = 0;
  if (grid) {
    const int rowY = GUI.bookGridCell(renderer, gridArea, 0).y;
    for (columns = 1; columns < perPage && GUI.bookGridCell(renderer, gridArea, columns).y == rowY; ++columns) {
    }
    gridRowPitch = GUI.bookGridCell(renderer, gridArea, columns).y - rowY;
  }
  gridColumns = columns;
  // The fixed-height estimate the viewport plans with: one page of the grid.
  if (grid) props.rowHeight = static_cast<int16_t>(std::max(1, body.height / perPage));
  const int previousTop = nav.top;
  syncListViewport(screen, props);
  if (grid) alignGridRow(props, perPage, columns, previousTop);

  // Keep room in the reusable window for a clipped trailing row.
  const size_t cap = grid ? static_cast<size_t>(perPage + columns)
                          : static_cast<size_t>(nav.visibleRows > 0 ? nav.visibleRows : 1) + 1;
  if (winTitles.size() < cap) winTitles.resize(cap);
  if (winAuthors.size() < cap) winAuthors.resize(cap);
  // Covers: the visible rows' thumbs, checked on the card each build.
  const int coverPixels = UITheme::coverThumbPixels(grid ? GUI.bookGridThumbHeight(renderer, gridArea)
                                                         : GUI.listCoverThumbHeight(renderer));
  winCoverPixels = coverPixels;
  if (winCovers.size() < cap) winCovers.resize(cap);
  winCoverCount = 0;
  coverWork = false;
  coversMade = false;  // whatever was made is drawn by this build
  winItems.clear();
  if (winItems.capacity() < cap) winItems.reserve(cap);

  int rows = 0;
  // Capture this after syncTabListViewport(), which may clamp nav.top.
  const int windowStart = static_cast<int>(props.topIndex);
  winFirst = windowStart;
  for (int entry = windowStart; entry < count && rows < static_cast<int>(cap); entry++) {
    std::string& title = winTitles[static_cast<size_t>(rows)];
    std::string& author = winAuthors[static_cast<size_t>(rows)];
    fui::ListItem item;
    rowTextFor(entry, title, author);
    item.label = title.c_str();
    if (!author.empty()) item.subtitle = author.c_str();
    WinCover& cover = winCovers[static_cast<size_t>(rows)];
    cover.thumb.clear();
    if (pathForRow(entry, cover.book)) cover.thumb = listThumbPath(cover.book, coverPixels);
    cover.state = Cover::Missing;
    if (!cover.thumb.empty()) cover.state = Storage.exists(cover.thumb.c_str()) ? Cover::Art : Cover::Pending;
    coverWork = coverWork || cover.state == Cover::Pending;
    winCoverCount = rows + 1;
    item.actionValue = static_cast<int16_t>(entry);
    winItems.push_back(item);
    rows++;
  }

  props.items = winItems.data();
  props.itemsWindowFirst = static_cast<uint16_t>(windowStart);
  props.itemsWindowCount = static_cast<uint16_t>(winItems.size());
  if (grid) {
    drawGrid(screen, props, body);
  } else {
    drawRows(screen, props);
  }
#if defined(ENABLE_SERIAL_LOG) && LOG_LEVEL >= 2
  const int next = nav.drawnRows;
  LOG_DBG("LIB", "page tab=%d top=%d full=%d loaded=%d body=%d..%d next=%d title=%s", activeTabIndex, windowStart,
          nav.drawnRows, rows, body.y, body.bottom(),
          next < rows ? winItems[static_cast<size_t>(next)].actionValue : -1,
          next < rows ? winItems[static_cast<size_t>(next)].label : "<none>");
  LOG_DBG("LIB", "page first=%d title=%s", rows > 0 ? winItems[0].actionValue : -1,
          rows > 0 ? winItems[0].label : "<none>");
#endif
}

Cover LibraryListActivity::rowCover(const int index, const char*& path) const {
  const int slot = index - winFirst;
  if (slot < 0 || slot >= winCoverCount) return Cover::None;
  const WinCover& cover = winCovers[static_cast<size_t>(slot)];
  if (cover.state == Cover::Art) path = cover.thumb.c_str();
  return cover.state;
}

bool LibraryListActivity::gridView() const {
  return !readingTab() && SETTINGS.libraryView == CrossPointSettings::LIBRARY_VIEW_GRID;
}

int LibraryListActivity::swipeRows(const int travel) {
  const int columns = gridColumns.load();
  const int pitch = gridRowPitch.load();
  if (columns > 0 && pitch > 0) {
    // Rounded up: the last row of the library may be a short one.
    const int pageRows = std::max(1, (activeNav().inputPageRows() + columns - 1) / columns);
    return rowsForSwipeTravel(travel, pitch, pageRows) * columns;
  }
  return UiListActivity::swipeRows(travel);
}

// Button moves pull the viewport just far enough to show the selected row. A
// swipe moves it by books, which the list clamps short at the end
// (count - page), so it rounds to a row in the direction it moved.
void LibraryListActivity::alignGridRow(fui::ListProps& props, const int perPage, const int columns,
                                       const int previousTop) {
  auto& n = activeNav();
  const int count = listCount();
  const int pageRows = std::max(1, perPage / columns);
  const int lastTopRow = std::max(0, (count + columns - 1) / columns - pageRows);
  int row;
  if (n.followPending && props.selectedIndex >= 0) {
    const int selectedRow = props.selectedIndex / columns;
    row = std::clamp(previousTop / columns, std::max(0, selectedRow - pageRows + 1), selectedRow);
  } else if (props.topIndex > previousTop) {
    row = (props.topIndex + columns - 1) / columns;
  } else {
    row = props.topIndex / columns;
  }
  const int top = std::clamp(row, 0, lastTopRow) * columns;
  n.top = top;
  props.topIndex = static_cast<uint16_t>(top);
}

// The visible grid: one theme cell per book, each a tap / long-press target
// like a list row, then the next row cut off at the bottom to show there is
// more. Reports the full cells back to the nav, as the list does.
void LibraryListActivity::drawGrid(UiScreen& screen, const fui::ListProps& props, const fui::Rect& body) {
  auto& frame = screen.frame();
  const Rect area(body.x, body.y, body.width, body.height);
  const int top = props.topIndex;
  int drawn = 0;
  bool selectedDrawn = false;
  for (int i = 0; i < props.itemsWindowCount; ++i) {
    const fui::ListItem& item = props.items[i];
    const int index = props.itemsWindowFirst + i;
    const Rect cell = GUI.bookGridCell(renderer, area, index - top);
    const int bottom = area.y + area.height;
    if (cell.y >= bottom) break;
    const bool partial = cell.y + cell.height > bottom;
    Theme::ListRowSpec spec;
    spec.title = item.label;
    spec.description = item.subtitle;
    spec.cover = rowCover(index, spec.coverPath);
    const bool selected = !partial && props.selectedIndex == index;
    selectedDrawn = selectedDrawn || selected;
    fui::State state = selected ? fui::StateSelected : fui::StateNormal;
    const fui::Rect hit{static_cast<int16_t>(cell.x), static_cast<int16_t>(cell.y), static_cast<int16_t>(cell.width),
                        static_cast<int16_t>(std::min(cell.height, bottom - cell.y))};
    if (partial) {
      // The cut-off row is never highlighted, and takes taps only when enough of it shows.
      if (hit.height >= UITheme::touchHeight(0))
        frame.hit(hit, props.action, item.actionValue, fui::InputTouch, state);
      const fui::Rect previousClip = frame.target().clipRect();
      frame.target().setClipRect(body);
      GUI.drawBookGridCell(renderer, cell, spec, false);
      frame.target().setClipRect(previousClip);
      continue;
    }
    frame.hit(hit, props.action, item.actionValue, props.inputMask, state);
    state = frame.stateFor(props.action, item.actionValue, state);
    const bool highlight = fui::hasState(state, fui::StateFocused) || fui::hasState(state, fui::StateActive) ||
                           (fui::hasState(state, fui::StateSelected) && !focusvis::hidden());
    GUI.drawBookGridCell(renderer, cell, spec, highlight);
    ++drawn;
  }
  if (props.nav) {
    props.nav->onListRendered(static_cast<uint16_t>(top), drawn, selectedDrawn);
    if (drawn > 0) props.nav->drawnCount = props.count;
  }
}

// Makes the first missing thumb of the visible rows. A book whose cover cannot
// be made gets an empty thumb file, so it shows "no cover" and is not parsed
// again on the next visit (out of memory is tried again on a later build).
// Input waits while the main task makes that one book's thumb. When none is left, the page redraws once with all
// of them. Under the render lock: the render task reads the card and these
// window entries.
void LibraryListActivity::makeNextListCover() {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  const int pixels = winCoverPixels;
  for (int slot = 0; slot < winCoverCount; ++slot) {
    WinCover& cover = winCovers[static_cast<size_t>(slot)];
    if (cover.state != Cover::Pending) continue;
    const unsigned long start = millis();
    const ThumbResult result = makeListThumb(cover.book, pixels);
    LOG_INF("LIB", "list cover %d px: %lu ms (%s)", pixels, millis() - start, cover.book.c_str());
    if (result == ThumbResult::Failed && !Storage.exists(cover.thumb.c_str())) {
      // A book that fails early has no cache folder yet.
      Storage.ensureDirectoryExists(cover.thumb.substr(0, cover.thumb.rfind('/')).c_str());
      HalFile marker;
      if (Storage.openFileForWrite("LIB", cover.thumb, marker)) marker.close();
    }
    cover.state = result == ThumbResult::Made ? Cover::Art : Cover::Missing;
    // Redraw only for a thumb now on the card: one that could not be written
    // would be Pending again on that redraw, and redraw again.
    coversMade = coversMade || Storage.exists(cover.thumb.c_str());
    return;
  }
  coverWork = false;
  if (coversMade) {
    coversMade = false;
    lock.unlock();
    requestUpdate();
  }
}

void LibraryListActivity::buildScreen(UiScreen& screen) {
  // drawChrome() draws the Reading shelf and the empty shelves.
  if (listCount() == 0 && !filterFailed) return;
  const auto& metrics = UITheme::getMetrics();
  const Rect area = UITheme::getContentArea(renderer);
  const int bottomInset = renderer.getScreenHeight() - area.y - area.height;
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + GUI.libraryHeaderHeight(renderer)), 0,
                  static_cast<int16_t>(bottomInset + GUI.segmentedFooterHeight(renderer)), 0});
  if (filterFailed) {
    screen.centeredText(tr(STR_LIBRARY_SEARCH_UNAVAILABLE));
    return;
  }
  buildRows(screen);
}

// While the book sheet is up it owns the whole frame.
void LibraryListActivity::render(RenderLock&& lock) {
  updateRequested = false;
  if (optionPopup.processRender(renderer, mappedInput)) return;
  UiListActivity::render(std::move(lock));
}

void LibraryListActivity::drawFooter() {
  const Rect content = UITheme::getContentArea(renderer);
  addButton.draw(renderer,
                 Rect{content.x, content.y, content.width, content.height - GUI.segmentedFooterHeight(renderer)},
                 &icon_cc_plus);
}

bool LibraryListActivity::handleHomeGesture() { return !activityManager.hasContent(); }

bool LibraryListActivity::readingTab() const { return activeTabIndex == READING_TAB; }

// Unread: indexed, not in the recent list, not finished. Finished: finished.
bool LibraryListActivity::onShelf(const std::string& path) const {
  const bool finished = READ_STATE.isFinished(path);
  if (activeTabIndex == FINISHED_TAB) return finished;
  if (finished) return false;
  for (const auto& book : RECENT_BOOKS.getBooks()) {
    if (book.path == path) return false;
  }
  return true;
}

// Reading: recent books whose file is still on the card and not finished. The
// progress caption reads the front book's cache, so it runs once per change.
void LibraryListActivity::refreshReading() {
  const auto& books = RECENT_BOOKS.getBooks();
  readingCount = 0;
  for (size_t i = 0; i < books.size() && readingCount < RecentBooksStore::MAX_RECENT_BOOKS; i++) {
    const RecentBook& book = books[i];
    if (RecentBooksStore::isMissing(book) || READ_STATE.isFinished(book.path)) continue;
    readingIdx[readingCount++] = static_cast<uint8_t>(i);
  }
  if (readingFront >= readingCount) readingFront = 0;

  const std::string front = readingCount > 0 ? books[readingIdx[readingFront]].path : std::string();
  if (front == progressPath) return;
  progressPath = front;
  progressText[0] = '\0';
  progressPercent = -1;
  if (front.empty()) return;
  // The cached page estimate needs one small read; the percent alone opens the
  // book's metadata cache, so it is only the fallback.
  int page = 0;
  int total = 0;
  if (loadBookPages(front, page, total)) {
    // One metric for both numbers: the percent of the same page estimate.
    progressPercent = page * 100 / total;
    snprintf(progressText, sizeof(progressText), tr(STR_PAGE_OF_PERCENT), page, total, progressPercent);
    return;
  }
  // No estimate cached yet (book not opened on this firmware): percent only.
  progressPercent = loadBookProgress(front);
  if (progressPercent >= 0) snprintf(progressText, sizeof(progressText), tr(STR_PERCENT_READ), progressPercent);
}

// There is no Home screen to make cover thumbs, so the shelf makes them for every
// Reading book (at most the 10 recents; the carousel can show any),
// once each. Until then the shelf shows its placeholder.
std::vector<std::string> LibraryListActivity::failedShelfCovers;

bool LibraryListActivity::shelfCoverMissing(const RecentBook& book) const {
  if (RecentBooksStore::isMissing(book) || READ_STATE.isFinished(book.path) || !hasCoverThumb(book.path)) return false;
  if (std::find(failedShelfCovers.begin(), failedShelfCovers.end(), book.path) != failedShelfCovers.end()) return false;
  const int height = GUI.readingShelfThumbHeight(renderer);
  return book.coverBmpPath.empty() || !Storage.exists(UITheme::getCoverThumbPath(book.coverBmpPath, height).c_str());
}

const RecentBook* LibraryListActivity::nextShelfCover(bool& shown) const {
  const auto& books = RECENT_BOOKS.getBooks();
  // The front, then its neighbours; the shelf shows two on each side.
  constexpr int SHOWN_SIDE = 2;
  for (int distance = 0; distance < readingCount; ++distance) {
    for (const int at : {readingFront + distance, readingFront - distance}) {
      if (at < 0 || at >= readingCount || readingIdx[at] >= books.size()) continue;
      const RecentBook& book = books[readingIdx[at]];
      if (!shelfCoverMissing(book)) continue;
      shown = readingTab() && distance <= SHOWN_SIDE;
      return &book;
    }
  }
  return nullptr;
}

// Called before the first frame, so the status line goes into it. No count:
// updating it would cost a refresh per cover.
void LibraryListActivity::startShelfCovers() {
  if (GUI.readingShelfThumbHeight(renderer) <= 0) return;
  bool shown = false;
  shelfCoverWork = nextShelfCover(shown) != nullptr;
  if (shown) {
    statusline::set(tr(STR_STATUS_MAKING_COVERS));
    shelfRedraw = true;
  }
}

// One book per call, under the render lock: the render task reads the card and
// the recent books. One book parser lives at a time; both exceed the stack
// budget.
void LibraryListActivity::makeNextShelfCover() {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  bool shown = false;
  const RecentBook* next = nextShelfCover(shown);
  // The shown covers are done: one redraw brings them all in.
  if (shelfRedraw && !shown) {
    shelfRedraw = false;
    GUI.releaseReadingShelf();  // a cover just made may replace one still in memory
    statusline::clear();
    lock.unlock();
    requestUpdate();
    return;
  }
  if (!next) {
    shelfCoverWork = false;
    return;
  }

  // A copy: updateBook below changes the store's list.
  const RecentBook book = *next;
  const int pixels = UITheme::coverThumbPixels(GUI.readingShelfThumbHeight(renderer));
  const unsigned long start = millis();
  std::string coverBmpPath;
  bool made = false;
  if (const auto epub = makeUniqueNoThrow<Epub>(book.path, "/.crosspoint")) {
    coverBmpPath = epub->getThumbBmpPath();
    made = Storage.exists(epub->getThumbBmpPath(pixels).c_str()) ||
           (epub->load(false, true) ? epub->generateThumbBmp(pixels) : epub->generateThumbBmpFromSource(pixels));
  }
  LOG_INF("LIB", "shelf cover %d px: %lu ms (%s)", pixels, millis() - start, book.path.c_str());
  if (made && coverBmpPath != book.coverBmpPath) {
    RECENT_BOOKS.updateBook(book.path, book.title, book.author, coverBmpPath);
  }
  // A book still missing its cover (failed, or out of memory) is skipped from
  // now on, or this would try it forever.
  const auto& books = RECENT_BOOKS.getBooks();
  const auto it = std::find_if(books.begin(), books.end(), [&](const RecentBook& b) { return b.path == book.path; });
  if (it != books.end() && shelfCoverMissing(*it)) {
    if (failedShelfCovers.size() >= RecentBooksStore::MAX_RECENT_BOOKS)
      failedShelfCovers.erase(failedShelfCovers.begin());
    failedShelfCovers.push_back(book.path);
  }
  shelfRedraw = shelfRedraw || (shown && made);
}

// The carousel runs from the most recent book (left) to the oldest; it stops at
// both ends.
void LibraryListActivity::cycleReading(const int step) {
  const int next = readingFront + step;
  if (next < 0 || next >= readingCount) return;
  readingFront = static_cast<uint8_t>(next);
  refreshReading();
  requestUpdate();
}

void LibraryListActivity::openFrontBook() {
  const auto& books = RECENT_BOOKS.getBooks();
  if (readingCount == 0 || readingIdx[readingFront] >= books.size()) return;
  const std::string path = books[readingIdx[readingFront]].path;
  openBookByPath(path);
}

bool LibraryListActivity::pathForRow(const int entry, std::string& path) const {
  library::ClixRecord record{};
  return recordForRow(entry, record) && index.readPath(record, path);
}

void LibraryListActivity::openBookSheet(const int entry) {
  std::string path;
  std::string title;
  std::string author;
  if (!pathForRow(entry, path)) return;
  rowTextFor(entry, title, author);
  showBookSheet(path, title, author);
}

void LibraryListActivity::openFrontBookSheet() {
  const auto& books = RECENT_BOOKS.getBooks();
  if (readingCount == 0 || readingIdx[readingFront] >= books.size()) return;
  const RecentBook& book = books[readingIdx[readingFront]];
  const std::string path = book.path;
  const std::string title = book.title;
  const std::string author = book.author;
  noteStep({screenstate::Step::Kind::Action, STEP_FRONT_BOOK, path});
  showBookSheet(path, title, author);
}

// The book sheet: read state, details, removal. The read-state option names the
// opposite of the book's state, so Finished offers Mark as unread.
void LibraryListActivity::showBookSheet(const std::string& path, const std::string& title,
                                        const std::string& author) {
  const bool finished = READ_STATE.isFinished(path);
  const char* options[] = {finished ? tr(STR_MARK_UNREAD) : tr(STR_MARK_FINISHED), tr(STR_BOOK_DETAILS),
                           tr(STR_REMOVE_FROM_DEVICE)};
  app.clearTapFlash();
  optionPopup.show(title.c_str(), author.c_str(), options, 3, 0,
                   [this, path, title, author, finished](const int choice) {
                     swallowHeldReleases();
                     switch (choice) {
                       case 0:
                         if (finished) {
                           READ_STATE.markUnread(path);
                           RECENT_BOOKS.removeByPath(path);
                         } else {
                           READ_STATE.markFinished(path);
                         }
                         resetAfterRebuild();
                         requestUpdate(true);
                         break;
                       case 1:
                         openBookDetails(title, author, path);
                         break;
                       case 2:
                         deleteBook(path);
                         break;
                       default:
                         break;
                     }
                   });
  requestUpdate();
}

void LibraryListActivity::openBookDetails(const std::string& title, const std::string& author,
                                          const std::string& path) {
  auto details = makeUniqueNoThrow<BookDetailsActivity>(renderer, mappedInput, path, title, author);
  if (!details) {
    LOG_ERR("LIB", "OOM: book details");
    return;
  }
  startActivityForResult(std::move(details), [this](const ActivityResult&) { swallowHeldReleases(); });
}

// Taps on the icon strip, the bottom band, the shelf.
// Other taps fall through to the rows.
bool LibraryListActivity::handleScreenTap() {
  if (readingTab()) {
    const auto swipe = mappedInput.wasSwipe();
    if (swipe == MappedInputManager::SwipeDir::Left) {
      cycleReading(1);
      return true;
    }
    if (swipe == MappedInputManager::SwipeDir::Right) {
      cycleReading(-1);
      return true;
    }
  }
  int x = 0;
  int y = 0;
  bool longPress = false;
  if (readingTab() && mappedInput.wasScreenLongPress(x, y)) {
    longPress = true;
  } else if (!mappedInput.wasScreenTapped(x, y)) {
    return false;
  }

  Theme::LibraryHeaderLayout header;
  Theme::SegmentedHeaderLayout footer;
  Theme::ReadingShelfLayout shelf;
  {
    // The render task writes these while it draws the chrome.
    RenderLock lock(*this);
    header = libraryHits;
    footer = footerHits;
    shelf = shelfHits;
  }
  const auto hit = [x, y](const Rect& r) {
    return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
  };
  if (longPress) {
    if (!hit(shelf.open)) return false;
    app.clearTapFlash();
    haptic_feedback::touchAction(true);
    openFrontBookSheet();
    return true;
  }
  navstrip::Place place;
  if (header.placeAt(x, y, place)) {
    app.clearTapFlash();
    // Here the book icon opens the book last read; with none, this list is the place.
    if (place != navstrip::Place::Books || activityManager.hasBook()) activityManager.goToPlace(place);
    haptic_feedback::touchAction();
    return true;
  }
  for (int i = 0; i < footer.count; i++) {
    if (!hit(footer.segment[i])) continue;
    app.clearTapFlash();
    if (i != activeTabIndex) selectTab(i);
    haptic_feedback::touchAction();
    return true;
  }
  if (readingTab()) {
    if (hit(shelf.addLine)) {
      app.clearTapFlash();
      activityManager.goToFileTransfer(navstrip::Place::Books);
      haptic_feedback::touchAction();
      return true;
    }
    if (hit(shelf.open)) {
      // Beside the front cover: bring that neighbour to the front.
      if (shelf.front.width > 0 && x >= shelf.front.x + shelf.front.width && readingFront + 1 < readingCount) {
        app.clearTapFlash();
        cycleReading(1);
      } else if (shelf.front.width > 0 && x < shelf.front.x && readingFront > 0) {
        app.clearTapFlash();
        cycleReading(-1);
      } else {
        openFrontBook();
      }
      haptic_feedback::touchAction();
      return true;
    }
  }
  return false;
}

// Reading: Left/Right (or Previous/Next) turn the
// shelf, Confirm opens the front book. Lists: Left/Right step the shelves,
// Confirm opens the row. Back returns to what was open before.
bool LibraryListActivity::handleButtons() {
  using Button = MappedInputManager::Button;
  if (mappedInput.wasLongPressed(Button::Confirm, LONG_PRESS_MS)) {
    if (readingTab()) {
      openFrontBookSheet();
    } else if (listCount() > 0) {
      longPressRow(activeNav().selected);
    }
    return true;
  }
  if (readingTab()) {
    if (mappedInput.wasReleased(Button::Left) || mappedInput.wasReleased(Button::NavPrevious)) {
      cycleReading(-1);
      return true;
    }
    if (mappedInput.wasReleased(Button::Right) || mappedInput.wasReleased(Button::NavNext)) {
      cycleReading(1);
      return true;
    }
    if (mappedInput.wasReleased(Button::Confirm)) {
      openFrontBook();
      return true;
    }
    if (!mappedInput.wasReleased(Button::Back)) return false;
    if (activityManager.hasContent()) onGoHome();
    return true;
  }
  if (mappedInput.wasReleased(Button::Left)) {
    selectTab((activeTabIndex + SHELVES - 1) % SHELVES);
    return true;
  }
  if (mappedInput.wasReleased(Button::Right)) {
    selectTab((activeTabIndex + 1) % SHELVES);
    return true;
  }
  if (mappedInput.wasReleased(Button::Back)) {
    if (activityManager.hasContent()) {
      onGoHome();
    } else {
      selectTab(READING_TAB);
    }
    return true;
  }
  if (mappedInput.wasReleased(Button::Confirm)) {
    if (listCount() > 0) activateRow(activeNav().selected);
    return true;
  }
  return false;
}

// Title row, bottom band and the Reading shelf, drawn before the rows. The rows
// keep clear of the band: buildScreen reserves it.
void LibraryListActivity::drawChrome() {
  const auto& metrics = UITheme::getMetrics();
  const int width = renderer.getScreenWidth();
  const int headerH = GUI.libraryHeaderHeight(renderer);
  const Rect content = UITheme::getContentArea(renderer);
  const int footerH = GUI.segmentedFooterHeight(renderer);
  const int footerY = content.y + content.height - footerH;

  GUI.drawLibraryHeader(renderer, Rect{0, metrics.topPadding, width, headerH}, !readingTab(),
                        navstrip::Place::Books, libraryHits);

  const char* labels[3] = {tr(STR_LIBRARY_TAB_READING), tr(STR_LIBRARY_TAB_UNREAD), tr(STR_LIBRARY_TAB_FINISHED)};
  Theme::SegmentedHeaderSpec spec;
  spec.labels = labels;
  spec.count = 3;
  spec.selected = activeTabIndex;
  GUI.drawSegmentedFooter(renderer, Rect{0, footerY, width, footerH}, spec, footerHits);

  if (!readingTab()) {
    shelfHits = Theme::ReadingShelfLayout();
    if (listCount() == 0 && !filterFailed) {
      const int top = metrics.topPadding + headerH;
      const bool unread = activeTabIndex == UNREAD_TAB;
      GUI.drawEmptyState(renderer, Rect{content.x, top, content.width, footerY - top},
                         unread ? Theme::EmptyIcon::Unread : Theme::EmptyIcon::Finished,
                         unread ? tr(STR_LIBRARY_NO_UNREAD) : tr(STR_LIBRARY_NO_FINISHED),
                         unread ? tr(STR_LIBRARY_NO_UNREAD_BODY) : tr(STR_LIBRARY_NO_FINISHED_BODY));
    }
    return;
  }
  const auto& books = RECENT_BOOKS.getBooks();
  Theme::ReadingShelfSpec shelf;
  const bool noBooks = !index.isOpen() ? books.empty() : index.bookCount() == 0;
  const size_t frontIdx = readingCount > 0 ? readingIdx[readingFront] : 0;
  if (noBooks) {
    shelf.mode = Theme::ReadingShelfSpec::Mode::Welcome;
  } else if (readingCount == 0 || frontIdx >= books.size()) {
    shelf.mode = Theme::ReadingShelfSpec::Mode::NothingReading;
  } else {
    shelf.front = &books[frontIdx];
    shelf.progressText = progressText[0] ? progressText : nullptr;
    shelf.progress = progressPercent;
    for (int k = 1; k <= 2 && readingFront + k < readingCount; k++) {
      shelf.right[shelf.rightCount++] = &books[readingIdx[readingFront + k]];
    }
    for (int k = 1; k <= 2 && readingFront - k >= 0; k++) {
      shelf.left[shelf.leftCount++] = &books[readingIdx[readingFront - k]];
    }
  }
  const int shelfTop = metrics.topPadding + headerH;
  GUI.drawReadingShelf(renderer, Rect{content.x, shelfTop, content.width, footerY - shelfTop}, shelf, shelfHits);
}
