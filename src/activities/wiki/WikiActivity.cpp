#include "WikiActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "CrossPointState.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "WikiArticleActivity.h"
#include "activities/ActivityManager.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/StatusLine.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/icons/kaftIcons.h"

namespace fui = freeink::ui;

namespace {
constexpr char LAST_FILE[] = "/.crosspoint/wiki.txt";
constexpr size_t RESULTS_MAX = 100;
// For repeat().
constexpr int STEP_SEARCH = 1;
constexpr int STEP_ARTICLE = 2;
constexpr int ROWS_MAX = 32000;  // the row numbers are 16 bits

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}
}  // namespace

void WikiActivity::onEnter() {
  archives_ = WikiArchive::list();
  if (archives_.size() == 1) {
    openArchive(archives_[0]);
  } else if (!archives_.empty()) {
    std::string last;
    if (Storage.exists(LAST_FILE) && Storage.readFileToString("WIKI", LAST_FILE, 512, last) &&
        std::find(archives_.begin(), archives_.end(), last) != archives_.end()) {
      openArchive(last);
    }
  }
  UiListActivity::onEnter();
  if (resume_) openLastRead();
}

bool WikiActivity::openLastRead() {
  if (!archive_ || archive_->marks().recent().empty()) return false;
  uint32_t article = 0;
  uint32_t position = 0;
  {
    RenderLock lock(*this);
    const wiki::Mark& mark = archive_->marks().recent().front();
    position = mark.position;
    if (!archive_->locate(mark, article)) return false;
  }
  return openArticle(article, position);
}

// Does not take the render lock: onEnter runs before the first frame, activateIndex holds it.
bool WikiActivity::openArchive(const std::string& path) {
  auto archive = WikiArchive::open(path);
  if (!archive) return false;
  archive_ = std::move(archive);
  view_ = View::Articles;
  if (archives_.size() > 1) Storage.writeFile(LAST_FILE, path.c_str());
  return true;
}

int WikiActivity::listCount() const {
  switch (view_) {
    case View::Archives:
      return static_cast<int>(archives_.size());
    case View::Articles:
      return static_cast<int>(std::min<uint32_t>(archive_->reader().articleCount(), ROWS_MAX));
    case View::Recent:
      return static_cast<int>(archive_->marks().recent().size());
    case View::Saved:
      return static_cast<int>(archive_->marks().saved().size());
    case View::Results:
      return static_cast<int>(results_.size());
  }
  return 0;
}

std::string WikiActivity::rowTitle(const int index) {
  switch (view_) {
    case View::Archives:
      return WikiArchive::fileTitle(archives_[index]);
    case View::Articles: {
      wiki::Hit hit;
      archive_->reader().byPosition(static_cast<uint32_t>(index), hit);
      return hit.title;
    }
    case View::Recent:
      return archive_->marks().recent()[index].title;
    case View::Saved:
      return archive_->marks().saved()[index].title;
    case View::Results:
      return results_[index].title;
  }
  return {};
}

void WikiActivity::show(const View view) {
  RenderLock lock(*this);
  view_ = view;
  nav.reset();
  requestUpdate();
}

void WikiActivity::showTab(const int tab) {
  if (tab != this->tab()) show(static_cast<View>(static_cast<int>(View::Articles) + tab));
}

Rect WikiActivity::listArea() const {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int top = metrics.topPadding + (hasStrip() ? GUI.libraryHeaderHeight(renderer) : metrics.headerHeight);
  int bottom = content.y + content.height;
  if (inTabs()) bottom -= GUI.segmentedFooterHeight(renderer);
  if (!mappedInput.hasTouch()) bottom -= metrics.buttonHintsHeight;
  return Rect{content.x, top, content.width, std::max(0, bottom - top)};
}

void WikiActivity::buildScreen(UiScreen& screen) {
  const Rect area = listArea();
  screen.setContentMarginFromScreen(
      fui::Insets{fui::clampI16(area.y), 0, fui::clampI16(renderer.getScreenHeight() - area.y - area.height), 0});
  const int count = listCount();
  if (count == 0) {
    drawEmpty(area);
    return;
  }
  fui::ListProps props;
  props.count = static_cast<uint16_t>(count);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  const bool themed = prepareThemedRows(props);
  syncListViewport(screen, props);

  // Titles come from the card, so only the rows on screen are read, and one more for the clipped row at the bottom.
  const int first = props.topIndex;
  const int shown = std::clamp(std::max<int>(1, nav.visibleRows) + 2, 0, count - first);
  titles_.assign(static_cast<size_t>(shown), std::string());
  items_.assign(titles_.size(), fui::ListItem{});
  for (int i = 0; i < shown; ++i) {
    titles_[i] = rowTitle(first + i);
    items_[i].label = titles_[i].c_str();
    items_[i].actionValue = static_cast<int16_t>(first + i);
  }
  props.items = items_.data();
  props.itemsWindowFirst = static_cast<uint16_t>(first);
  props.itemsWindowCount = static_cast<uint16_t>(items_.size());
  drawRows(screen, props, themed);
}

void WikiActivity::drawEmpty(const Rect& area) {
  using Icon = BaseTheme::EmptyIcon;
  switch (view_) {
    case View::Archives:
      GUI.drawEmptyState(renderer, area, Icon::SdCard, tr(STR_WIKI_EMPTY), tr(STR_WIKI_EMPTY_BODY));
      break;
    case View::Recent:
      GUI.drawEmptyState(renderer, area, Icon::Unread, tr(STR_WIKI_NO_RECENT), tr(STR_WIKI_NO_RECENT_BODY));
      break;
    case View::Saved:
      GUI.drawEmptyState(renderer, area, Icon::List, tr(STR_WIKI_NO_SAVED), tr(STR_WIKI_NO_SAVED_BODY));
      break;
    default:
      GUI.drawEmptyState(renderer, area, Icon::File, tr(STR_WIKI_NO_RESULTS), nullptr);
      break;
  }
}

void WikiActivity::drawTitle(const Rect& header) {
  std::string title = tr(STR_WIKI);
  if (view_ == View::Results) {
    title = "“" + query_ + "”";
  } else if (view_ != View::Archives) {
    title = archive_->name();
  }
  if (!GUI.drawSearchHeader(renderer, header, title.c_str(), view_ != View::Archives, searchHit_)) {
    GUI.drawHeader(renderer, header, title.c_str());
  }
}

void WikiActivity::drawChrome() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect header{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight};
  footerHits_ = BaseTheme::SegmentedHeaderLayout();
  headerHits_ = BaseTheme::LibraryHeaderLayout();
  searchHit_ = Rect();
  if (hasStrip()) {
    GUI.drawLibraryHeader(
        renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)}, nullptr,
        /*divider=*/true, navstrip::Place::Wiki, headerHits_);
  } else {
    drawTitle(header);
  }
  if (!inTabs()) return;
  const char* labels[TABS] = {tr(STR_WIKI_ARTICLES), tr(STR_LIBRARY_TAB_RECENT), tr(STR_WIFI_SAVED_LABEL)};
  BaseTheme::SegmentedHeaderSpec spec;
  spec.labels = labels;
  spec.count = TABS;
  spec.selected = tab();
  const Rect area = listArea();
  GUI.drawSegmentedFooter(
      renderer, Rect{0, area.y + area.height, renderer.getScreenWidth(), GUI.segmentedFooterHeight(renderer)}, spec,
      footerHits_);
}

void WikiActivity::drawFooter() {
  if (inTabs()) {
    searchButton_.draw(renderer, listArea(), &icon_k_search);
  } else {
    searchButton_.clear();
  }
  UiListActivity::drawFooter();
}

bool WikiActivity::handleCustomInput() {
  if (searchButton_.tapped(renderer, mappedInput)) {
    app.clearTapFlash();
    typeSearch();
    return true;
  }
  if (view_ != View::Archives && !mappedInput.hasTouch() &&
      mappedInput.wasLongPressed(MappedInputManager::Button::Confirm, 700)) {
    typeSearch();
    return true;
  }
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  Rect search;
  BaseTheme::LibraryHeaderLayout header;
  BaseTheme::SegmentedHeaderLayout footer;
  {
    RenderLock lock(*this);
    search = searchHit_;
    header = headerHits_;
    footer = footerHits_;
  }
  if (contains(search, x, y)) {
    haptic_feedback::touchAction();
    app.clearTapFlash();
    typeSearch();
    return true;
  }
  navstrip::Place place;
  if (header.placeAt(x, y, place)) {
    haptic_feedback::touchAction();
    app.clearTapFlash();
    if (place != navstrip::Place::Wiki) {
      activityManager.goToPlace(place);
    } else {
      openLastRead();  // as the book icon does in the book list
    }
    return true;
  }
  for (int i = 0; i < footer.count; ++i) {
    if (!contains(footer.segment[i], x, y)) continue;
    haptic_feedback::touchAction();
    app.clearTapFlash();
    showTab(i);
    return true;
  }
  return false;
}

void WikiActivity::typeSearch() {
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_SEARCH), query_, 80);
  if (!keyboard) {
    LOG_ERR("WIKI", "OOM: keyboard");
    return;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_SEARCH, {}});
  startActivityForResult(std::move(keyboard), [this](const ActivityResult& result) {
    if (result.isCancelled) return;
    const std::string typed = std::get<KeyboardResult>(result.data).text;
    if (typed.find_first_not_of(' ') == std::string::npos) return;
    RenderLock lock(*this);
    if (view_ != View::Results) {
      viewBeforeSearch_ = view_;
      navBeforeSearch_ = nav;
    }
    query_ = typed;
    const uint32_t start = millis();
    results_ = archive_->reader().search(query_, RESULTS_MAX);
    LOG_INF("WIKI", "Search: %u titles in %lu ms", static_cast<unsigned>(results_.size()), millis() - start);
    view_ = View::Results;
    nav.reset();
  });
}

void WikiActivity::activateIndex(const int index) {
  app.clearTapFlash();
  uint32_t article = 0;
  uint32_t position = 0;
  bool found = false;
  {
    RenderLock lock(*this);
    switch (view_) {
      case View::Archives:
        if (openArchive(archives_[index])) {
          nav.reset();
        } else {
          statusline::set(tr(STR_FILE_OPEN_FAILED), statusline::Tone::Note, statusline::NOTE_MS);
        }
        requestUpdate();
        return;
      case View::Articles: {
        wiki::Hit hit;
        found = archive_->reader().byPosition(static_cast<uint32_t>(index), hit);
        article = hit.articleId;
        break;
      }
      case View::Recent:
      case View::Saved: {
        const auto& mark =
            view_ == View::Recent ? archive_->marks().recent()[index] : archive_->marks().saved()[index];
        position = mark.position;
        found = archive_->locate(mark, article);
        break;
      }
      case View::Results:
        article = results_[index].articleId;
        found = true;
        break;
    }
  }
  // An article a rebuilt archive no longer has opens as "can't be shown".
  if (!found) article = UINT32_MAX;
  openArticle(article, position);
}

bool WikiActivity::openArticle(const uint32_t article, const uint32_t position) {
  auto screen = makeUniqueNoThrow<WikiArticleActivity>(renderer, mappedInput, archive_, article, position);
  if (!screen) {
    LOG_ERR("WIKI", "OOM: article screen");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_ARTICLE, std::to_string(article)});
  startActivityForResult(std::move(screen), [this](const ActivityResult&) {
    // The article just read is now the first of the recent ones.
    if (view_ == View::Recent) nav.reset();
  });
  return true;
}

void WikiActivity::saveState(const JsonObject state) const {
  UiListActivity::saveState(state);
  state["view"] = static_cast<int>(view_);
  if (archive_) state["archive"] = archive_->path();
  if (view_ != View::Results) return;
  state["query"] = query_;
  state["before"] = static_cast<int>(viewBeforeSearch_);
  saveNav(navBeforeSearch_, state["navBefore"].to<JsonArray>());
}

bool WikiActivity::restoreState(const JsonObjectConst state) {
  const int view = state["view"] | -1;
  if (view < 0 || view > static_cast<int>(View::Results)) return false;
  RenderLock lock(*this);
  if (static_cast<View>(view) == View::Archives) {
    view_ = View::Archives;
  } else {
    const std::string path = state["archive"] | "";
    if (std::find(archives_.begin(), archives_.end(), path) == archives_.end()) return false;
    if ((!archive_ || archive_->path() != path) && !openArchive(path)) return false;
    view_ = static_cast<View>(view);
  }
  if (view_ == View::Results) {
    query_ = state["query"] | "";
    results_ = archive_->reader().search(query_, RESULTS_MAX);
    viewBeforeSearch_ = static_cast<View>(std::clamp<int>(state["before"] | 0, static_cast<int>(View::Articles),
                                                          static_cast<int>(View::Saved)));
    restoreNav(navBeforeSearch_, state["navBefore"]);
  }
  restoreNav(nav, state["nav"]);
  return true;
}

bool WikiActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action || !archive_) return UiListActivity::repeat(step, child);
  if (step.index == STEP_SEARCH) {
    typeSearch();
    return true;
  }
  // The article finds its own place in it.
  return step.index == STEP_ARTICLE && openArticle(strtoul(step.what.c_str(), nullptr, 10), 0);
}

void WikiActivity::onBackButton() {
  if (view_ == View::Results) {
    RenderLock lock(*this);
    view_ = viewBeforeSearch_;
    nav = navBeforeSearch_;
    query_.clear();
    results_.clear();
    requestUpdate();
  } else if (view_ != View::Archives && archives_.size() > 1) {
    show(View::Archives);
  } else if (APP_STATE.lastContent != CrossPointState::Content::Wiki) {
    onGoHome();
  } else if (!openLastRead()) {
    activityManager.goToLibrary();
  }
}

// Up / Down walk the rows; past the ends they go to the neighbouring tab, so that the keys reach every list.
void WikiActivity::navigateButtons() {
  using B = MappedInputManager::Button;
  if (inTabs()) {
    const int count = listCount();
    if (mappedInput.wasPressed(B::NavNext) && (count == 0 || nav.selected >= count - 1)) {
      showTab((tab() + 1) % TABS);
      return;
    }
    if (mappedInput.wasPressed(B::NavPrevious) && (count == 0 || nav.selected <= 0)) {
      showTab((tab() + TABS - 1) % TABS);
      return;
    }
  }
  if (listCount() > 0) UiListActivity::navigateButtons();
}
