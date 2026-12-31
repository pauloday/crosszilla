#include "WikiActivity.h"

#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <utility>

#include "CalculatorActivity.h"
#include "CrossPointState.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "WikiArticleActivity.h"
#include "WikiFold.h"
#include "activities/ActivityManager.h"
#include "activities/reader/DictionaryDefinitionActivity.h"
#include "components/FocusVisibility.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "connections/ConnectScreen.h"
#include "connections/ConnectionsActivity.h"
#include "fontIds.h"
#include "mail/MailFromActivity.h"
#include "mail/MailWriteActivity.h"
#include "texts/ConversationActivity.h"

namespace {
constexpr size_t TYPED_MAX = 80;
// The search waits until the typing pauses: the frame with its results takes longer than one with a letter.
constexpr uint32_t PAUSE_MS = 700;
// Going on with a search runs between looks at the input, this long at a time.
constexpr uint32_t SEARCH_STEP_MS = 40;
// Between two frames while a search goes on.
constexpr uint32_t SHOW_EACH_MS = 1500;

// Design px.
constexpr int LIST_TOP = 113;  // under the search line, with a dotted line on top
constexpr int LIST_TOP_LANDSCAPE = 56;
constexpr int TWO_LINES = 55;
constexpr int ONE_LINE = 44;
constexpr int ROW_SQUEEZE = 6;  // that the rows of a list may lose together so that one more fits
constexpr int LINE_BUTTON = 48;        // an icon beside the search line
constexpr int LINE_BUTTONS_RIGHT = 57;  // from the right side: the clock
constexpr int LINE_BUTTONS_TOP = 57;
constexpr int LINE_BUTTON_ICON = 24;
constexpr int LINE_BUTTONS_GAP = 6;
constexpr int SIDE = 16;
constexpr int CHECK_TAP = 46;      // from the side of the screen
constexpr int EMPTY_ICON_MIN = 200;  // the least height of a list for a message with an icon

// For repeat().
constexpr int STEP_ARTICLE = 1;
constexpr int STEP_WORD = 2;
constexpr int STEP_CALCULATOR = 3;
constexpr int STEP_LETTER = 4;
constexpr int STEP_CONVERSATION = 5;
constexpr int STEP_WRITE = 6;
constexpr int STEP_WHOM = 7;
constexpr int STEP_SUBJECT = 8;
constexpr int STEP_CONNECTIONS = 9;

constexpr size_t ADDRESS_MAX = 120;
constexpr size_t SUBJECT_MAX = 150;

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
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

bool WikiActivity::twoLines() const { return !inSources_ && !WikiSources::isArchive(source_); }

// These are looked through, the others searched.
bool WikiActivity::hasKeys() const {
  if (inSources_) return false;
  return source_ == WikiSources::ALL || source_ == WikiSources::DICTIONARY || source_ == WikiSources::BOOKS ||
         source_ == WikiSources::MAP || (WikiSources::isArchive(source_) && !sources_.isSite(source_));
}

Rect WikiActivity::refreshButton() const {
  if (inLandscape() || inSources_ || part() != Button::Communication || source_ == WikiSources::TEXTS) {
    return Rect();
  }
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  return Rect(renderer.getScreenWidth() - D(LINE_BUTTONS_RIGHT + LINE_BUTTON), D(LINE_BUTTONS_TOP), D(LINE_BUTTON),
              D(LINE_BUTTON));
}

Rect WikiActivity::writeButton() const {
  if (inLandscape() || part() != Button::Communication) return Rect();
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int right = LINE_BUTTONS_RIGHT + (source_ == WikiSources::TEXTS ? 1 : 2) * LINE_BUTTON;
  return Rect(renderer.getScreenWidth() - D(right), D(LINE_BUTTONS_TOP), D(LINE_BUTTON), D(LINE_BUTTON));
}

KeyboardEntryActivity::Entry WikiActivity::entry() const {
  Entry line = KeyboardEntryActivity::entry();
  const Rect button = writeButton();
  if (button.width > 0) line.area.width = button.x - designToLogical(renderer, LINE_BUTTONS_GAP) - line.area.x;
  return line;
}

WikiActivity::Layout WikiActivity::layout() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  Layout at;
  const bool wide = inLandscape();
  const Rect content = UITheme::getContentArea(renderer);
  int bottom = keysOpen() ? keyboardRect().y : renderer.getScreenHeight();
  if (!wide) {
    const int height = localstrip::height(renderer);
    at.strip = Rect(0, bottom - height, renderer.getScreenWidth(), height);
    bottom = at.strip.y;
  }
  const int top = wide ? content.y + D(LIST_TOP_LANDSCAPE) : D(LIST_TOP);
  at.list = Rect(content.x, top, content.width, std::max(1, bottom - top));
  at.twoLines = twoLines();
  const int row = D(at.twoLines ? TWO_LINES : ONE_LINE);
  const auto fit = [&] { return std::max(1, (at.list.height + D(ROW_SQUEEZE)) / row); };
  at.rows = fit();
  const int line = localstrip::pagerHeight(renderer);
  if (size_ > static_cast<uint32_t>(at.rows) && at.list.height - line >= row - D(ROW_SQUEEZE)) {
    at.paged = true;
    at.list.height -= line;
    at.rows = fit();
  }
  return at;
}

void WikiActivity::fillPlaceholder() {
  if (inSources_) {
    setPlaceholder(tr(STR_WIKI_FIND_SOURCE));
    return;
  }
  switch (source_) {
    case WikiSources::ALL:
    case WikiSources::COMMUNICATION:  // there is no room for more beside its two icons
      setPlaceholder(tr(STR_SEARCH));
      break;
    case WikiSources::REFERENCE:
      setPlaceholder(tr(STR_WIKI_SEARCH_REFERENCE));
      break;
    case WikiSources::SAVED:
      setPlaceholder(tr(STR_WIKI_SEARCH_SAVED));
      break;
    case WikiSources::MAIL:
      setPlaceholder(tr(STR_WIKI_SEARCH_MAIL));
      break;
    case WikiSources::TEXTS:
      setPlaceholder(tr(STR_WIKI_SEARCH_TEXTS));
      break;
    case WikiSources::SITES:
      setPlaceholder(tr(STR_WIKI_SEARCH_SITES));
      break;
    case WikiSources::BOOKS:
      setPlaceholder(tr(STR_WIKI_SEARCH_BOOKS));
      break;
    case WikiSources::MAP:
      setPlaceholder(tr(STR_WIKI_SEARCH_MAP));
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
  size_ = listSize();
  const auto fit = static_cast<uint32_t>(layout().rows);
  top_ = size_ == 0 ? 0 : std::min(top_, size_ - 1) / fit * fit;
  rows_.clear();
  items_.clear();
  if (inSources_) {
    for (uint32_t i = top_; i < std::min(size_, top_ + fit); ++i) {
      const int source = listedSources_[i];
      rows_.push_back(Row{sources_.name(source), {}, sources_.amount(source), source});
    }
  } else {
    items_ = sources_.rows(top_, fit);
    // Entries of the dictionary with the same word are one row, so that these can go on into the next page.
    if (source_ == WikiSources::DICTIONARY && listed_.empty()) {
      while (items_.size() > 1 && items_.back().id >= top_ + fit) items_.pop_back();
    }
    // Where the list has more than one kind of thing, an icon tells them apart. A dot marks what is new, but not where
    // only that is listed.
    const bool mixed = source_ <= WikiSources::SAVED;
    const bool dots = part() == Button::Communication;
    const auto icon = [this](const WikiItem& item) {
      switch (item.kind) {
        case WikiItem::Kind::Mail:
          return &icon_k_mail;
        case WikiItem::Kind::Text:
          return &icon_k_message_square;
        case WikiItem::Kind::Word:
          return &icon_k_book_a;
        case WikiItem::Kind::Book:
          return &icon_k_book_open;
        case WikiItem::Kind::Marker:
        case WikiItem::Kind::Place:
          return &icon_k_map_pin;
        case WikiItem::Kind::Sum:
          return &icon_k_calculator;
        case WikiItem::Kind::Source:
          if (item.source == WikiSources::DICTIONARY) return &icon_k_book_a;
          break;
        case WikiItem::Kind::Article:
          break;
      }
      return sources_.isSite(item.source) ? &icon_k_app_window : &icon_k_file_text;
    };
    for (const WikiItem& item : items_) {
      rows_.push_back(Row{item.title, item.sub, item.right, 0, mixed ? icon(item) : nullptr, dots && item.unread});
    }
  }
  cursor_ = std::clamp(cursor_, 0, std::max(0, static_cast<int>(rows_.size()) - 1));
}

void WikiActivity::list() {
  pager_.closeGrid();
  listed_ = seen_ = typed();
  top_ = 0;
  cursor_ = 0;
  searching_ = false;
  fillPlaceholder();
  if (inSources_) {
    const std::string wanted = wiki::foldKey(listed_);
    listedSources_.clear();
    for (const int i : sources_.listed()) {
      if (wanted.empty() || wiki::startsWord(wiki::foldKey(sources_.name(i)), wanted)) listedSources_.push_back(i);
    }
  } else {
    const uint32_t start = millis();
    sources_.show(source_, listed_);
    searching_ = sources_.searching();
    shownAt_ = millis();
    LOG_DBG("WIKI", "%u rows in %lu ms", static_cast<unsigned>(sources_.size()), millis() - start);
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

bool WikiActivity::turnTo(const int64_t row) {
  if (row < 0 || row >= static_cast<int64_t>(size_)) return false;
  const uint32_t before = top_;
  top_ = static_cast<uint32_t>(row);
  readRows();
  return top_ != before;
}

void WikiActivity::turn(const int pages) {
  {
    RenderLock lock(*this);
    if (!turnTo(static_cast<int64_t>(top_) + static_cast<int64_t>(pages) * layout().rows)) return;
  }
  requestWholeFrame();
}

void WikiActivity::moveCursor(const int delta) {
  {
    RenderLock lock(*this);
    pager_.closeGrid();
    const int to = cursor_ + delta;
    if (to >= 0 && to < static_cast<int>(rows_.size())) {
      cursor_ = to;
    } else if (turnTo(static_cast<int64_t>(top_) + static_cast<int64_t>(delta) * layout().rows)) {
      cursor_ = delta < 0 ? std::max(0, static_cast<int>(rows_.size()) - 1) : 0;
    }
  }
  requestWholeFrame();
}

// --- the strip ---

WikiActivity::Button WikiActivity::part() const {
  if (inSources_) return Button::Sources;
  switch (source_) {
    case WikiSources::COMMUNICATION:
    case WikiSources::MAIL:
    case WikiSources::TEXTS:
      return Button::Communication;
    case WikiSources::ALL:
    case WikiSources::SAVED:
    case WikiSources::BOOKS:
    case WikiSources::MAP:
      return localstrip::NONE;
    default:
      return Button::Reference;
  }
}

void WikiActivity::press(const Button button) {
  switch (button) {
    case Button::Calculator:
      openCalculator();
      break;
    case Button::Connections:
      openConnections();
      break;
    case Button::Sources:
      showSources(!inSources_);
      break;
    case Button::Communication:
    case Button::Reference: {
      // A second tap goes back to everything.
      const int group = button == Button::Reference ? WikiSources::REFERENCE : WikiSources::COMMUNICATION;
      select(source_ == group && !inSources_ ? WikiSources::ALL : group);
      break;
    }
  }
}

void WikiActivity::showChosen() {
  {
    RenderLock lock(*this);
    list();
  }
  openKeys(hasKeys());
  requestWholeFrame();
}

void WikiActivity::select(const int source) {
  // What was typed to find a site is not looked for in it.
  if (inSources_) {
    setTyped(searchBefore_);
  } else if (source >= 0) {
    setTyped({});
  }
  {
    RenderLock lock(*this);
    inSources_ = false;
    source_ = source;
  }
  showChosen();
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
  showChosen();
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
  if (contains(writeButton(), x, y)) {
    haptic_feedback::touchAction();
    askWhom();
    return true;
  }
  if (contains(refreshButton(), x, y)) {
    haptic_feedback::touchAction();
    getMail();
    return true;
  }
  const Layout at = layout();
  if (contains(at.strip, x, y)) {
    haptic_feedback::touchAction();
    press(localstrip::at(at.strip, x));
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

bool WikiActivity::handlePager() {
  int row = 0;
  const auto touch = pager_.handle(renderer, mappedInput, row);
  if (touch == ListPager::Touch::None) return false;
  if (touch == ListPager::Touch::Turn) {
    RenderLock lock(*this);
    turnTo(row);
  }
  if (touch != ListPager::Touch::Taken) requestWholeFrame();
  return true;
}

bool WikiActivity::handleAround() {
  if (handlePager()) return true;
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y) && handleTap(x, y)) return true;
  int startY = 0;
  using Dir = MappedInputManager::SwipeDir;
  const Dir swipe = mappedInput.wasSwipe(nullptr, &startY);
  const Layout at = layout();
  // The keyboard has swipes of its own.
  if (swipe != Dir::None && startY < at.list.y + at.list.height + (at.paged ? ListPager::height(renderer) : 0)) {
    pager_.closeGrid();
    turn(swipe == Dir::Left || swipe == Dir::Up ? 1 : -1);
    return true;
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
    searchOn();
  }
  return false;
}

void WikiActivity::searchOn() {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  const uint32_t start = millis();
  while (searching_ && millis() - start < SEARCH_STEP_MS) {
    searching_ = sources_.searchOn([] { return gpio.rawInputActive(); });
  }
  // More rows for the page on screen are shown as they come; the number of pages once it is known.
  const uint32_t size = sources_.size();
  const bool wanted = searching_ ? size != size_ && size_ < top_ + static_cast<uint32_t>(layout().rows)
                                 : size != size_ || size == 0;
  if (!wanted || (searching_ && millis() - shownAt_ < SHOW_EACH_MS)) return;
  shownAt_ = millis();
  readRows();
  lock.unlock();
  requestWholeFrame();
}

void WikiActivity::onBackButton() {
  if (pager_.gridOpen()) {
    pager_.closeGrid();
    requestWholeFrame();
  } else if (!typed().empty()) {
    setTyped({});
    refresh();
  } else if (inSources_) {
    showSources(false);
  } else if (source_ != WikiSources::ALL) {
    const int group = part() == Button::Communication ? WikiSources::COMMUNICATION
                      : part() == Button::Reference   ? WikiSources::REFERENCE
                                                      : WikiSources::ALL;
    select(source_ == group ? WikiSources::ALL : group);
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

void WikiActivity::start(std::unique_ptr<Activity> screen, const bool keeps) {
  leaveKeys();
  // A search can take long, so it is not done again for nothing.
  const bool kept = keeps && !listed_.empty() && source_ != WikiSources::SAVED;
  startActivityForResult(std::move(screen), [this, kept](const ActivityResult&) {
    if (kept) return;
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
  switch (item.kind) {
    case WikiItem::Kind::Word:
      openWord(item.title, item.location);
      return;
    case WikiItem::Kind::Article:
    case WikiItem::Kind::Mail:
      openArticle(item.source, item.id, item.position);
      return;
    case WikiItem::Kind::Text:
      openConversation(item.title);
      return;
    case WikiItem::Kind::Source:
      select(item.source);
      return;
    case WikiItem::Kind::Sum:
      openCalculator(item.within);
      return;
    case WikiItem::Kind::Marker:
      leaveKeys();
      activityManager.goToMarker(static_cast<int>(item.id), std::move(item.title));
      return;
    case WikiItem::Kind::Place:
      leaveKeys();
      activityManager.goToMapPlace(item.place.col, item.place.row, item.place.record);
      return;
    case WikiItem::Kind::Book:
      break;
  }
  std::string book;
  {
    RenderLock lock(*this);
    book = sources_.bookPath(item);
    sources_.closeBooks();
  }
  if (book.empty()) return;
  leaveKeys();
  if (item.inText) {
    activityManager.goToReader(std::move(book), std::move(item.within), item.position);
  } else {
    onSelectBook(book);
  }
}

bool WikiActivity::openArticle(const int source, const uint32_t article, const uint32_t position) {
  const bool letter = source == WikiSources::MAIL;
  std::shared_ptr<Articles> articles = sources_.mailbox();
  if (!letter) articles = sources_.archive(source);
  auto screen =
      makeUniqueNoThrow<WikiArticleActivity>(renderer, mappedInput, std::move(articles), article, position);
  if (!screen) {
    LOG_ERR("WIKI", "OOM: article screen");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, letter ? STEP_LETTER : STEP_ARTICLE,
            std::to_string(article) + " " + sources_.key(source)});
  start(std::move(screen), !letter);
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
  start(std::move(screen), true);
  return true;
}

void WikiActivity::openCalculator(const std::string& sum) {
  auto screen = makeUniqueNoThrow<CalculatorActivity>(renderer, mappedInput, sum);
  if (!screen) {
    LOG_ERR("WIKI", "OOM: calculator");
    return;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_CALCULATOR, sum});
  start(std::move(screen), true);
}

void WikiActivity::note(const char* text) {
  statusline::set(text, statusline::Tone::Note, statusline::NOTE_MS);
  requestWholeFrame();
}

bool WikiActivity::openConversation(const std::string& name) {
  if (name.empty()) return false;
  auto screen = makeUniqueNoThrow<ConversationActivity>(renderer, mappedInput, sources_.texts(), name);
  if (!screen) {
    LOG_ERR("WIKI", "OOM: conversation");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_CONVERSATION, name});
  start(std::move(screen));
  return true;
}

void WikiActivity::openConnections() {
  auto screen = makeUniqueNoThrow<ConnectionsActivity>(
      renderer, mappedInput, sources_, [this](const Button button) { next_ = button; });
  if (!screen) {
    LOG_ERR("WIKI", "OOM: connections");
    return;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_CONNECTIONS, {}});
  leaveKeys();
  startActivityForResult(std::move(screen), [this, source = sources_.key(source_)](const ActivityResult&) {
    // Mails, texts, sites and wikis may have come, or a button of the bar was tapped there.
    {
      RenderLock lock(*this);
      source_ = sources_.find(source);
    }
    const Button button = std::exchange(next_, localstrip::NONE);
    refresh();
    if (button == Button::Sources ? !inSources_ : button != localstrip::NONE && button != part()) press(button);
  });
}

void WikiActivity::getMail() {
  if (!sources_.canConnect()) {
    openConnections();
    return;
  }
  auto screen = connections::connectScreen(renderer, mappedInput, sources_);
  if (!screen) {
    LOG_ERR("WIKI", "OOM: connect");
    return;
  }
  start(std::move(screen));
}

void WikiActivity::ask(const int step, const std::string& before, const char* title, const std::string& text,
                       const InputType type, std::function<void(const std::string&)> then) {
  const size_t limit = step == STEP_SUBJECT ? SUBJECT_MAX : ADDRESS_MAX;
  auto screen = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, title, text, limit, type);
  if (!screen) {
    LOG_ERR("WIKI", "OOM: keyboard");
    return;
  }
  if (step == STEP_WHOM) {
    screen->setPrompt(tr(STR_MESSAGE_WHOM), tr(STR_MESSAGE_WHOM_BODY));
    // With one address there is nothing to choose.
    const auto senders = sources_.mailbox()->senders();
    if (std::find(senders.begin(), senders.end(), from_) == senders.end()) from_ = senders.empty() ? "" : senders[0];
    if (senders.size() > 1) {
      screen->setRow(tr(STR_MAIL_FROM), [this] { return from_; }, [this] { return chooseFrom(); });
    }
  }
  noteStep({screenstate::Step::Kind::Action, step, before});
  leaveKeys();
  startActivityForResult(std::move(screen), [then = std::move(then)](const ActivityResult& result) {
    const auto* entered = std::get_if<KeyboardResult>(&result.data);
    if (result.isCancelled || !entered || entered->text.empty()) return;
    then(entered->text);
  });
}

std::unique_ptr<Activity> WikiActivity::chooseFrom() {
  std::vector<MailFromActivity::Address> all;
  const auto& connections = sources_.connections();
  for (const std::string& address : sources_.mailbox()->senders()) {
    for (int i = 0; i < connections.count(); ++i) {
      if (connections.at(i).address != address || !connections.active(i)) continue;
      all.push_back({connections.at(i).name, address});
      break;
    }
  }
  return makeUniqueNoThrow<MailFromActivity>(renderer, mappedInput, std::move(all), from_);
}

// An address gets a mail, a name a text.
void WikiActivity::askWhom() {
  ask(STEP_WHOM, {}, tr(STR_MESSAGE_NEW), {}, InputType::Text, [this](const std::string& whom) {
    if (whom.find('@') == std::string::npos) {
      openConversation(TextStore::asName(whom));
      return;
    }
    std::string address = whom;
    std::erase(address, ' ');
    if (!mail::isAddress(address)) {
      note(tr(STR_MAIL_NOT_ADDRESS));
    } else if (!sources_.mailbox()->canAnswer()) {
      note(tr(STR_MAIL_NO_CONNECTION));
    } else {
      askSubject(address);
    }
  });
}

void WikiActivity::askSubject(const std::string& address) {
  ask(STEP_SUBJECT, address, tr(STR_MAIL_SUBJECT), {}, InputType::Text,
      [this, address](const std::string& subject) { writeMail(address, subject); });
}

bool WikiActivity::writeMail(const std::string& address, const std::string& subject) {
  MailWriteActivity::Draft draft;
  draft.from = from_;
  draft.to = address;
  draft.subject = subject;
  auto screen = makeUniqueNoThrow<MailWriteActivity>(renderer, mappedInput, *sources_.mailbox(), std::move(draft));
  if (!screen) {
    LOG_ERR("WIKI", "OOM: mail");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_WRITE, address + " " + subject});
  start(std::move(screen));
  return true;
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
  state["from"] = from_;
}

bool WikiActivity::restoreState(const JsonObjectConst state) {
  if (!KeyboardEntryActivity::restoreState(state)) return false;
  openKeys(state["keys"] | true);
  RenderLock lock(*this);
  source_ = sources_.find(state["source"] | "");
  inSources_ = state["sources"] | false;
  searchBefore_ = state["before"] | "";
  from_ = state["from"] | "";
  list();
  top_ = state["top"] | 0u;
  readRows();
  return true;
}

bool WikiActivity::repeat(const screenstate::Step& step, const std::string&) {
  if (step.kind != screenstate::Step::Kind::Action) return false;
  if (step.index == STEP_CALCULATOR) {
    openCalculator(step.what);
    return true;
  }
  if (step.index == STEP_WORD) return openWord(step.what, {});
  const size_t space = step.what.find(' ');
  switch (step.index) {
    case STEP_LETTER: {
      const uint32_t id = strtoul(step.what.c_str(), nullptr, 10);
      return sources_.mailbox()->find(id) && openArticle(WikiSources::MAIL, id, 0);
    }
    case STEP_CONVERSATION:
      return openConversation(step.what);
    case STEP_WRITE:
      return space != std::string::npos && writeMail(step.what.substr(0, space), step.what.substr(space + 1));
    case STEP_CONNECTIONS:
      openConnections();
      return true;
    case STEP_WHOM:
      askWhom();
      return true;
    case STEP_SUBJECT:
      askSubject(step.what);
      return true;
    case STEP_ARTICLE:
      break;
    default:
      return false;
  }
  const int source = space == std::string::npos ? WikiSources::ALL : sources_.find(step.what.substr(space + 1));
  // The article finds its own place in it.
  return WikiSources::isArchive(source) && openArticle(source, strtoul(step.what.c_str(), nullptr, 10), 0);
}

// --- drawing ---

void WikiActivity::drawAround() {
  const Layout at = layout();
  const int line = designToLogical(renderer, 1);
  header_ = Theme::LibraryHeaderLayout();
  pager_.hide();
  if (!inLandscape()) {
    const auto& metrics = UITheme::getMetrics();
    GUI.drawLibraryHeader(
        renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)},
        /*divider=*/false, navstrip::Place::Wiki, header_, /*battery=*/true);
  }
  const auto button = [this](const Rect& box, const MaskArt& icon) {
    if (box.width == 0) return;
    const int size = designToLogical(renderer, LINE_BUTTON_ICON);
    drawMaskArt(renderer, icon, UI_ICON_SRC, box.x + (box.width - size) / 2, box.y + (box.height - size) / 2, size,
                true);
    inputfeedback::target(renderer, box);
  };
  button(writeButton(), icon_k_square_pen);
  button(refreshButton(), icon_k_refresh_cw);
  themeDottedHLine(renderer, at.list.x, at.list.y, at.list.width, line);
  if (rows_.empty()) {
    drawEmpty(at.list);
  } else {
    drawRows(at);
  }
  if (at.strip.width > 0) localstrip::draw(renderer, at.strip, part());
}

void WikiActivity::drawRows(const Layout& at) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int count = std::min(at.rows, static_cast<int>(rows_.size()));
  Rect cells[16];
  for (int i = 0; i < count; ++i) {
    const Row& row = rows_[i];
    const int y = at.list.y + at.list.height * i / at.rows;
    const Rect cell(at.list.x, y, at.list.width, at.list.y + at.list.height * (i + 1) / at.rows - y);
    if (i < static_cast<int>(std::size(cells))) cells[i] = cell;
    Theme::ListRowSpec spec;
    spec.title = row.title.c_str();
    spec.description = at.twoLines ? row.sub.c_str() : nullptr;
    spec.descriptionLines = 1;
    spec.value = row.right.c_str();
    spec.compact = at.twoLines;
    spec.inkValue = true;
    spec.markColumn = inSources_ || row.icon;
    spec.unread = row.unread;
    spec.divider = i + 1 < at.rows;
    // The row's line is at its bottom; the one on top of the list is above the first row.
    GUI.drawRowListRow(renderer, Rect(cell.x, cell.y + D(1), cell.width, cell.height), spec,
                       i == cursor_ && !focusvis::hidden());
    const int middle = cell.y + D(1) + (cell.height - D(1)) / 2;
    const int column = cell.x + D(SIDE);
    if (row.icon) {
      drawMaskArt(renderer, *row.icon, UI_ICON_SRC, column, middle - D(CHECK_BOX) / 2, D(CHECK_BOX), true);
    }
    if (!inSources_) continue;
    if (row.source == WikiSources::SAVED) {
      drawMaskArt(renderer, icon_k_bookmark, UI_ICON_SRC, column, middle - D(CHECK_BOX) / 2, D(CHECK_BOX), true);
    } else {
      drawCheckBox(renderer, column, middle - D(CHECK_BOX) / 2, sources_.isChecked(row.source));
    }
  }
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
  if (!at.paged) return;
  std::vector<int> tops;
  for (int i = 0; i < at.rows; ++i) tops.push_back(at.list.y + at.list.height * i / at.rows + D(1));
  const int line = localstrip::pagerHeight(renderer);
  pager_.setLineHeight(line);
  pager_.setNumbers(false);
  pager_.setRowTops(std::move(tops));
  pager_.setPages(ListPages::even(static_cast<int>(std::min<uint32_t>(size_, INT32_MAX)), at.rows));
  pager_.draw(renderer,
              Rect(at.list.x, at.list.y, at.list.width, at.list.height + line),
              static_cast<int>(top_ / at.rows));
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
    } else if (searching_) {
      icon = Icon::None;
      title = tr(STR_WIKI_SEARCHING);
      if (sources_.inBooks()) body = tr(STR_WIKI_SEARCHING_BODY);
    }
  } else if (source_ == WikiSources::MAP) {
    icon = Icon::List;
    title = tr(STR_MAP_NO_MARKERS);
    body = tr(STR_WIKI_NO_MARKERS_BODY);
  } else if (source_ == WikiSources::DICTIONARY) {
    icon = Icon::SdCard;
    title = tr(STR_STATUS_NO_DICTIONARY);
    body = tr(STR_WIKI_NO_DICTIONARY_BODY);
  } else if (source_ == WikiSources::SAVED) {
    icon = Icon::List;
    title = tr(STR_WIKI_NO_SAVED);
    body = tr(STR_WIKI_NO_SAVED_BODY);
  } else if (source_ == WikiSources::REFERENCE) {
    icon = Icon::SdCard;
    title = tr(STR_WIKI_EMPTY);
    body = tr(STR_WIKI_EMPTY_BODY);
  } else if (source_ == WikiSources::MAIL || source_ == WikiSources::COMMUNICATION) {
    icon = Icon::Mail;
    title = source_ == WikiSources::MAIL ? tr(STR_MAIL_NONE) : tr(STR_MESSAGES_NONE);
    body = tr(STR_MAIL_NONE_BODY);
  } else if (source_ == WikiSources::TEXTS) {
    icon = Icon::Texts;
    title = tr(STR_TEXTS_NONE);
    body = tr(STR_TEXTS_NONE_BODY);
  } else if (source_ == WikiSources::SITES) {
    icon = Icon::Sites;
    title = tr(STR_SITES_NONE);
    body = tr(STR_SITES_NONE_BODY);
  } else if (source_ == WikiSources::ALL) {
    icon = sources_.hasArchives() ? Icon::Unread : Icon::SdCard;
    title = sources_.hasArchives() ? tr(STR_WIKI_NO_RECENT) : tr(STR_WIKI_EMPTY);
    body = sources_.hasArchives() ? tr(STR_WIKI_NO_RECENT_BODY) : tr(STR_WIKI_EMPTY_BODY);
  }
  if (area.height < designToLogical(renderer, EMPTY_ICON_MIN)) {
    icon = Icon::None;
    body = nullptr;
  }
  GUI.drawEmptyState(renderer, area, icon, title, body);
}
