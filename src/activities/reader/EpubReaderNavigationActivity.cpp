#include "EpubReaderNavigationActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdlib>
#include <numeric>

#include "ClippingStore.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/DragLine.h"
#include "components/HeaderBackTapTarget.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/StripTapTarget.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "util/BookmarkFile.h"

namespace {
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr auto REGULAR = EpdFontFamily::REGULAR;
constexpr int FONT = UI_HEADING_FONT_ID;
constexpr int KEY_FONT = UI_DIGIT_FONT_ID;
constexpr int LARGE_FONT = UI_LENGTH_FONT_ID;
constexpr int TITLE_FONT = UI_SECTION_FONT_ID;  // of a chapter that needs two lines

// Design px.
constexpr int SIDE = 16;
constexpr int BODY_TOP = 105;
constexpr int FOOT = 57;
constexpr int HEAD_TEXT = 46;
constexpr int TOUCH = 40;

constexpr int LINE_X = 52;
constexpr int TEXT_X = 72;
constexpr int INDENT = 12;  // for each level of the contents
constexpr int LEAD = 28;
constexpr int LEAD_BEFORE = 62;  // with the open page before the first entry
constexpr int TITLE_LINE = 19;
constexpr int TITLE_ROW = 44;    // the least room for a chapter
constexpr int AVERAGE_ROW = 53;  // for a chapter of average length
constexpr int LONGEST_ROW = 110;
constexpr int TITLE_LINES = 4;
constexpr int CLIPPING_LINE = 20;
constexpr int CLIPPING_GAP = 22;
constexpr int CLIPPING_LINES = 400;
constexpr int SAME_FILE_MOST = 200;
constexpr int BOOKMARK_X = 28;
constexpr int BOOKMARK = 18;

constexpr int SLIDER_COLUMN = 4;  // of the icon strip
constexpr int LEFT_WIDTH = 204;   // to where the texts beside the slider end
constexpr int ROWS = 3;
constexpr int ROW = 38;
constexpr int FIRST_ROW = 216;
constexpr int ROW_TEXT = 150;
constexpr int LABEL_GAP = 16;
constexpr int LABEL_ROOM = 17;
constexpr int STUB = 27;
constexpr int STUB_WIDTH = 4;
constexpr int DRAG_LEAST = 12;  // a finger that moves less is a tap
constexpr int COLUMNS = 3;
constexpr int KEY_ROWS = 4;

// What differs between an upright and a wide screen.
struct PercentPlaces {
  int titleY, placeY, entryY, entryLine;
  int keyX, keyWidth, firstKey, keyHeight;  // keyX: the middle of the first column
  int minus, top, bottom, plus;
  int step;  // percent, of the labels
};
constexpr PercentPlaces UPRIGHT = {140, 178, 331, 353, 0, 0, 380, 46, 124, 146, 514, 535, 10};
constexpr PercentPlaces WIDE = {132, 166, 214, 236, 262, 66, 128, 44, 122, 142, 250, 269, 25};

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}
}  // namespace

int EpubReaderNavigationActivity::D(const int px) const { return designToLogical(renderer, px); }

bool EpubReaderNavigationActivity::landscape() const { return renderer.getScreenWidth() > renderer.getScreenHeight(); }

Rect EpubReaderNavigationActivity::body() const {
  const int top = D(BODY_TOP) + D(1);
  return Rect(0, top, renderer.getScreenWidth(), renderer.getScreenHeight() - D(FOOT) - top);
}

void EpubReaderNavigationActivity::onEnter() {
  Activity::onEnter();
  {
    RenderLock lock(*this);
    chapters_.resize(std::max(0, epub_->getTocItemsCount()));
    loadBookmarks();
    loadClippings();
    showCurrent();
  }
  requestUpdate();
}

void EpubReaderNavigationActivity::saveState(const JsonObject state) const {
  state["view"] = static_cast<int>(view_);
  state["first"] = first_;
  state["offset"] = offset_;
  state["bookmark"] = firstBookmark_;
  state["value"] = value_;
}

bool EpubReaderNavigationActivity::restoreState(const JsonObjectConst state) {
  RenderLock lock(*this);
  const int view = state["view"] | 0;
  if (view >= 0 && view < VIEWS) view_ = static_cast<View>(view);
  first_ = state["first"] | 0;
  offset_ = state["offset"] | 0;
  firstBookmark_ = state["bookmark"] | 0;
  value_ = std::clamp(state["value"] | -1, -1, 100);
  scroll(0);
  return true;
}

void EpubReaderNavigationActivity::loadBookmarks() {
  BookmarkFile::load(epub_->getPath(), bookmarks_);
  bookmarkOrder_.resize(bookmarks_.size());
  std::iota(bookmarkOrder_.begin(), bookmarkOrder_.end(), 0);
  std::stable_sort(bookmarkOrder_.begin(), bookmarkOrder_.end(),
                   [this](const int a, const int b) { return bookmarks_[a].percentage < bookmarks_[b].percentage; });
  // The last one that is behind the open page, and those ahead.
  firstBookmark_ = 0;
  while (firstBookmark_ + ROWS < static_cast<int>(bookmarks_.size()) &&
         bookmarks_[bookmarkOrder_[firstBookmark_ + 1]].percentage <= here_.fraction) {
    ++firstBookmark_;
  }
}

void EpubReaderNavigationActivity::loadClippings() {
  const int count = static_cast<int>(CLIPPINGS.clippingCount());
  std::vector<float> places(count, 0.0f);
  for (int i = 0; i < count; ++i) {
    const Clipping* const clipping = CLIPPINGS.clippingAt(i);
    if (!clipping) continue;
    const float within = static_cast<float>(clipping->startPage) / std::max<int>(1, clipping->pageCount);
    places[i] = epub_->calculateProgress(clipping->spineIndex, std::clamp(within, 0.0f, 1.0f));
  }
  clippingOrder_.resize(count);
  std::iota(clippingOrder_.begin(), clippingOrder_.end(), 0);
  std::stable_sort(clippingOrder_.begin(), clippingOrder_.end(),
                   [&](const int a, const int b) { return places[a] < places[b]; });
  clippings_.assign(count, Entry{});
  for (int i = 0; i < count; ++i) clippings_[i].start = places[clippingOrder_[i]];
}

const char* EpubReaderNavigationActivity::bookmarkName(const int index) const {
  const BookmarkEntry& bookmark = bookmarks_[index];
  return bookmark.name.empty() ? bookmark.summary.c_str() : bookmark.name.c_str();
}

// --- the line ---

EpubReaderNavigationActivity::Entry& EpubReaderNavigationActivity::chapter(const int index) {
  Entry& entry = chapters_[index];
  if (!entry.read) {
    entry.read = true;
    entry.spine = static_cast<int16_t>(epub_->getTocItem(index).spineIndex);
  }
  return entry;
}

float EpubReaderNavigationActivity::start(const int index) {
  if (view_ == View::Clippings) return index < static_cast<int>(clippings_.size()) ? clippings_[index].start : 1.0f;
  const int count = static_cast<int>(chapters_.size());
  // A heading without a place of its own is where the next entry is.
  int at = index;
  while (at < count && chapter(at).spine < 0) ++at;
  if (at >= count) return 1.0f;
  Entry& entry = chapters_[at];
  if (entry.start < 0) {
    // Where in a file an entry starts is known only once that is laid out: those of one file are taken as equally long.
    int from = at;
    int to = at + 1;
    while (from > 0 && at - from < SAME_FILE_MOST && chapter(from - 1).spine == entry.spine) --from;
    while (to < count && to - at < SAME_FILE_MOST && chapter(to).spine == entry.spine) ++to;
    entry.start = epub_->calculateProgress(entry.spine, static_cast<float>(at - from) / static_cast<float>(to - from));
  }
  return entry.start;
}

float EpubReaderNavigationActivity::end(const int index) { return std::max(start(index), start(index + 1)); }

int EpubReaderNavigationActivity::current() {
  if (view_ == View::Chapters) return chapters_.empty() ? -1 : std::min<int>(here_.toc, chapters_.size() - 1);
  int at = -1;
  while (at + 1 < static_cast<int>(clippings_.size()) && clippings_[at + 1].start <= here_.fraction) ++at;
  return at;
}

std::vector<std::string> EpubReaderNavigationActivity::linesOf(const int index) {
  const int right = renderer.getScreenWidth() - D(SIDE);
  if (view_ == View::Chapters) {
    const auto entry = epub_->getTocItem(index);
    const int width = right - D(TEXT_X + INDENT * std::clamp(entry.level - 1, 0, 3));
    return renderer.wrappedText(FONT, entry.title.c_str(), width, TITLE_LINES, index == current() ? BOLD : REGULAR);
  }
  std::string text;
  std::vector<std::string> lines;
  if (!CLIPPINGS.readClippingText(clippingOrder_[index], text)) {
    LOG_ERR("NAV", "Clipping %d cannot be read", clippingOrder_[index]);
  }
  for (size_t from = 0; from < text.size();) {
    const size_t to = std::min(text.find('\n', from), text.size());
    if (to > from) {
      auto more = renderer.wrappedText(FONT, text.substr(from, to - from).c_str(), right - D(TEXT_X), CLIPPING_LINES);
      lines.insert(lines.end(), std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
    }
    from = to + 1;
  }
  return lines;
}

int EpubReaderNavigationActivity::height(const int index) {
  Entry& entry = view_ == View::Chapters ? chapters_[index] : clippings_[index];
  if (entry.height == 0) {
    const int lines = std::max<int>(1, linesOf(index).size());
    if (view_ == View::Chapters) {
      const float share = (end(index) - start(index)) * static_cast<float>(chapters_.size());
      entry.height = std::max(D(TITLE_ROW + (lines - 1) * TITLE_LINE),
                              std::min(D(LONGEST_ROW), static_cast<int>(share * static_cast<float>(D(AVERAGE_ROW)))));
    } else {
      entry.height = D(lines * CLIPPING_LINE + CLIPPING_GAP);
    }
  }
  return entry.height;
}

int EpubReaderNavigationActivity::lead() { return D(current() < 0 ? LEAD_BEFORE : LEAD); }

void EpubReaderNavigationActivity::scroll(const int by) {
  if (view_ == View::Percent) return;
  const int count = static_cast<int>(view_ == View::Chapters ? chapters_.size() : clippings_.size());
  if (count == 0) {
    first_ = offset_ = 0;
    return;
  }
  first_ = std::clamp(first_, 0, count - 1);
  offset_ += by;
  while (offset_ >= height(first_) && first_ < count - 1) offset_ -= height(first_++);
  while (offset_ < 0 && first_ > 0) offset_ += height(--first_);
  // Not past the end.
  const int room = body().height;
  int below = lead() - offset_;
  for (int i = first_; i < count && below < room; ++i) below += height(i);
  if (below < room) {
    offset_ -= room - below;
    while (offset_ < 0 && first_ > 0) offset_ += height(--first_);
  }
  offset_ = std::max(0, offset_);
}

void EpubReaderNavigationActivity::showCurrent() {
  first_ = std::max(0, current());
  offset_ = 0;
  scroll(-body().height / 3);
}

// --- input ---

void EpubReaderNavigationActivity::cancel() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

void EpubReaderNavigationActivity::setView(const View view) {
  if (view == view_) return;
  RenderLock lock(*this);
  view_ = view;
  value_ = -1;
  if (view != View::Percent) showCurrent();
  requestUpdate();
}

void EpubReaderNavigationActivity::loop() {
  if (popup_.handleInput(mappedInput, [this] { requestUpdate(); })) return;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    cancel();
    return;
  }
  if (drag()) return;
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenLongPress(x, y)) {
    longPress(x, y);
    return;
  }
  if (mappedInput.wasScreenTapped(x, y)) {
    tap(x, y);
    return;
  }
  int travel = 0;
  const auto swipe = mappedInput.wasSwipe(nullptr, nullptr, &travel);
  if (swipe != MappedInputManager::SwipeDir::Up && swipe != MappedInputManager::SwipeDir::Down) return;
  const bool up = swipe == MappedInputManager::SwipeDir::Up;
  RenderLock lock(*this);
  if (view_ == View::Percent) {
    firstBookmark_ = std::clamp(firstBookmark_ + (up ? ROWS - 1 : 1 - ROWS), 0,
                                std::max(0, static_cast<int>(bookmarks_.size()) - ROWS));
  } else {
    // Twice as far as the finger, and never more than there is to see.
    const int most = body().height - D(TITLE_ROW);
    const int by = std::clamp(2 * travel, D(TITLE_ROW), most);
    scroll(up ? by : -by);
  }
  requestUpdate();
}

bool EpubReaderNavigationActivity::drag() {
  int x = 0;
  int y = 0;
  const auto follow = [&] {
    dragY_ = std::clamp(y, track_.y, track_.y + track_.height - 1);
    dragline::moveTo((dragY_ - track_.y) * 1000 / track_.height);
  };
  if (dragging_) {
    if (mappedInput.isScreenTouchHeld(x, y)) {
      follow();
      if (std::abs(y - landedY_) >= D(DRAG_LEAST)) moved_ = true;
      return true;
    }
    dragging_ = false;
    if (view_ == View::Percent) {
      const int line = track_.height - D(DOT_SMALL);
      setValue(std::clamp(((dragY_ - track_.y - D(DOT_SMALL) / 2) * 100 + line / 2) / line, 0, 100));
      return true;
    }
    if (!moved_) return true;
    RenderLock lock(*this);
    for (size_t i = shown_.size(); i-- > 0;) {
      const auto& entry = shown_[i];
      if (dragY_ < entry.y && i > 0) continue;
      const float within = std::clamp(static_cast<float>(dragY_ - entry.y) / static_cast<float>(height(entry.index)),
                                      0.0f, 1.0f);
      goTo(start(entry.index) + (end(entry.index) - start(entry.index)) * within);
      break;
    }
    return true;
  }
  if (!mappedInput.wasScreenTouchPressed(x, y)) return false;
  RenderLock lock(*this);
  if (!contains(handle_, x, y)) return false;
  dragging_ = true;
  moved_ = false;
  landedY_ = y;
  dragline::begin(renderer, track_, handleAt_);
  follow();
  return true;
}

void EpubReaderNavigationActivity::tap(const int x, const int y) {
  Hit hit;
  {
    RenderLock lock(*this);
    const auto found =
        std::find_if(hits_.begin(), hits_.end(), [&](const Hit& other) { return contains(other.rect, x, y); });
    if (found == hits_.end()) return;
    hit = *found;
  }
  haptic_feedback::touchAction();
  press(hit);
}

void EpubReaderNavigationActivity::longPress(const int x, const int y) {
  Hit hit;
  {
    RenderLock lock(*this);
    const auto found =
        std::find_if(hits_.begin(), hits_.end(), [&](const Hit& other) { return contains(other.rect, x, y); });
    if (found == hits_.end()) return;
    hit = *found;
  }
  if (hit.part == Part::Bookmark) {
    bookmarkActions(hit.index);
  } else if (hit.part == Part::Item && view_ == View::Clippings) {
    confirmDelete(StrId::STR_DELETE_CLIPPING_CONFIRM, &EpubReaderNavigationActivity::deleteClipping, hit.index);
  }
}

void EpubReaderNavigationActivity::press(const Hit& hit) {
  switch (hit.part) {
    case Part::View:
      setView(static_cast<View>(hit.index));
      return;
    case Part::Item:
      open(hit.index);
      return;
    case Part::Bookmark:
      openBookmark(hit.index);
      return;
    case Part::XRay:
      setResult(XRayResult{});
      finish();
      return;
    case Part::Key: {
      const int next = value_ <= 0 ? hit.index : value_ * 10 + hit.index;
      if (next <= 100) setValue(next);
      return;
    }
    case Part::Delete:
      setValue(value_ < 10 ? -1 : value_ / 10);
      return;
    case Part::Enter:
      if (value_ >= 0) goTo(static_cast<float>(value_) / 100.0f);
      return;
    case Part::Minus:
    case Part::Plus:
      setValue(std::clamp((value_ < 0 ? here_.percent : value_) + (hit.part == Part::Plus ? 1 : -1), 0, 100));
      return;
  }
}

void EpubReaderNavigationActivity::setValue(const int percent) {
  RenderLock lock(*this);
  value_ = percent;
  requestUpdate();
}

void EpubReaderNavigationActivity::goTo(const float fraction) {
  setResult(BookPlaceResult{fraction});
  finish();
}

void EpubReaderNavigationActivity::open(const int index) {
  if (view_ == View::Chapters) {
    if (index >= static_cast<int>(chapters_.size())) return;
    const auto entry = epub_->getTocItem(index);
    if (entry.spineIndex < 0) return;
    setResult(ChapterResult{entry.spineIndex, entry.anchor});
    finish();
    return;
  }
  const Clipping* const clipping = CLIPPINGS.clippingAt(index);
  if (!clipping) return;
  ProgressChangeResult result;
  result.spineIndex = clipping->spineIndex;
  result.page = clipping->startPage;
  // One that was saved without its exact place has only the page.
  result.hasVisibleTextOffset = clipping->startOffset != UINT32_MAX;
  result.visibleTextOffset = clipping->startOffset;
  setResult(std::move(result));
  finish();
}

void EpubReaderNavigationActivity::openBookmark(const int index) {
  if (index >= static_cast<int>(bookmarks_.size())) return;
  const BookmarkEntry& bookmark = bookmarks_[index];
  ProgressChangeResult result;
  result.xpath = bookmark.xpath;
  result.percentage = bookmark.percentage;
  result.hasSavedProgress = true;
  result.hasVisibleTextOffset = bookmark.hasVisibleTextOffset;
  result.visibleTextOffset = bookmark.visibleTextOffset;
  // The offset is within its file of the book, so that goes along even when the page numbers are out of date.
  result.spineIndex = bookmark.computedSpineIndex;
  if (bookmark.computedChapterProgress < bookmark.computedChapterPageCount &&
      bookmark.computedSpineIndex < epub_->getSpineItemsCount()) {
    result.page = bookmark.computedChapterProgress;
    result.totalPages = bookmark.computedChapterPageCount;
  }
  setResult(std::move(result));
  finish();
}

void EpubReaderNavigationActivity::bookmarkActions(const int index) {
  const StrId options[] = {StrId::STR_OPEN, StrId::STR_RENAME, StrId::STR_DELETE};
  popup_.show(StrId::STR_BOOKMARKS, options, 3, 0, [this, index](const int option) {
    if (option == 0) {
      openBookmark(index);
    } else if (option == 1) {
      renameBookmark(index);
    } else {
      confirmDelete(StrId::STR_CONFIRM_DELETE_BOOKMARK, &EpubReaderNavigationActivity::deleteBookmark, index);
    }
  });
  requestUpdate();
}

void EpubReaderNavigationActivity::renameBookmark(const int index) {
  if (index >= static_cast<int>(bookmarks_.size())) return;
  auto keyboard =
      makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_RENAME_BOOKMARK), bookmarks_[index].name,
                                               BookmarkEntry::MAX_NAME_LENGTH, InputType::Text);
  if (!keyboard) {
    LOG_ERR("NAV", "OOM: bookmark rename keyboard");
    return;
  }
  startActivityForResult(std::move(keyboard), [this, index](const ActivityResult& result) {
    if (result.isCancelled || index >= static_cast<int>(bookmarks_.size())) return;
    RenderLock lock(*this);
    BookmarkEntry before = bookmarks_[index];
    bookmarks_[index].name = std::get<KeyboardResult>(result.data).text;
    bookmarks_[index].synced = false;  // the name is synced too
    if (!BookmarkFile::save(epub_->getPath(), bookmarks_)) {
      LOG_ERR("NAV", "Failed to save bookmarks after rename");
      bookmarks_[index] = std::move(before);
    }
    requestUpdate();
  });
}

void EpubReaderNavigationActivity::confirmDelete(const StrId question,
                                                 void (EpubReaderNavigationActivity::*const remove)(int),
                                                 const int index) {
  const StrId options[] = {StrId::STR_CANCEL, StrId::STR_DELETE};
  popup_.show(question, options, 2, 0, [this, remove, index](const int option) {
    if (option != 1) return;
    RenderLock lock(*this);
    (this->*remove)(index);
    requestUpdate();
  });
  requestUpdate();
}

void EpubReaderNavigationActivity::deleteBookmark(const int index) {
  if (index >= static_cast<int>(bookmarks_.size())) return;
  bookmarks_.erase(bookmarks_.begin() + index);
  if (!BookmarkFile::save(epub_->getPath(), bookmarks_)) LOG_ERR("NAV", "Failed to save bookmarks after delete");
  loadBookmarks();
}

void EpubReaderNavigationActivity::deleteClipping(const int index) {
  if (!CLIPPINGS.removeClippingAt(index)) LOG_ERR("NAV", "Failed to delete clipping %d", index);
  loadClippings();
  scroll(0);
}

// --- drawing ---

void EpubReaderNavigationActivity::addHit(const Rect& rect, const Part part, const int index) {
  hits_.push_back(Hit{rect, part, index});
  inputfeedback::target(renderer, rect);
}

void EpubReaderNavigationActivity::icon(const uint8_t* const mask, const int middleX, const int middleY,
                                        const int size) const {
  const int s = D(size);
  drawMaskIcon(renderer, mask, UI_ICON_SRC, UI_ICON_SRC, /*inkIsZero=*/true, middleX - s / 2, middleY - s / 2, s, s);
}

void EpubReaderNavigationActivity::dot(const int x, const int y, const int size) const {
  const int s = D(size);
  renderer.fillRoundedRect(x - s / 2, y - s / 2, s, s, s / 2, Color::Black);
}

void EpubReaderNavigationActivity::drawHeader() {
  const StripRow row = stripRow(renderer, navstrip::Place::Books, /*withMessage=*/true, /*battery=*/true);
  StripTapTarget::set(row.place, renderer.inkResetCount());
  const int top = stripHeaderHeight(renderer);
  const int height = D(BODY_TOP) - top;
  const Rect back(0, top + (height - D(TOUCH)) / 2, D(TOUCH), D(TOUCH));
  icon(icon_k_chevron_left.ink, D(19), top + height / 2, 24);
  HeaderBackTapTarget::set(back.x, back.y, back.width, back.height);
  inputfeedback::target(renderer, back);

  int right = row.place[static_cast<int>(navstrip::Place::Clock)].x;
  if (xray_) {
    stripAction(renderer, icon_k_user);
    const Rect cell = stripActionCell(renderer);
    hits_.push_back(Hit{cell, Part::XRay, 0});
    right = cell.x;
  }
  const auto lines = renderer.wrappedText(FONT, epub_->getTitle().c_str(), right - D(HEAD_TEXT), 2, BOLD);
  const int line = D(20);
  int y = top + (height - line * static_cast<int>(lines.size())) / 2;
  for (const auto& text : lines) {
    renderer.drawText(FONT, D(HEAD_TEXT), y + (line - renderer.getLineHeight(FONT)) / 2, text.c_str(), true, BOLD);
    y += line;
  }
  themeDottedHLine(renderer, 0, D(BODY_TOP), renderer.getScreenWidth(), D(1));
}

void EpubReaderNavigationActivity::drawFoot() {
  const MaskArt* const icons[VIEWS] = {&icon_k_list_ordered, &icon_k_quote, &icon_k_percent};
  const int width = renderer.getScreenWidth();
  const int top = renderer.getScreenHeight() - D(FOOT);
  const int first = stripIconX(renderer, 0);
  themeDottedHLine(renderer, 0, top, width, D(1));
  for (int i = 0; i < VIEWS; ++i) {
    menuIcon(renderer, first + (width - 2 * first) * i / (VIEWS - 1), top + D(FOOT) / 2, *icons[i],
             i == static_cast<int>(view_));
    const int left = width * i / VIEWS;
    addHit(Rect(left, top, width * (i + 1) / VIEWS - left, D(FOOT)), Part::View, i);
  }
}

void EpubReaderNavigationActivity::drawLine() {
  const Rect view = body();
  const int count = static_cast<int>(view_ == View::Chapters ? chapters_.size() : clippings_.size());
  if (count == 0) {
    const char* const text = view_ == View::Chapters ? tr(STR_NO_CHAPTERS) : tr(STR_NO_CLIPPINGS);
    renderer.drawText(FONT, (view.width - renderer.getTextWidth(FONT, text)) / 2,
                      view.y + (view.height - renderer.getLineHeight(FONT)) / 2, text);
    return;
  }
  const int x = D(LINE_X);
  const int bottom = view.y + view.height;
  const int here = current();
  // From one before the first, whose text can still be in the view.
  int y = view.y + lead() - offset_;
  int from = first_;
  if (from > 0) y -= height(--from);
  const int lineTop = here < 0 && from == 0 ? y - D(LEAD_BEFORE - LEAD) : y;
  int hereY = here < from ? lineTop : bottom + view.height;
  for (int i = from; i < count && y < bottom + D(TITLE_ROW); ++i) {
    shown_.push_back(Shown{i, y});
    if (i == here) {
      const float length = end(i) - start(i);
      const float within = length > 0 ? std::clamp((here_.fraction - start(i)) / length, 0.0f, 1.0f) : 0.0f;
      hereY = y + static_cast<int>(within * static_cast<float>(height(i)));
    }
    y += height(i);
  }
  const int lineBottom = y;
  const bool toEnd = shown_.back().index == count - 1;

  const auto clip = renderer.getClipRect();
  renderer.setClipRect(view.x, view.y, view.width, view.height);
  const int thick = D(DOT_SMALL);
  const int solidTo = std::clamp(hereY, lineTop, lineBottom);
  if (solidTo < lineBottom) themeDots(renderer, Rect(x - thick / 2, solidTo, thick, lineBottom - solidTo));
  if (here >= 0 && solidTo > lineTop) renderer.fillRect(x - thick / 2, lineTop, thick, solidTo - lineTop, true);
  if (toEnd && view_ == View::Chapters) dot(x, lineBottom, DOT_MEDIUM);
  const int fontHeight = renderer.getLineHeight(FONT);
  const int pitch = D(view_ == View::Chapters ? TITLE_LINE : CLIPPING_LINE);
  for (const auto& entry : shown_) {
    dot(x, entry.y, DOT_MEDIUM);
    const bool chapters = view_ == View::Chapters;
    const int level = chapters ? std::clamp(epub_->getTocItem(entry.index).level - 1, 0, 3) : 0;
    int textY = entry.y - fontHeight / 2;
    for (const auto& line : linesOf(entry.index)) {
      if (textY < bottom && textY + fontHeight > view.y) {
        renderer.drawText(FONT, D(TEXT_X + INDENT * level), textY, line.c_str(), true,
                          chapters && entry.index == here ? BOLD : REGULAR);
      }
      textY += pitch;
    }
  }
  // Below the header and above the foot only.
  const auto touch = [&](const int left, const int top, const int right, const int end) {
    const int cutTop = std::max(top, view.y);
    return Rect(left, cutTop, right - left, std::max(0, std::min(end, bottom) - cutTop));
  };

  // The handle, and nothing to drag where it is out of the view.
  if (hereY >= view.y && hereY < bottom) {
    dot(x, hereY, DOT_LARGE);
    const int half = D(TOUCH) / 2;
    // No line for the finger outside of what the entries on show cover.
    const int top = std::max(view.y, lineTop);
    track_ = Rect(x - half / 2, top, half, std::min(bottom, lineBottom) - top);
    handleAt_ = (hereY - top) * 1000 / std::max(1, track_.height);
    handle_ = touch(x - half, hereY - half, x + half, hereY + half);
    if (track_.height <= track_.width) handle_ = Rect();
    dragline::knobDrawn(renderer, track_, handleAt_);
  }

  if (view_ == View::Chapters) {
    int above = view.y - view.height;
    for (const int index : bookmarkOrder_) {
      const float at = bookmarks_[index].percentage;
      size_t i = shown_.size();
      while (i > 0 && start(shown_[i - 1].index) > at) --i;
      if (i == 0) {
        // Of what is before the first chapter.
        if (from > 0) continue;
        i = 1;
      }
      const auto& entry = shown_[i - 1];
      const float length = end(entry.index) - start(entry.index);
      const float within = length > 0 ? (at - start(entry.index)) / length : 0.0f;
      if (within > 1.0f && !toEnd) continue;
      int markY = entry.y + static_cast<int>(std::clamp(within, 0.0f, 1.0f) * static_cast<float>(height(entry.index)));
      markY = std::max(markY, above + D(BOOKMARK + 4));
      above = markY;
      if (markY < view.y - D(BOOKMARK) || markY > bottom + D(BOOKMARK)) continue;
      icon(icon_k_bookmark.ink, D(BOOKMARK_X), markY, BOOKMARK);
      const int half = D(TOUCH) / 2;
      const Rect cell = touch(0, markY - half, D(LINE_X - 8), markY + half);
      if (cell.height > 0) addHit(cell, Part::Bookmark, index);
    }
  }
  renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);

  for (const auto& entry : shown_) {
    const int above = D(TITLE_ROW) / 2;
    const Rect cell = touch(D(LINE_X + 12), entry.y - above, view.width, entry.y - above + height(entry.index));
    if (cell.height > 0) {
      addHit(cell, Part::Item, view_ == View::Chapters ? entry.index : clippingOrder_[entry.index]);
    }
  }
}

Rect EpubReaderNavigationActivity::sliderTrack() const {
  const PercentPlaces& at = landscape() ? WIDE : UPRIGHT;
  const int half = D(28);
  const int dots = D(DOT_SMALL);
  return Rect(stripIconX(renderer, SLIDER_COLUMN) - half, D(at.top) - dots / 2, 2 * half, D(at.bottom - at.top) + dots);
}

void EpubReaderNavigationActivity::drawPercent() {
  const bool wide = landscape();
  const PercentPlaces& at = wide ? WIDE : UPRIGHT;
  const int lineX = stripIconX(renderer, SLIDER_COLUMN);
  const int fontHeight = renderer.getLineHeight(FONT);
  const auto text = [&](const int font, const int x, const int middle, const char* const what,
                        const EpdFontFamily::Style style) {
    renderer.drawText(font, x, middle - renderer.getLineHeight(font) / 2, what, true, style);
  };
  const auto placeY = [&](const int percent) { return D(at.top) + D(at.bottom - at.top) * percent / 100; };
  char number[16];

  // The chapter.
  const std::string title = chapters_.empty() ? epub_->getTitle() : epub_->getTocItem(std::min<int>(here_.toc, chapters_.size() - 1)).title;
  const int left = D(SIDE);
  const int width = D(LEFT_WIDTH) - left;
  if (renderer.getTextWidth(LARGE_FONT, title.c_str(), BOLD) <= width) {
    text(LARGE_FONT, left, D(at.titleY), title.c_str(), BOLD);
  } else {
    const auto lines = renderer.wrappedText(TITLE_FONT, title.c_str(), width, 2, BOLD);
    const int pitch = D(26);
    int y = D(at.titleY) - pitch * (static_cast<int>(lines.size()) - 1) / 2 - D(wide ? 0 : 2);
    for (const auto& line : lines) {
      text(TITLE_FONT, left, y, line.c_str(), BOLD);
      y += pitch;
    }
  }
  snprintf(number, sizeof(number), "%d%%", here_.percent);
  text(FONT, left, D(at.placeY), number, REGULAR);
  if (here_.chapters > 0) {
    snprintf(number, sizeof(number), "%d/%d", here_.chapter, here_.chapters);
    text(FONT, D(LEFT_WIDTH) - renderer.getTextWidth(FONT, number), D(at.placeY), number, REGULAR);
  }

  // The slider.
  track_ = sliderTrack();
  const int value = value_ < 0 ? here_.percent : value_;
  handle_ = Rect(D(wide ? 440 : 228), placeY(0) - D(8), 0, placeY(100) - placeY(0) + D(16));
  handle_.width = renderer.getScreenWidth() - handle_.x;
  const Rect line = themeSliderLine(renderer, track_);
  themeDots(renderer, line);
  renderer.fillRect(line.x, line.y, line.width, placeY(here_.percent) - line.y, true);
  icon(icon_cc_minus.ink, lineX, D(at.minus), BOOKMARK);
  icon(icon_cc_plus.ink, lineX, D(at.plus), BOOKMARK);
  const int half = D(28);
  addHit(Rect(lineX - half, body().y, 2 * half, handle_.y - body().y), Part::Minus);
  const int below = handle_.y + handle_.height;
  addHit(Rect(lineX - half, below, 2 * half, body().y + body().height - below), Part::Plus);

  std::vector<int> taken;
  const auto label = [&](const int percent, const EpdFontFamily::Style style) {
    const int y = placeY(percent);
    if (std::any_of(taken.begin(), taken.end(), [&](const int other) { return std::abs(other - y) < D(LABEL_ROOM); })) {
      return;
    }
    taken.push_back(y);
    snprintf(number, sizeof(number), "%d%%", percent);
    text(FONT, lineX + D(LABEL_GAP), y, number, style);
  };
  const int knobY = placeY(value);
  taken.push_back(knobY);
  if (value != here_.percent) label(here_.percent, BOLD);
  const auto percentOf = [&](const int order) {
    const float at = bookmarks_[bookmarkOrder_[order]].percentage;
    const int percent = std::clamp(static_cast<int>(at * 100.0f + 0.5f), 0, 100);
    // A bookmark has the start of its page, the place here the end of it: on the open page they are the same.
    return at >= here_.fraction - 0.0001f && percent < here_.percent ? here_.percent : percent;
  };
  const int bookmarks = static_cast<int>(bookmarks_.size());
  firstBookmark_ = std::clamp(firstBookmark_, 0, std::max(0, bookmarks - ROWS));
  const int rows = wide ? 0 : std::min(ROWS, bookmarks);
  for (int row = 0; row < rows; ++row) label(percentOf(firstBookmark_ + row), BOLD);
  for (int percent = 0; percent <= 100; percent += at.step) label(percent, REGULAR);

  // The bookmarks.
  for (int row = 0; row < rows; ++row) {
    const int order = firstBookmark_ + row;
    const int index = bookmarkOrder_[order];
    const int y = D(FIRST_ROW + row * ROW);
    const auto name = renderer.truncatedText(FONT, bookmarkName(index), D(ROW_TEXT), BOLD);
    text(FONT, left, y, name.c_str(), BOLD);
    themeSliderLink(renderer, left + renderer.getTextWidth(FONT, name.c_str(), BOLD) + D(8), y, placeY(percentOf(order)),
                    lineX, D(5), /*overOthers=*/false);
    addHit(Rect(0, y - D(ROW) / 2, D(LEFT_WIDTH + 12), D(ROW)), Part::Bookmark, index);
  }

  // What is entered.
  int caretX = left;
  if (value_ >= 0) {
    snprintf(number, sizeof(number), "%d%%", value_);
    const int end = left + renderer.getTextWidth(LARGE_FONT, number, BOLD);
    if (!wide) themeSliderLink(renderer, end + D(16), D(at.entryY), knobY, lineX, D(6), /*overOthers=*/true);
    text(LARGE_FONT, left, D(at.entryY), number, BOLD);
    caretX = end + D(4);
  }
  renderer.fillRect(caretX, D(at.entryY) - D(13), D(2), D(26), true);
  themeDots(renderer, Rect(left, D(at.entryLine), width, D(DOT_SMALL)));

  dot(lineX, knobY, DOT_LARGE);
  const int stub = D(STUB_WIDTH);
  renderer.fillRoundedRect(lineX, knobY - stub / 2, D(STUB), stub, stub / 2, Color::Black);
  snprintf(number, sizeof(number), "%d%%", value);
  renderer.drawText(FONT, lineX + D(STUB + 6), knobY - fontHeight / 2, number, true, BOLD);
  handleAt_ = value * 10;
  dragline::knobDrawn(renderer, track_, handleAt_);

  // The keys. Upright, the first and the last column are under icons of the strip.
  const int firstX = wide ? D(at.keyX) : stripIconX(renderer, 0);
  const int step = wide ? D(at.keyWidth) : (stripIconX(renderer, COLUMNS) - firstX) / (COLUMNS - 1);
  const int keysLeft = wide ? firstX - step / 2 : 0;
  const int keysRight = wide ? firstX + step * 5 / 2 : D(LEFT_WIDTH + 24);
  for (int row = 0; row < KEY_ROWS; ++row) {
    for (int column = 0; column < COLUMNS; ++column) {
      const int x = firstX + step * column;
      const int y = D(at.firstKey + row * at.keyHeight);
      const int x0 = column == 0 ? keysLeft : x - step / 2;
      const int x1 = column == COLUMNS - 1 ? keysRight : x + step / 2;
      const Rect cell(x0, y - D(at.keyHeight) / 2, x1 - x0, D(at.keyHeight));
      if (row == KEY_ROWS - 1 && column != 1) {
        icon(column == 0 ? icon_k_corner_down_left.ink : icon_k_delete.ink, x, y, 27);
        addHit(cell, column == 0 ? Part::Enter : Part::Delete);
        continue;
      }
      const int digit = row == KEY_ROWS - 1 ? 0 : row * COLUMNS + column + 1;
      const char key[2] = {static_cast<char>('0' + digit), '\0'};
      text(KEY_FONT, x - renderer.getTextWidth(KEY_FONT, key) / 2, y, key, REGULAR);
      addHit(cell, Part::Key, digit);
    }
  }
}

void EpubReaderNavigationActivity::render(RenderLock&&) {
  if (popup_.processRender(renderer, mappedInput)) return;
  renderer.clearScreen();
  hits_.clear();
  shown_.clear();
  handle_ = Rect();
  drawHeader();
  if (view_ == View::Percent) {
    drawPercent();
  } else {
    drawLine();
  }
  drawFoot();
  renderer.displayBuffer();
}
