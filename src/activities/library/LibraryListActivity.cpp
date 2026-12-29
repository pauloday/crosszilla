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
#include <iterator>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "ReadStateStore.h"
#include "RecentBooksStore.h"
#include "activities/ActivityManager.h"
#include "activities/library/BookDetailsActivity.h"
#include "components/StatusLine.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "util/BookCacheUtils.h"
#include "util/BookProgress.h"

namespace fui = freeink::ui;

namespace {
constexpr unsigned long LONG_PRESS_MS = 1000;
constexpr int PAGE_BOOKS = 3;

using Cover = Theme::ListRowSpec::Cover;

using Filter = CrossPointState::BookFilter;
using Order = CrossPointState::BookOrder;

// What each choice beside the cover stands for, in the order of Theme::BookOption: the filters, then the orders.
constexpr Filter FILTERS[] = {Filter::All, Filter::Reading, Filter::Unread, Filter::Finished};
constexpr Order ORDERS[] = {Order::Title, Order::Author, Order::Date};
constexpr int FILTER_COUNT = static_cast<int>(std::size(FILTERS));
static_assert(FILTER_COUNT == Theme::BOOK_BY_TITLE && FILTER_COUNT + std::size(ORDERS) == Theme::BOOK_OPTIONS);

Theme::BookOption chosenFilter() {
  const auto* at = std::find(std::begin(FILTERS), std::end(FILTERS), APP_STATE.libraryFilter);
  return static_cast<Theme::BookOption>(at - FILTERS);
}

Theme::BookOption chosenOrder() {
  const auto* at = std::find(std::begin(ORDERS), std::end(ORDERS), APP_STATE.libraryOrder);
  return static_cast<Theme::BookOption>(FILTER_COUNT + (at - ORDERS));
}

// Books that get cover thumbs.
bool hasCoverThumb(const std::string& book) {
  return FsHelpers::hasReflowableBookExtension(book) && !Txt::isTxtOrMd(book);
}

// The cover thumb of `book`, named by the book's own cache folder; empty when
// the book has none.
std::string coverThumbPath(const std::string& book, const int pixels) {
  if (!hasCoverThumb(book)) return {};
  const auto epub = makeUniqueNoThrow<Epub>(book, "/.crosspoint");
  return epub ? epub->getThumbBmpPath(pixels) : std::string();
}

// Makes the cover thumb of `book`. The book parser exceeds the stack budget.
// NoMemory is worth another try later; Failed is not.
enum class ThumbResult : uint8_t { Made, Failed, NoMemory };
ThumbResult makeCoverThumb(const std::string& book, const int pixels) {
  const auto epub = makeUniqueNoThrow<Epub>(book, "/.crosspoint");
  if (!epub) return ThumbResult::NoMemory;
  const bool made = epub->load(false, true) ? epub->generateThumbBmp(pixels) : epub->generateThumbBmpFromSource(pixels);
  return made ? ThumbResult::Made : ThumbResult::Failed;
}

bool wasOpened(const std::string& path) {
  const auto& books = RECENT_BOOKS.getBooks();
  return std::any_of(books.begin(), books.end(), [&path](const RecentBook& book) { return book.path == path; });
}

// Reading: opened lately and not finished. Unread: neither.
bool passesFilter(const std::string& path) {
  switch (APP_STATE.libraryFilter) {
    case Filter::Finished:
      return READ_STATE.isFinished(path);
    case Filter::Reading:
      return !READ_STATE.isFinished(path) && wasOpened(path);
    case Filter::Unread:
      return !READ_STATE.isFinished(path) && !wasOpened(path);
    default:
      return true;
  }
}

int percentRead(const std::string& path) {
  if (READ_STATE.isFinished(path)) return 100;
  int page = 0;
  int total = 0;
  if (loadBookPages(path, page, total)) return page * 100 / total;
  return std::max(0, loadBookProgress(path));  // not opened on this firmware
}

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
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

  // Prune the recent books before opening the index, so that the write never overlaps the long-lived index reader.
  if (RECENT_BOOKS.pruneMissing()) RECENT_BOOKS.saveToFile();

  // Rebuild when the index is missing, invalid, or was built with the other
  // metadata mode. Otherwise entering the screen stays instant.
  const bool readMetadata = SETTINGS.libraryUseMetadata != 0;
  const bool rebuildNeeded = library::isLibraryIndexDirty() || !index.open(library::libraryIndexPath()) ||
                             index.header().metadataEnabled != readMetadata;
  if (rebuildNeeded) {
    index.close();
    GUI.releaseBookCovers();  // books changed, so covers kept from the last visit may be old
    statusline::show(renderer, tr(STR_STATUS_FINDING_BOOKS));
    rebuildIndex();
    statusline::clear();
    if (!index.open(library::libraryIndexPath())) LOG_ERR("LIB", "cannot open library index");
  }
  if (index.isOpen() && index.dedupDegraded()) {
    LOG_ERR("LIB", "index was built without duplicate detection");
  }
  applyFilter();
  // The book that was read last, with its cover.
  const auto& books = RECENT_BOOKS.getBooks();
  selectBook(books.empty() ? std::string() : books.front().path);

  // Entered while Confirm was still held (typical when launched from the home
  // menu): ignore its release, or we would open whatever sits at row 0.
  lockNextConfirmRelease = mappedInput.isPressed(MappedInputManager::Button::Confirm);
  requestUpdate(true);
}

bool LibraryListActivity::restoreState(const JsonObjectConst state) {
  UiListActivity::restoreState(state);
  RenderLock lock(*this);
  clampSelection();
  return true;
}

int LibraryListActivity::listCount() const { return static_cast<int>(filteredCount); }

void LibraryListActivity::clampSelection() {
  nav.selected = std::clamp<int>(nav.selected, 0, std::max(0, listCount() - 1));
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

// A missing cover is made only on a quiet pass: no frame waiting, no popup, no button or finger down.
void LibraryListActivity::loop() {
  int x = 0;
  int y = 0;
  if (coverWork && !updateRequested && !optionPopup.isActive() && !gpio.wasAnyPressed() && !gpio.wasAnyReleased() &&
      !gpio.wasTouchActivity() && !mappedInput.isScreenTouchHeld(x, y) && !mappedInput.hasRemoteClick() &&
      !gpio.rawInputActive()) {
    makeCover();
    return;
  }
  UiListActivity::loop();
}

void LibraryListActivity::onExit() {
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

// A tap on a row shows its cover; the book opens with a tap on that, or with Confirm.
void LibraryListActivity::onRowAction(const fui::ActionEvent& event) {
  if (event.longPress) {
    UiListActivity::onRowAction(event);
    return;
  }
  if (nav.selected == event.value) return;
  nav.selected = event.value;
  requestUpdate();
}

void LibraryListActivity::resetAfterRebuild() {
  const int selected = nav.selected;
  applyFilter();
  nav.reset(selected);
  clampSelection();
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

// Selects the book and brings it into view; the first one when it is not in the list.
void LibraryListActivity::selectBook(const std::string& path) {
  int found = 0;
  std::string other;
  for (int i = 0; !path.empty() && i < listCount(); ++i) {
    if (!pathForRow(i, other) || other != path) continue;
    found = i;
    break;
  }
  nav.reset(found);
}

// The selected book stays selected where it can.
void LibraryListActivity::choose(const int option) {
  if (option == chosenFilter() || option == chosenOrder()) return;
  if (option < FILTER_COUNT) {
    APP_STATE.libraryFilter = FILTERS[option];
  } else {
    APP_STATE.libraryOrder = ORDERS[option - FILTER_COUNT];
  }
  {
    RenderLock lock(*this);
    APP_STATE.saveToFile();
    std::string selected;
    pathForRow(nav.selected, selected);
    applyFilter();
    selectBook(selected);
  }
  app.clearTapFlash();
  requestUpdate();
}

// Fills `filtered` with the records the filter lets through, in the chosen order. The array is allocated
// once with the exact upper bound and fails back to an explicit message rather
// than letting vector growth abort the firmware.
void LibraryListActivity::applyFilter() {
  filtered.reset();
  filteredCount = 0;
  filterFailed = false;
  letters.clear();
  coverBook.clear();
  for (WinRow& row : winRows) row.path.clear();  // their percentages can have changed

  const int total = static_cast<int>(index.bookCount());
  if (total <= 0) return;

  auto matches = makeUniqueNoThrow<uint16_t[]>(static_cast<size_t>(total));
  if (!matches) {
    LOG_ERR("LIB", "cannot allocate %u-byte list buffer", static_cast<unsigned>(total * sizeof(uint16_t)));
    filterFailed = true;
    return;
  }

  uint16_t matchCount = 0;
  // Read once per book. Reserved here so the loop does not regrow it.
  std::string path;
  path.reserve(128);
  for (int i = 0; i < total; i++) {
    uint16_t ordinal = static_cast<uint16_t>(i);  // the records are in the order of the titles
    if (APP_STATE.libraryOrder == Order::Author && !index.readAuthorOrder(static_cast<uint16_t>(i), ordinal)) continue;
    // The newest first.
    if (APP_STATE.libraryOrder == Order::Date && !index.readArrivalOrder(static_cast<uint16_t>(total - 1 - i), ordinal))
      continue;
    library::ClixRecord record{};
    if (!index.readRecord(ordinal, record)) continue;
    if (!index.readPath(record, path) || !passesFilter(path)) continue;
    // What the order goes by.
    if (APP_STATE.libraryOrder == Order::Title) {
      ListPager::addLetter(letters, matchCount, std::string_view(record.fold, record.foldLen));
    } else if (APP_STATE.libraryOrder == Order::Author) {
      ListPager::addLetter(letters, matchCount, std::string_view(record.authorKey, record.authorKeyLen));
    }
    matches[matchCount++] = ordinal;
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
  const int count = listCount();
  fui::ListProps props;
  props.count = static_cast<uint16_t>(count);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch | fui::InputLongPress;
  prepareThemedRows(props);  // theme rows: full width, no gap
  props.rowHeight = static_cast<int16_t>(GUI.compactRowHeight(renderer));
  // Three books on a page, and the page line starts where the third one ends.
  const int area = screen.body().height;
  const int rows = std::clamp(pagedRowsHeight(renderer, area) / props.rowHeight, 1, PAGE_BOOKS);
  pager.setLineHeight(area - rows * props.rowHeight + designToLogical(renderer, 1));
  syncToPages(screen, props, ListPages::even(count, rows));

  const size_t cap = static_cast<size_t>(nav.visibleRows);
  if (winRows.size() < cap) winRows.resize(cap);
  winItems.clear();
  if (winItems.capacity() < cap) winItems.reserve(cap);
  // After syncListViewport(), which finds the page.
  const int windowStart = static_cast<int>(props.topIndex);
  for (int entry = windowStart; entry < count && winItems.size() < cap; entry++) {
    WinRow& row = winRows[winItems.size()];
    std::string path;
    pathForRow(entry, path);
    if (path.empty() || row.path != path) {
      rowTextFor(entry, row.title, row.author);
      snprintf(row.percent, sizeof(row.percent), "%d%%", percentRead(path));
      row.path = std::move(path);
    }
    fui::ListItem item;
    item.label = row.title.c_str();
    item.subtitle = row.author.c_str();
    item.value = row.percent;
    item.actionValue = static_cast<int16_t>(entry);
    winItems.push_back(item);
  }

  props.items = winItems.data();
  props.itemsWindowFirst = static_cast<uint16_t>(windowStart);
  props.itemsWindowCount = static_cast<uint16_t>(winItems.size());
  ThemedRowOptions options;
  options.subtitleLines = 1;
  options.compact = true;
  options.currentDot = true;
  options.inkValue = true;
  drawThemedRows(screen, props, options);
}

// Looks for the cover of the selected book when that is another one than at the last frame.
void LibraryListActivity::findCover() {
  std::string path;
  pathForRow(nav.selected, path);
  if (path == coverBook) return;
  coverBook = path;
  coverThumb = path.empty() ? std::string()
                            : coverThumbPath(path, UITheme::coverThumbPixels(GUI.bookCoverThumbHeight(renderer)));
  coverThere = !coverThumb.empty() && Storage.exists(coverThumb.c_str());
  coverWork = !coverThumb.empty() && !coverThere;
}

// Makes the cover thumb of the selected book; input waits meanwhile. A book whose cover cannot
// be made gets an empty thumb file, so it is not parsed
// again on the next visit (out of memory is tried again the next time it is selected).
// Under the render lock: the render task reads the card and the cover's fields.
void LibraryListActivity::makeCover() {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock() || !coverWork) return;
  coverWork = false;
  const int pixels = UITheme::coverThumbPixels(GUI.bookCoverThumbHeight(renderer));
  const unsigned long start = millis();
  const ThumbResult result = makeCoverThumb(coverBook, pixels);
  LOG_INF("LIB", "cover %d px: %lu ms (%s)", pixels, millis() - start, coverBook.c_str());
  if (result == ThumbResult::Failed && !Storage.exists(coverThumb.c_str())) {
    // A book that fails early has no cache folder yet.
    Storage.ensureDirectoryExists(coverThumb.substr(0, coverThumb.rfind('/')).c_str());
    HalFile marker;
    if (Storage.openFileForWrite("LIB", coverThumb, marker)) marker.close();
  }
  if (result != ThumbResult::Made) return;
  coverThere = Storage.exists(coverThumb.c_str());
  if (!coverThere) return;
  lock.unlock();
  requestUpdate();
}

void LibraryListActivity::buildScreen(UiScreen& screen) {
  if (listCount() == 0 && !filterFailed) return;  // drawChrome() says so
  const Rect list = GUI.bookPanelLayout(renderer).list;
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(list.y), static_cast<int16_t>(renderer.getScreenWidth() - list.x - list.width),
                  static_cast<int16_t>(renderer.getScreenHeight() - list.y - list.height),
                  static_cast<int16_t>(list.x)});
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

bool LibraryListActivity::handleHomeGesture() { return !activityManager.hasContent(); }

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

// Taps on the icon strip, the plus, the options and the cover. Other taps fall through to the rows.
bool LibraryListActivity::handleScreenTap() {
  int x = 0;
  int y = 0;
  const bool longPress = mappedInput.wasScreenLongPress(x, y);
  if (!longPress && !mappedInput.wasScreenTapped(x, y)) return false;
  Theme::LibraryHeaderLayout header;
  Theme::BookPanelLayout panel;
  {
    // The render task writes these while it draws the chrome.
    RenderLock lock(*this);
    header = headerHits;
    panel = panelHits;
  }
  const bool onCover = listCount() > 0 && contains(panel.cover, x, y);
  if (longPress) {
    if (!onCover) return false;
    app.clearTapFlash();
    haptic_feedback::touchAction(true);
    longPressRow(nav.selected);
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
  if (contains(panel.add, x, y)) {
    haptic_feedback::touchAction();
    app.clearTapFlash();
    activityManager.goToFileTransfer(navstrip::Place::Books);
    return true;
  }
  for (int i = 0; i < Theme::BOOK_OPTIONS; ++i) {
    if (!contains(panel.option[i], x, y)) continue;
    haptic_feedback::touchAction();
    choose(i);
    return true;
  }
  if (!onCover) return false;
  haptic_feedback::touchAction();
  activateRow(nav.selected);
  return true;
}

// Left and Right step through the filters, Confirm opens the selected book. Back returns to what was open
// before.
bool LibraryListActivity::handleButtons() {
  using Button = MappedInputManager::Button;
  if (mappedInput.wasLongPressed(Button::Confirm, LONG_PRESS_MS)) {
    if (listCount() > 0) longPressRow(nav.selected);
    return true;
  }
  const bool left = mappedInput.wasReleased(Button::Left);
  if (left || mappedInput.wasReleased(Button::Right)) {
    choose((chosenFilter() + (left ? FILTER_COUNT - 1 : 1)) % FILTER_COUNT);
    return true;
  }
  if (mappedInput.wasReleased(Button::Back)) {
    if (activityManager.hasContent()) onGoHome();
    return true;
  }
  if (mappedInput.wasReleased(Button::Confirm)) {
    if (listCount() > 0) activateRow(nav.selected);
    return true;
  }
  return false;
}

// The icon strip, the cover and the options, drawn before the rows.
void LibraryListActivity::drawChrome() {
  const auto& metrics = UITheme::getMetrics();
  GUI.drawLibraryHeader(renderer,
                        Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/false, navstrip::Place::Books, headerHits, /*battery=*/true);
  findCover();
  Theme::BookPanelSpec spec;
  if (coverThere) spec.coverPath = coverThumb.c_str();
  spec.filter = chosenFilter();
  spec.order = chosenOrder();
  if (listCount() == 0) {
    if (index.bookCount() == 0) {
      spec.emptyTitle = tr(STR_WELCOME_TITLE);
      spec.emptyBody = tr(STR_WELCOME_BODY);
    } else if (spec.filter == Theme::BOOK_READING) {
      spec.emptyTitle = tr(STR_LIBRARY_NOTHING_READING);
      spec.emptyBody = tr(STR_LIBRARY_NOTHING_READING_BODY);
    } else if (spec.filter == Theme::BOOK_UNREAD) {
      spec.emptyTitle = tr(STR_LIBRARY_NO_UNREAD);
      spec.emptyBody = tr(STR_LIBRARY_NO_UNREAD_BODY);
      spec.emptyIcon = Theme::EmptyIcon::Unread;
    } else {
      spec.emptyTitle = tr(STR_LIBRARY_NO_FINISHED);
      spec.emptyBody = tr(STR_LIBRARY_NO_FINISHED_BODY);
      spec.emptyIcon = Theme::EmptyIcon::Finished;
    }
  }
  panelHits = GUI.bookPanelLayout(renderer);
  GUI.drawBookPanel(renderer, spec, panelHits);
}
