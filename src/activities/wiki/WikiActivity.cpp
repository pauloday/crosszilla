#include "WikiActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>

#include "CalculatorActivity.h"
#include "CrossPointState.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "WikiArticleActivity.h"
#include "WikiFold.h"
#include "activities/ActivityManager.h"
#include "activities/reader/DictionaryDefinitionActivity.h"
#include "components/DragLine.h"
#include "components/FocusVisibility.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/StatusLine.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "fontIds.h"

namespace {
constexpr size_t TYPED_MAX = 80;
// The search waits until the typing pauses: the frame with its results takes longer than one with a letter.
constexpr uint32_t PAUSE_MS = 700;
// Going on with a search runs between looks at the input, this long at a time.
constexpr uint32_t SEARCH_STEP_MS = 40;

// Design px.
constexpr int LIST_TOP = 113;  // under the search line, with a dotted line on top
constexpr int LIST_TOP_LANDSCAPE = 56;
constexpr int TWO_LINES = 55;
constexpr int ONE_LINE = 44;
constexpr int ROW_SQUEEZE = 6;  // that the rows of a list may lose together so that one more fits
constexpr int STRIP = 57;
constexpr int STRIP_DOT = 5;
constexpr int STRIP_ICON = 17;
constexpr int STRIP_ICON_SIZE = 20;
constexpr int STRIP_LABEL = 38;
constexpr int SIDE = 16;
constexpr int CHECK_COLUMN = 24;   // as the icons of other lists
constexpr int CHECK_TAP = 46;      // from the side of the screen
constexpr int EMPTY_ICON_MIN = 200;  // the least height of a list for a message with an icon

// For repeat().
constexpr int STEP_ARTICLE = 1;
constexpr int STEP_WORD = 2;
constexpr int STEP_CALCULATOR = 3;

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

// In the box of an icon.
void drawCheck(const GfxRenderer& r, const int x, const int y, const bool on) {
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  if (on) {
    drawMaskArt(r, icon_k_square_check, UI_ICON_SRC, x, y, D(CHECK_COLUMN), true);
    return;
  }
  const int inset = D(2);
  const int size = D(CHECK_COLUMN) - 2 * inset;
  const int line = D(2);
  r.fillRoundedRect(x + inset, y + inset, size, size, D(5), Color::Black);
  r.fillRoundedRect(x + inset + line, y + inset + line, size - 2 * line, size - 2 * line, D(3), Color::White);
}
}  // namespace

WikiActivity::WikiActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const bool resume)
    : KeyboardEntryActivity("Wiki", renderer, mappedInput, TYPED_MAX),
      resume_(resume),
      sources_([this](const char* text) {
        if (text) {
          statusline::show(this->renderer, text);
        } else {
          statusline::clear();
        }
      }) {}

void WikiActivity::onEnter() {
  KeyboardEntryActivity::onEnter();
  {
    RenderLock lock(*this);
    sources_.open();
    list();
  }
  if (resume_) openLastRead();
}

// --- what is listed ---

bool WikiActivity::twoLines() const { return !inSources_ && !WikiSources::isWiki(source_); }

WikiActivity::Layout WikiActivity::layout() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  Layout at;
  const bool wide = inLandscape();
  const Rect content = UITheme::getContentArea(renderer);
  int bottom = keysOpen() ? keyboardRect().y : renderer.getScreenHeight();
  if (!wide) {
    at.strip = Rect(0, bottom - D(STRIP), renderer.getScreenWidth(), D(STRIP));
    bottom = at.strip.y;
  }
  const int top = wide ? content.y + D(LIST_TOP_LANDSCAPE) : D(LIST_TOP);
  at.list = Rect(content.x, top, content.width, std::max(1, bottom - top));
  at.twoLines = twoLines();
  at.rows = std::max(1, (at.list.height + D(ROW_SQUEEZE)) / D(at.twoLines ? TWO_LINES : ONE_LINE));
  return at;
}

void WikiActivity::fillPlaceholder() {
  if (inSources_) {
    setPlaceholder(tr(STR_WIKI_FIND_SOURCE));
    return;
  }
  switch (source_) {
    case WikiSources::ALL:
      setPlaceholder(tr(STR_SEARCH));
      break;
    case WikiSources::SAVED:
      setPlaceholder(tr(STR_WIKI_SEARCH_SAVED));
      break;
    case WikiSources::BOOKS:
      setPlaceholder(tr(STR_WIKI_SEARCH_BOOKS));
      break;
    case WikiSources::DICTIONARY:
      setPlaceholder(tr(STR_WIKI_SEARCH_DICTIONARY));
      break;
    default: {
      char text[96];
      snprintf(text, sizeof(text), tr(STR_WIKI_SEARCH_FORMAT), sources_.name(source_).c_str());
      setPlaceholder(text);
      break;
    }
  }
}

uint32_t WikiActivity::listSize() {
  return inSources_ ? static_cast<uint32_t>(listedSources_.size()) : sources_.size();
}

void WikiActivity::readRows() {
  const Layout at = layout();
  const auto fit = static_cast<uint32_t>(at.rows);
  size_ = listSize();
  top_ = std::min(top_, size_ > fit ? size_ - fit : 0);
  rows_.clear();
  items_.clear();
  if (inSources_) {
    for (uint32_t i = top_; i < std::min(size_, top_ + fit); ++i) {
      const int source = listedSources_[i];
      rows_.push_back(Row{sources_.name(source), {}, sources_.amount(source), source});
    }
  } else {
    items_ = sources_.rows(top_, fit);
    for (const WikiItem& item : items_) rows_.push_back(Row{item.title, item.sub, item.right});
  }
  cursor_ = std::clamp(cursor_, 0, std::max(0, static_cast<int>(rows_.size()) - 1));
}

void WikiActivity::list() {
  listed_ = seen_ = typed();
  top_ = 0;
  cursor_ = 0;
  searching_ = false;
  fillPlaceholder();
  if (inSources_) {
    const std::string wanted = wiki::foldKey(listed_);
    listedSources_.clear();
    for (int i = 0; i < sources_.count(); ++i) {
      if (wanted.empty() || wiki::startsWord(wiki::foldKey(sources_.name(i)), wanted)) listedSources_.push_back(i);
    }
  } else {
    const uint32_t start = millis();
    sources_.show(source_, listed_);
    searching_ = !wiki::foldKey(listed_).empty();
    sizeBefore_ = sources_.size();
    LOG_DBG("WIKI", "%u rows in %lu ms", static_cast<unsigned>(sizeBefore_), millis() - start);
  }
  readRows();
}

void WikiActivity::refresh() {
  {
    RenderLock lock(*this);
    list();
  }
  requestWholeFrame();
}

void WikiActivity::onKeysMoved() {
  {
    RenderLock lock(*this);
    readRows();
  }
  requestWholeFrame();
}

void WikiActivity::scroll(const int delta) {
  {
    RenderLock lock(*this);
    const uint32_t before = top_;
    // Entries of the dictionary with the same word are one row.
    const bool words = !inSources_ && source_ == WikiSources::DICTIONARY && listed_.empty();
    if (words && delta > 0 && delta < static_cast<int>(items_.size())) {
      top_ = items_[delta].id;
    } else if (words && delta > 0 && delta <= layout().rows && !items_.empty()) {
      top_ = items_.back().id + 1;
    } else {
      top_ = static_cast<uint32_t>(std::max<int64_t>(0, static_cast<int64_t>(top_) + delta));
    }
    readRows();
    if (top_ == before) return;
  }
  requestWholeFrame();
}

void WikiActivity::moveCursor(const int delta) {
  const int to = cursor_ + delta;
  if (to < 0 || to >= static_cast<int>(rows_.size())) {
    scroll(delta < 0 ? -layout().rows : layout().rows);
    RenderLock lock(*this);
    if (delta < 0) {
      cursor_ = top_ == 0 && to < 0 ? 0 : static_cast<int>(rows_.size()) - 1;
    } else if (!rows_.empty()) {
      cursor_ = top_ + rows_.size() >= size_ ? static_cast<int>(rows_.size()) - 1 : 0;
    }
  } else {
    RenderLock lock(*this);
    cursor_ = to;
  }
  requestWholeFrame();
}

// --- the strip ---

int WikiActivity::buttonSource(const Button button) const {
  switch (button) {
    case Button::Wikipedia:
      return sources_.wikipedia();
    case Button::Dictionary:
      return WikiSources::DICTIONARY;
    case Button::LastChosen:
      return sources_.lastChosen();
    default:
      return WikiSources::ALL;
  }
}

int WikiActivity::buttons(Button (&out)[BUTTONS]) const {
  int count = 0;
  if (sources_.wikipedia() != WikiSources::ALL) out[count++] = Button::Wikipedia;
  for (const Button button : {Button::Dictionary, Button::Calculator, Button::LastChosen, Button::Sources}) {
    out[count++] = button;
  }
  return count;
}

bool WikiActivity::isOn(const Button button) const {
  if (inSources_) return button == Button::Sources;
  return source_ != WikiSources::ALL && buttonSource(button) == source_;
}

void WikiActivity::press(const Button button) {
  if (button == Button::Calculator) {
    openCalculator();
  } else if (button == Button::Sources) {
    showSources(!inSources_);
  } else {
    select(isOn(button) ? WikiSources::ALL : buttonSource(button));
  }
}

void WikiActivity::select(const int source) {
  if (inSources_) setTyped(searchBefore_);
  {
    RenderLock lock(*this);
    inSources_ = false;
    source_ = source;
    sources_.choose(source);
  }
  refresh();
}

void WikiActivity::showSources(const bool shown) {
  if (shown) {
    searchBefore_ = typed();
    setTyped({});
  } else {
    setTyped(searchBefore_);
  }
  {
    RenderLock lock(*this);
    inSources_ = shown;
    // Out of the list, the search goes through all sources that are checked.
    source_ = WikiSources::ALL;
  }
  refresh();
}

// --- input ---

bool WikiActivity::handleTap(const int x, const int y) {
  Theme::LibraryHeaderLayout header;
  {
    RenderLock lock(*this);
    header = header_;
  }
  navstrip::Place place;
  if (header.placeAt(x, y, place)) {
    haptic_feedback::touchAction();
    if (place != navstrip::Place::Wiki) {
      activityManager.goToPlace(place);
    } else {
      openLastRead();  // as the book icon does in the book list
    }
    return true;
  }
  const Layout at = layout();
  if (contains(at.strip, x, y)) {
    Button all[BUTTONS];
    const int count = buttons(all);
    haptic_feedback::touchAction();
    press(all[std::clamp((x - at.strip.x) * count / at.strip.width, 0, count - 1)]);
    return true;
  }
  if (contains(at.list, x, y)) {
    const int row = (y - at.list.y) * at.rows / at.list.height;
    if (row < static_cast<int>(rows_.size())) {
      haptic_feedback::touchAction();
      activate(row, x < at.list.x + designToLogical(renderer, CHECK_TAP));
    }
    return true;
  }
  return false;
}

bool WikiActivity::handleScrollbar() {
  int rows = 0;
  if (!scrollbar_.handle(renderer, mappedInput, rows)) return false;
  if (scrollbar_.dragging()) return true;
  if (rows != 0) {
    scroll(rows);
  } else if (dragline::shown()) {
    requestWholeFrame();
  }
  return true;
}

bool WikiActivity::handleAround() {
  if (handleScrollbar()) return true;
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y) && handleTap(x, y)) return true;
  const Layout shown = layout();
  int rows = 0;
  if (scrollbar_.dragList(renderer, mappedInput,
                          [&](const int moved) { return rowsForSwipeTravel(moved, shown.pitch(), shown.rows); }, rows)) {
    if (rows != 0) {
      scroll(rows);
    } else if (dragline::shown() && !scrollbar_.draggingList()) {
      requestWholeFrame();
    }
    return true;
  }
  int startY = 0;
  int travel = 0;
  const auto swipe = mappedInput.wasSwipe(nullptr, &startY, &travel);
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    const Layout at = layout();
    if (startY < at.list.y + at.list.height) {
      const int rows = rowsForSwipeTravel(travel, at.pitch(), at.rows);
      scroll(swipe == MappedInputManager::SwipeDir::Up ? rows : -rows);
      return true;
    }
  }
  using B = MappedInputManager::Button;
  if (mappedInput.wasPressed(B::NavNext) || mappedInput.wasPressed(B::NavPrevious)) {
    moveCursor(mappedInput.wasPressed(B::NavNext) ? 1 : -1);
    return true;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    if (cursor_ < static_cast<int>(rows_.size())) activate(cursor_, false);
    return true;
  }

  if (typed() != seen_) {
    seen_ = typed();
    typedAt_ = millis();
    searching_ = false;
  } else if (seen_ != listed_) {
    if (millis() - typedAt_ >= PAUSE_MS && !mappedInput.isScreenTouchHeld(x, y)) refresh();
  } else if (searching_ && !mappedInput.isScreenTouchHeld(x, y)) {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) return false;
    const uint32_t start = millis();
    while (searching_ && millis() - start < SEARCH_STEP_MS) searching_ = sources_.searchOn();
    if (!searching_ && sources_.size() != sizeBefore_) {
      readRows();
      lock.unlock();
      requestWholeFrame();
    }
  }
  return false;
}

void WikiActivity::onBackButton() {
  if (!typed().empty()) {
    setTyped({});
    refresh();
  } else if (inSources_) {
    showSources(false);
  } else if (source_ != WikiSources::ALL) {
    select(WikiSources::ALL);
  } else if (APP_STATE.lastContent != CrossPointState::Content::Wiki) {
    onGoHome();
  } else if (!openLastRead()) {
    activityManager.goToLibrary();
  }
}

void WikiActivity::activate(const int row, const bool onCheck) {
  if (!inSources_) {
    openItem(items_[row]);
    return;
  }
  const int source = rows_[row].source;
  if (!onCheck || source == WikiSources::SAVED) {
    select(source);
    return;
  }
  {
    RenderLock lock(*this);
    sources_.toggle(source);
  }
  requestWholeFrame();
}

// --- what a row opens ---

void WikiActivity::start(std::unique_ptr<Activity> screen) {
  leaveKeys();
  startActivityForResult(std::move(screen), [this](const ActivityResult&) {
    // The article just read is now the first of the recent ones, and it may have been saved.
    const uint32_t top = source_ == WikiSources::ALL && listed_.empty() ? 0 : top_;
    const std::string typedNow = typed();
    if (typedNow != listed_) return;  // the search comes with the next pass
    RenderLock lock(*this);
    list();
    top_ = top;
    readRows();
  });
}

void WikiActivity::openItem(WikiItem item) {
  if (item.kind == WikiItem::Kind::Word) {
    openWord(item.title, item.location);
    return;
  }
  std::string book;
  {
    RenderLock lock(*this);
    sources_.choose(item.source);
    if (item.kind == WikiItem::Kind::Book) {
      book = sources_.bookPath(item);
      sources_.closeBooks();
    }
  }
  if (item.kind == WikiItem::Kind::Article) {
    openArticle(item.source, item.id, item.position);
  } else if (!book.empty()) {
    leaveKeys();
    onSelectBook(book);
  }
}

bool WikiActivity::openArticle(const int source, const uint32_t article, const uint32_t position) {
  auto screen =
      makeUniqueNoThrow<WikiArticleActivity>(renderer, mappedInput, sources_.archive(source), article, position);
  if (!screen) {
    LOG_ERR("WIKI", "OOM: article screen");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_ARTICLE, std::to_string(article) + " " + sources_.key(source)});
  start(std::move(screen));
  return true;
}

bool WikiActivity::openWord(const std::string& word, const DictLocation& location) {
  std::string headword;
  std::string text;
  Dictionary& dictionary = sources_.dictionary();
  auto result = Dictionary::LookupResult::NotFound;
  {
    RenderLock lock(*this);
    // The lookup joins all entries of a word. It leaves signs out at the ends of one, so it can end up at another.
    if ((!dictionary.lookup(word.c_str(), text, headword, &result) || wiki::foldKey(headword) != wiki::foldKey(word)) &&
        location.found) {
      headword = word;
      if (!dictionary.readDefinition(location, text, &result)) text.clear();
    }
  }
  if (text.empty()) {
    const bool memory = result == Dictionary::LookupResult::LowMemory;
    statusline::set(memory ? tr(STR_DICT_LOW_MEMORY) : tr(STR_DICT_READ_FAILED), statusline::Tone::Note,
                    statusline::NOTE_MS);
    requestWholeFrame();
    return false;
  }
  auto screen = makeUniqueNoThrow<DictionaryDefinitionActivity>(renderer, mappedInput, std::move(headword),
                                                                std::move(text), dictionary.definitionsAreHtml());
  if (!screen || !screen->enableLookup(dictionary, std::string(word))) {
    LOG_ERR("WIKI", "OOM: definition screen");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_WORD, word});
  start(std::move(screen));
  return true;
}

void WikiActivity::openCalculator() {
  auto screen = makeUniqueNoThrow<CalculatorActivity>(renderer, mappedInput);
  if (!screen) {
    LOG_ERR("WIKI", "OOM: calculator");
    return;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_CALCULATOR, {}});
  start(std::move(screen));
}

bool WikiActivity::openLastRead() {
  WikiItem last;
  {
    RenderLock lock(*this);
    if (!sources_.lastRead(last)) return false;
  }
  return openArticle(last.source, last.id, last.position);
}

// --- the state kept while the reader is off ---

void WikiActivity::saveState(const JsonObject state) const {
  KeyboardEntryActivity::saveState(state);
  state["keys"] = keysOpen();
  state["source"] = sources_.key(source_);
  state["sources"] = inSources_;
  state["before"] = searchBefore_;
  state["top"] = top_;
}

bool WikiActivity::restoreState(const JsonObjectConst state) {
  if (!KeyboardEntryActivity::restoreState(state)) return false;
  openKeys(state["keys"] | true);
  RenderLock lock(*this);
  source_ = sources_.find(state["source"] | "");
  inSources_ = state["sources"] | false;
  searchBefore_ = state["before"] | "";
  list();
  top_ = state["top"] | 0u;
  readRows();
  return true;
}

bool WikiActivity::repeat(const screenstate::Step& step, const std::string&) {
  if (step.kind != screenstate::Step::Kind::Action) return false;
  if (step.index == STEP_CALCULATOR) {
    openCalculator();
    return true;
  }
  if (step.index == STEP_WORD) return openWord(step.what, {});
  if (step.index != STEP_ARTICLE) return false;
  const size_t space = step.what.find(' ');
  const int source = space == std::string::npos ? WikiSources::ALL : sources_.find(step.what.substr(space + 1));
  // The article finds its own place in it.
  return WikiSources::isWiki(source) && openArticle(source, strtoul(step.what.c_str(), nullptr, 10), 0);
}

// --- drawing ---

void WikiActivity::drawAround() {
  const Layout at = layout();
  const int line = designToLogical(renderer, 1);
  header_ = Theme::LibraryHeaderLayout();
  scrollbar_.hide();
  if (!inLandscape()) {
    const auto& metrics = UITheme::getMetrics();
    GUI.drawLibraryHeader(
        renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)},
        /*divider=*/false, navstrip::Place::Wiki, header_, /*battery=*/true);
  }
  themeDottedHLine(renderer, at.list.x, at.list.y, at.list.width, line);
  if (rows_.empty()) {
    drawEmpty(at.list);
  } else {
    drawRows(at);
  }
  if (at.strip.width > 0) drawStrip(at.strip);
}

void WikiActivity::drawRows(const Layout& at) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int count = std::min(at.rows, static_cast<int>(rows_.size()));
  const bool bar = size_ > static_cast<uint32_t>(count);
  // The end of the rows goes a little under the scrollbar, which covers it.
  const int touchWidth = at.list.width - (bar ? ListScrollbar::width(renderer) : 0);
  const int width = touchWidth + (bar ? D(ListScrollbar::ROW_OVERLAP) : 0);
  Rect cells[16];
  for (int i = 0; i < count; ++i) {
    const Row& row = rows_[i];
    const int y = at.list.y + at.list.height * i / at.rows;
    const Rect cell(at.list.x, y, width, at.list.y + at.list.height * (i + 1) / at.rows - y);
    if (i < static_cast<int>(std::size(cells))) cells[i] = Rect(cell.x, cell.y, touchWidth, cell.height);
    Theme::ListRowSpec spec;
    spec.title = row.title.c_str();
    spec.description = at.twoLines ? row.sub.c_str() : nullptr;
    spec.descriptionLines = 1;
    spec.value = row.right.c_str();
    spec.compact = at.twoLines;
    spec.inkValue = true;
    spec.markColumn = inSources_;
    spec.divider = i + 1 < at.rows;
    // The row's line is at its bottom; the one on top of the list is above the first row.
    GUI.drawRowListRow(renderer, Rect(cell.x, cell.y + D(1), cell.width, cell.height), spec,
                       i == cursor_ && !focusvis::hidden());
    if (!inSources_) continue;
    const int middle = cell.y + D(1) + (cell.height - D(1)) / 2;
    const int column = cell.x + D(SIDE);
    if (row.source == WikiSources::SAVED) {
      drawMaskArt(renderer, icon_k_bookmark, UI_ICON_SRC, column, middle - D(CHECK_COLUMN) / 2, D(CHECK_COLUMN), true);
    } else {
      drawCheck(renderer, column, middle - D(CHECK_COLUMN) / 2, sources_.isChecked(row.source));
    }
  }
  scrollbar_.draw(renderer, at.list, static_cast<int>(std::min<uint32_t>(size_, INT32_MAX)), count,
                  static_cast<int>(std::min<uint32_t>(top_, INT32_MAX)));
  for (int i = 0; i < std::min<int>(count, std::size(cells)); ++i) {
    const Rect& cell = cells[i];
    if (!inSources_ || rows_[i].source == WikiSources::SAVED) {
      inputfeedback::target(renderer, cell);
      continue;
    }
    const int check = D(CHECK_TAP);
    inputfeedback::target(renderer, Rect(cell.x, cell.y, check, cell.height));
    inputfeedback::target(renderer, Rect(cell.x + check, cell.y, cell.width - check, cell.height));
  }
}

void WikiActivity::drawStrip(const Rect& strip) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  renderer.fillRect(strip.x, strip.y, strip.width, strip.height, false);
  themeDottedHLine(renderer, strip.x, strip.y, strip.width, D(1));
  Button all[BUTTONS];
  const int count = buttons(all);
  for (int i = 0; i < count; ++i) {
    const int x = strip.x + strip.width * i / count;
    const Rect cell(x, strip.y, strip.x + strip.width * (i + 1) / count - x, strip.height);
    const int middle = cell.x + cell.width / 2;
    const int source = buttonSource(all[i]);
    const MaskArt* icon = &icon_k_file_text;
    std::string label;
    switch (all[i]) {
      case Button::Calculator:
        icon = &icon_k_calculator;
        label = tr(STR_CALCULATOR);
        break;
      case Button::Sources:
        icon = &icon_k_list_checks;
        label = tr(STR_WIKI_SOURCES);
        break;
      default:
        if (source == WikiSources::DICTIONARY) icon = &icon_k_book_a;
        if (source == WikiSources::BOOKS) icon = &icon_k_book_open;
        if (source == WikiSources::SAVED) icon = &icon_k_bookmark;
        label = sources_.name(source);
        break;
    }
    if (isOn(all[i])) {
      const int dot = D(DOT_MEDIUM);
      renderer.fillRoundedRect(middle - dot / 2, cell.y + D(STRIP_DOT), dot, dot, dot / 2, Color::Black);
    }
    const int size = D(STRIP_ICON_SIZE);
    drawMaskArt(renderer, *icon, UI_ICON_SRC, middle - size / 2, cell.y + D(STRIP_ICON), size, true);
    constexpr auto BOLD = EpdFontFamily::BOLD;
    label = renderer.truncatedText(SMALL_FONT_ID, label.c_str(), cell.width - D(2), BOLD);
    renderer.drawText(SMALL_FONT_ID, middle - renderer.getTextWidth(SMALL_FONT_ID, label.c_str(), BOLD) / 2,
                      cell.y + D(STRIP_LABEL), label.c_str(), true, BOLD);
    inputfeedback::target(renderer, cell);
  }
}

void WikiActivity::drawEmpty(const Rect& area) {
  using Icon = Theme::EmptyIcon;
  Icon icon = Icon::File;
  const char* title = tr(STR_WIKI_NO_RESULTS);
  const char* body = nullptr;
  if (inSources_ || !listed_.empty()) {
    if (!inSources_ && source_ == WikiSources::ALL && !sources_.anyChecked()) {
      icon = Icon::List;
      title = tr(STR_WIKI_NO_SOURCES);
      body = tr(STR_WIKI_NO_SOURCES_BODY);
    } else if (!inSources_ && source_ == WikiSources::DICTIONARY && !sources_.hasDictionary()) {
      icon = Icon::SdCard;
      title = tr(STR_STATUS_NO_DICTIONARY);
      body = tr(STR_WIKI_NO_DICTIONARY_BODY);
    }
  } else if (source_ == WikiSources::DICTIONARY) {
    icon = Icon::SdCard;
    title = tr(STR_STATUS_NO_DICTIONARY);
    body = tr(STR_WIKI_NO_DICTIONARY_BODY);
  } else if (source_ == WikiSources::SAVED) {
    icon = Icon::List;
    title = tr(STR_WIKI_NO_SAVED);
    body = tr(STR_WIKI_NO_SAVED_BODY);
  } else if (source_ == WikiSources::ALL) {
    icon = sources_.hasWikis() ? Icon::Unread : Icon::SdCard;
    title = sources_.hasWikis() ? tr(STR_WIKI_NO_RECENT) : tr(STR_WIKI_EMPTY);
    body = sources_.hasWikis() ? tr(STR_WIKI_NO_RECENT_BODY) : tr(STR_WIKI_EMPTY_BODY);
  }
  if (area.height < designToLogical(renderer, EMPTY_ICON_MIN)) {
    icon = Icon::None;
    body = nullptr;
  }
  GUI.drawEmptyState(renderer, area, icon, title, body);
}
