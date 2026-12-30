#include "WikiArticleActivity.h"

#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "SdCardFontSystem.h"
#include "WikiHtml.h"
#include "WikiIndexActivity.h"
#include "activities/ActivityManager.h"
#include "activities/reader/EpubReaderUtils.h"
#include "activities/reader/ReaderUtils.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"

namespace {
// Design px (see designToLogical).
constexpr int SIDE = 20;
constexpr int ABOVE_TEXT = 16;
// Layout runs between looks at the input, this long at a time.
constexpr uint32_t LAYOUT_STEP_MS = 40;
// A short article is finished within this, and then its first frame has the page count.
constexpr uint32_t WAIT_FOR_COUNT_MS = 400;
constexpr uint32_t WAIT_FOR_REST_MS = 3000;
// For repeat().
constexpr int STEP_INDEX = 1;
constexpr int STEP_LINKS = 2;
constexpr int STEP_ANSWER = 3;
}  // namespace

void WikiArticleActivity::onEnter() {
  Activity::onEnter();
  {
    RenderLock lock(*this);
    sdFontSystem.ensureLoaded(renderer);
  }
  open(here_);
}

// The render lock is held in onExit and prepareForSleep.
void WikiArticleActivity::onExit() {
  rememberPlace();
  menu_.release();
  pages_.clear();
  if (auto* fonts = renderer.getFontCacheManager()) fonts->releaseSdFontCaches();
  Activity::onExit();
}

void WikiArticleActivity::prepareForSleep() { rememberPlace(); }

Rect WikiArticleActivity::textArea() const {
  const auto& metrics = UITheme::getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int side = designToLogical(renderer, SIDE);
  const int top = content.y + designToLogical(renderer, ABOVE_TEXT);
  int bottom = renderer.getScreenHeight() - statusBarHeight();
  return Rect{content.x + side, top, content.width - 2 * side, bottom - top};
}

void WikiArticleActivity::open(const Place& place) {
  RenderLock lock(*this);
  here_ = place;
  target_ = place.position;
  page_ = top_ = 0;
  placed_ = turnWhenReady_ = false;
  changed_ = true;
  links_.clear();
  title_.clear();
  openedAt_ = millis();
  const bool titled = articles_->title(place.article, title_);
  const Rect area = textArea();  // depends on the title
  failed_ = !titled ||
            !pages_.begin(renderer, *articles_, place.article, area.width, area.height);
  if (failed_) {
    pages_.clear();
    if (title_.empty()) title_ = tr(STR_WIKI);
    requestUpdate();
    return;
  }
  articles_->opened(place.article, title_, place.position);
  APP_STATE.viewing(CrossPointState::Content::Wiki);
}

// Keeps the place for the Recent and Saved lists. The caller holds the render lock.
void WikiArticleActivity::rememberPlace() {
  if (failed_ || !placed_) return;
  here_.position = pages_.position(page_);
  articles_->left(here_.article, title_, here_.position);
}

void WikiArticleActivity::follow(const uint32_t article) {
  {
    RenderLock lock(*this);
    rememberPlace();
  }
  if (trail_.size() == TRAIL_MAX) trail_.erase(trail_.begin());
  trail_.push_back(here_);
  open(Place{article, 0});
}

void WikiArticleActivity::goBack() {
  if (trail_.empty()) {
    finish();
    return;
  }
  {
    RenderLock lock(*this);
    rememberPlace();
  }
  const Place place = trail_.back();
  trail_.pop_back();
  open(place);
}

void WikiArticleActivity::layOut() {
  if (failed_ || pages_.done()) return;
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  if (!pages_.work(LAYOUT_STEP_MS)) {
    // What is laid out can still be read; with nothing to show, say so.
    if (pages_.count() == 0) {
      failed_ = true;
      requestUpdate();
      return;
    }
  }
  const bool done = pages_.done();
  if (!placed_) {
    if (pages_.isLaidOut(target_) && (done || millis() - openedAt_ >= WAIT_FOR_COUNT_MS)) {
      page_ = pages_.pageAt(target_);
      placed_ = true;
      requestUpdate();
    }
  } else if (turnWhenReady_ && page_ + 1 < pages_.count()) {
    ++page_;
    top_ = 0;
    changed_ = true;
    turnWhenReady_ = false;
    requestUpdate();
  }
  if (done) {
    turnWhenReady_ = false;
    changed_ = true;  // the page count is final now: the status bar percent changes
    requestUpdate();
    LOG_INF("WIKI", "Laid out %d pages in %lu ms", pages_.count(), millis() - openedAt_);
  }
}

void WikiArticleActivity::turn(const int delta) {
  if (!placed_) return;
  RenderLock lock(*this);
  MovedPages::Place to{page_ + delta, 0};
  if (top_ > 0) {
    // From moved text a turn goes on where the screen ends.
    if (delta > 0) {
      movedPages().view({page_, top_}, &to);
    } else {
      to = movedPages().before({page_, top_});
    }
  }
  if (to.page >= pages_.count()) {
    turnWhenReady_ = !pages_.done();
    return;
  }
  if (to.page < 0) return;
  page_ = to.page;
  top_ = to.top;
  changed_ = true;
  requestUpdate();
}

// The caller holds the render lock.
MovedPages WikiArticleActivity::movedPages() {
  const Rect area = textArea();
  return MovedPages(renderer,
                    SETTINGS.readerRenderSpec(static_cast<uint16_t>(area.width), static_cast<uint16_t>(area.height)),
                    pages_.count(), [this](const int page) { return pages_.load(page); });
}

void WikiArticleActivity::moveText(const int down) {
  if (!placed_ || failed_) return;
  RenderLock lock(*this);
  const MovedPages::Place to = movedPages().moved({page_, top_}, -down);
  if (to.page == page_ && to.top == top_) return;
  page_ = to.page;
  top_ = to.top;
  turnWhenReady_ = false;
  changed_ = true;
  requestUpdate();
}

void WikiArticleActivity::toggleSaved() {
  if (failed_) return;
  {
    RenderLock lock(*this);
    articles_->toggleSaved(here_.article, title_, placed_ ? pages_.position(page_) : here_.position);
  }
  // Takes the render lock itself, which cannot be taken twice.
  menu_.setTileOn(bookmarkTile_, articles_->isSaved(here_.article, title_));
  requestUpdate();
}

// Confirm, for reading with the buttons alone: the links on the page as a list.
void WikiArticleActivity::showLinks() {
  std::vector<uint32_t> articles;
  std::vector<std::string> names;
  {
    RenderLock lock(*this);
    for (const PageLink& link : links_) {
      uint32_t article = 0;
      std::string name;
      if (!wiki::HtmlWriter::parseHref(link.href, article) ||
          std::find(articles.begin(), articles.end(), article) != articles.end() ||
          !articles_->title(article, name)) {
        continue;
      }
      articles.push_back(article);
      names.push_back(std::move(name));
    }
  }
  if (articles.empty()) return;
  noteStep({screenstate::Step::Kind::Action, STEP_LINKS, {}});
  popup_.show(StrId::STR_WIKI_LINKS, std::move(names), 0,
              [this, articles = std::move(articles)](const int index) { follow(articles[index]); });
  requestUpdate();
}

bool WikiArticleActivity::handleTap() {
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  uint32_t article = 0;
  bool onLink = false;
  {
    RenderLock lock(*this);
    const Rect area = textArea();
    const PageLink* link = SETTINGS.touchReaderControls ? EpubReaderUtils::linkAtPoint(links_, x, y, area.x, area.y)
                                                        : nullptr;
    onLink = link && wiki::HtmlWriter::parseHref(link->href, article);
  }
  if (onLink) {
    haptic_feedback::touchAction();
    follow(article);
    return true;
  }
  return false;
}

int WikiArticleActivity::currentHeading() const {
  const auto& headings = pages_.headings();
  int current = -1;
  for (size_t i = 0; i < headings.size(); ++i) {
    if (pages_.isLaidOut(headings[i].position) && pages_.pageAt(headings[i].position) <= page_) {
      current = static_cast<int>(i);
    }
  }
  return current;
}

uint8_t WikiArticleActivity::topLevel() const {
  uint8_t top = UINT8_MAX;
  for (const auto& heading : pages_.headings()) top = std::min(top, heading.level);
  return top;
}

Theme::BookChapters WikiArticleActivity::bookChapters() const {
  Theme::BookChapters chapters;
  const auto& headings = pages_.headings();
  if (!hasIndex()) return chapters;
  const uint8_t top = topLevel();
  std::vector<uint32_t> positions;
  for (const auto& heading : headings) {
    if (heading.level <= top) positions.push_back(heading.position);
  }
  if (positions.empty()) return chapters;
  const int current = currentHeading();
  int section = 0;
  int idx = 0;
  for (int i = 0; i < static_cast<int>(headings.size()); ++i) {
    if (headings[i].level > top) continue;
    if (i <= current) section = idx;
    ++idx;
  }
  chapters.current = section;
  const uint32_t lastPagePos = pages_.count() > 0 ? pages_.position(pages_.count() - 1) : 0;
  for (size_t i = 0; i < positions.size(); ++i) {
    const uint32_t next = i + 1 < positions.size() ? positions[i + 1] : lastPagePos;
    chapters.sizes.push_back(next > positions[i] ? next - positions[i] : 1);
  }
  return chapters;
}

std::string WikiArticleActivity::statusTitle() const {
  const auto sb = SETTINGS.statusBarSpec();
  if (sb.titleMode == CrossPointSettings::STATUS_BAR_TITLE::CHAPTER_TITLE) {
    const int current = currentHeading();
    if (current >= 0) return pages_.headings()[current].title;
    return title_;
  }
  if (sb.titleMode == CrossPointSettings::STATUS_BAR_TITLE::BOOK_TITLE) return title_;
  return "";
}

float WikiArticleActivity::statusProgress() const {
  return pages_.count() > 0 ? (page_ + 1) * 100.0f / pages_.count() : 0.0f;
}

int WikiArticleActivity::statusBarHeight() const {
  constexpr int CLEARANCE = 4;
  return CLEARANCE + GUI.menuStatusBar(renderer, statusProgress(), statusTitle(), bookChapters(), false);
}

void WikiArticleActivity::openMenu() {
  if (!placed_) return;
  ContentMenu::Sheet sheet;
  sheet.tiles.push_back({&icon_k_house, tr(STR_BTN_HOME)});
  {
    RenderLock lock(*this);
    const auto add = [&sheet](const MaskArt& icon, const char* label, const bool on = false) {
      sheet.tiles.push_back({&icon, label, on});
      return static_cast<int>(sheet.tiles.size()) - 1;
    };
    indexTile_ = hasIndex() ? add(icon_k_list, tr(STR_WIKI_INDEX)) : -1;
    answerTile_ = articles_->canAnswer() ? add(icon_k_reply, tr(STR_MAIL_REPLY)) : -1;
    bookmarkTile_ = add(icon_k_bookmark, tr(STR_BOOKMARK_OPTION), articles_->isSaved(here_.article, title_));
    // The status bar is drawn over the sheet's foot in render(), as the book's menu does.
    sheet.bottomReserve = statusBarHeight();
  }
  menu_.open(std::move(sheet));
  requestUpdate();
}

void WikiArticleActivity::openIndex() {
  std::vector<WikiIndexActivity::Section> sections;
  int current = -1;
  menu_.close();
  {
    RenderLock lock(*this);
    menu_.release();
    changed_ = true;  // the index draws over the page
    const uint8_t top = topLevel();
    sections.reserve(pages_.headings().size());
    for (const auto& heading : pages_.headings()) {
      sections.push_back({heading.title,
                          pages_.isLaidOut(heading.position) ? std::to_string(pages_.pageAt(heading.position) + 1) : "",
                          heading.level > top});
    }
    current = currentHeading();
  }
  auto screen = makeUniqueNoThrow<WikiIndexActivity>(renderer, mappedInput, title_, std::move(sections), current);
  if (!screen) {
    LOG_ERR("WIKI", "OOM: index screen");
    return;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_INDEX, {}});
  startActivityForResult(std::move(screen), [this](const ActivityResult& result) {
    if (const auto* picked = std::get_if<PageResult>(&result.data); picked && !result.isCancelled) {
      goToHeading(static_cast<int>(picked->page));
    }
  });
}

bool WikiArticleActivity::hasIndex() const {
  const auto& headings = pages_.headings();
  return headings.size() > 1 || (headings.size() == 1 && headings[0].position > 0);
}

bool WikiArticleActivity::openAnswer() {
  menu_.close();
  std::unique_ptr<Activity> screen;
  {
    RenderLock lock(*this);
    menu_.release();
    changed_ = true;  // it draws over the page
    screen = articles_->answer(renderer, mappedInput, here_.article);
  }
  if (!screen) {
    LOG_ERR("WIKI", "OOM: answer screen");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_ANSWER, {}});
  startActivityForResult(std::move(screen), [](const ActivityResult&) {});
  return true;
}

void WikiArticleActivity::goToHeading(const int index) {
  RenderLock lock(*this);
  if (index >= static_cast<int>(pages_.headings().size())) return;
  target_ = pages_.headings()[index].position;
  turnWhenReady_ = false;
  changed_ = true;
  // Further on than the layout has come: layOut() shows it when it gets there.
  placed_ = pages_.isLaidOut(target_);
  top_ = 0;
  if (placed_) page_ = pages_.pageAt(target_);
}

bool WikiArticleActivity::handleMenu() {
  const auto choice = menu_.handleInput(mappedInput);
  if (!choice.handled) return menu_.isOpen();
  requestUpdate();
  if (choice.tile >= 0) {
    haptic_feedback::touchAction();
    if (choice.tile == bookmarkTile_) {
      toggleSaved();
    } else if (choice.tile == indexTile_) {
      openIndex();
    } else if (choice.tile == answerTile_) {
      openAnswer();
    } else {
      finish();  // to the list of articles
    }
  } else if (choice.toPlace) {
    haptic_feedback::touchAction();
    if (choice.place == navstrip::Place::Wiki) {
      finish();  // to the list of articles
    } else {
      menu_.leaveFor(choice.place);
    }
  }
  return true;
}

bool WikiArticleActivity::handleHomeGesture() {
  if (failed_) return false;
  if (menu_.isOpen()) {
    menu_.close();
    requestUpdate();
  } else {
    openMenu();
  }
  return true;
}

bool WikiArticleActivity::handleLightPanelGesture() {
  if (failed_) return false;
  return menu_.isOpen() || handleHomeGesture();
}

void WikiArticleActivity::saveState(const JsonObject state) const {
  state["article"] = here_.article;
  state["title"] = title_;
  state["at"] = placed_ ? pages_.position(page_) : target_;
  if (top_ > 0) state["top"] = top_;
  const JsonArray trail = state["trail"].to<JsonArray>();
  for (const Place& place : trail_) {
    trail.add(place.article);
    trail.add(place.position);
  }
  if (menu_.isOpen()) menu_.saveView(state["menu"].to<JsonObject>());
}

bool WikiArticleActivity::restoreState(const JsonObjectConst state) {
  const Place place{state["article"] | UINT32_MAX, state["at"] | 0u};
  std::string title;
  {
    RenderLock lock(*this);
    articles_->title(place.article, title);
  }
  if (title.empty() || title != (state["title"] | "")) return false;  // the archive was replaced
  const JsonArrayConst trail = state["trail"];
  for (size_t i = 0; i + 1 < trail.size() && trail_.size() < TRAIL_MAX; i += 2) {
    trail_.push_back(Place{trail[i] | 0u, trail[i + 1] | 0u});
  }
  open(place);
  top_ = state["top"] | 0;
  return true;
}

bool WikiArticleActivity::settle() {
  layOut();
  return placed_ || failed_;
}

void WikiArticleActivity::layOutRest() {
  const uint32_t start = millis();
  while (!failed_ && !pages_.done() && millis() - start < WAIT_FOR_REST_MS) layOut();
}

void WikiArticleActivity::restoreMenu(const JsonObjectConst state) {
  if (state["menu"].isNull()) return;
  layOutRest();
  openMenu();
  menu_.restoreView(state["menu"]);
}

bool WikiArticleActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action || !placed_) return Activity::repeat(step, child);
  if (step.index == STEP_ANSWER) return openAnswer();
  if (step.index == STEP_LINKS) {
    showLinks();
  } else {
    layOutRest();
    if (!hasIndex()) return false;
    openIndex();
  }
  return true;
}

bool WikiArticleActivity::showsSideMark(sidemark::Turns& turns) const {
  turns = ReaderUtils::swipeTurns();
  return placed_ && !failed_ && !menu_.isOpen() && !popup_.isActive();
}

void WikiArticleActivity::loop() {
  layOut();
  if (handleMenu()) return;
  if (popup_.handleInput(mappedInput, [this] { requestUpdate(); })) return;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    goBack();
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    showLinks();
    return;
  }
  if (handleTap()) return;
  if (ReaderUtils::isTouchMenuGesture(renderer, mappedInput)) {
    haptic_feedback::touchAction();
    openMenu();
    return;
  }

  const auto touch = ReaderUtils::detectTouchPageTurn(renderer, mappedInput, false);
  if (touch.prev || touch.next) {
    if (touch.tapped()) haptic_feedback::touchAction();
    turn(touch.next ? 1 : -1);
    return;
  }
  if (sidemark::liftedAlong() != 0 && SETTINGS.touchReaderControls) {
    moveText(sidemark::liftedAlong());
    return;
  }
  const auto front = ReaderUtils::getFrontPageTurnButtons(mappedInput);
  buttonNavigator_.onPressAndContinuous({MappedInputManager::Button::PageForward, front.next}, [this] { turn(1); });
  buttonNavigator_.onPressAndContinuous({MappedInputManager::Button::PageBack, front.previous}, [this] { turn(-1); });
}

void WikiArticleActivity::render(RenderLock&&) {
  if (popup_.processRender(renderer, mappedInput)) {
    menu_.release();  // the frame has the popup now
    return;
  }
  // Until its first page is known, the screen before stays: a frame without text would only be a flash.
  if (!placed_ && !failed_) return;
  if (!menu_.pageReady(!changed_)) drawPage();
  changed_ = false;
  menu_.finishFrame();
  if (menu_.isOpen()) GUI.menuStatusBar(renderer, statusProgress(), statusTitle(), bookChapters(), true);
  menu_.show();
}

void WikiArticleActivity::drawPage() {
  renderer.clearScreen();
  if (failed_) {
    const auto& metrics = UITheme::getMetrics();
    GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                   title_.c_str());
    links_.clear();
    drawMessageScreen(renderer, MessageIcon::Error, tr(STR_WIKI_ARTICLE_FAILED), nullptr, nullptr, true);
    return;
  }

  const Rect area = textArea();
  if (const auto page = movedPages().view({page_, top_})) {
    const int font = SETTINGS.getReaderFontId();
    // Drawn twice: the first pass only collects the glyphs, so that they are loaded together.
    auto scope = renderer.getFontCacheManager()->createPrewarmScope();
    page->render(renderer, font, area.x, area.y);
    scope.endScanAndPrewarm();
    page->render(renderer, font, area.x, area.y);
    links_ = page->links;
  } else {
    links_.clear();
    LOG_ERR("WIKI", "Cannot read page %d", page_);
  }
  GUI.menuStatusBar(renderer, statusProgress(), statusTitle(), bookChapters(), true);
}
