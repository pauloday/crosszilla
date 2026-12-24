#include "BookDetailsActivity.h"

#include <Epub.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#include "ReadStateStore.h"
#include "RecentBooksStore.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "util/BookProgress.h"

namespace fui = freeink::ui;

namespace {
bool endsWithIgnoreCase(const std::string& s, const char* suffix) {
  const size_t n = strlen(suffix);
  if (s.size() < n) return false;
  for (size_t i = 0; i < n; ++i) {
    if (tolower(static_cast<unsigned char>(s[s.size() - n + i])) != suffix[i]) return false;
  }
  return true;
}

// "en", "en-US" or "EN_gb" -> the UI language list's own name for it ("English");
// a language the device has no name for shows as written.
std::string languageLabel(const std::string& tag) {
  size_t end = 0;
  while (end < tag.size() && tag[end] != '-' && tag[end] != '_') ++end;
  std::string primary = tag.substr(0, end);
  for (char& c : primary) c = static_cast<char>(toupper(static_cast<unsigned char>(c)));
  for (uint8_t i = 0; i < getLanguageCount(); ++i) {
    if (primary == LANGUAGE_CODES[i]) return LANGUAGE_NAMES[i];
  }
  return tag;
}
}  // namespace

BookDetailsActivity::BookDetailsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string path,
                                         std::string title, std::string author)
    : UiListActivity("BookDetails", renderer, mappedInput),
      path(std::move(path)),
      title(std::move(title)),
      author(std::move(author)) {}

void BookDetailsActivity::onEnter() {
  UiListActivity::onEnter();
  nav.selected = 0;
  collect();
  requestUpdate();
}

// Gathers what is known about the book once, on the loop task: the title and author the Library already
// has, the read state, the file name, and the package data of an EPUB.
void BookDetailsActivity::collect() {
  rows.clear();
  rows.push_back({tr(STR_TITLE), title});
  if (!author.empty()) rows.push_back({tr(STR_AUTHOR), author});

  // Reading = opened and not finished; Finished; Unread otherwise (as the Library's tabs).
  std::string status;
  if (READ_STATE.isFinished(path)) {
    status = tr(STR_LIBRARY_TAB_FINISHED);
  } else {
    bool opened = false;
    for (const RecentBook& book : RECENT_BOOKS.getBooks()) opened = opened || book.path == path;
    if (!opened) {
      status = tr(STR_LIBRARY_TAB_UNREAD);
    } else {
      // The same estimate as the Reading shelf.
      int percent = -1;
      int page = 0;
      int total = 0;
      if (loadBookPages(path, page, total) && total > 0) {
        percent = page * 100 / total;
      } else {
        percent = loadBookProgress(path);
      }
      char buf[40];
      if (percent >= 0) {
        snprintf(buf, sizeof(buf), tr(STR_BOOK_READING_PERCENT), percent);
        status = buf;
      } else {
        status = tr(STR_LIBRARY_TAB_READING);
      }
    }
  }
  rows.push_back({tr(STR_BOOK_STATUS), status});

  const size_t slash = path.find_last_of('/');
  rows.push_back({tr(STR_BOOK_FILE_NAME), slash == std::string::npos ? path : path.substr(slash + 1)});

  if (endsWithIgnoreCase(path, ".epub")) {
    if (auto epub = makeUniqueNoThrow<Epub>(path, "/.crosspoint")) {
      Epub::SyncMetadata meta;
      if (epub->loadSyncMetadata(meta)) {
        if (!meta.language.empty()) rows.push_back({tr(STR_LANGUAGE), languageLabel(meta.language)});
        if (!meta.series.empty()) {
          rows.push_back({tr(STR_BOOK_SERIES), meta.series});
          if (meta.seriesIndex && std::isfinite(*meta.seriesIndex)) {
            // The book does not say how many books the series has, so only the position is shown.
            char buf[16];
            const float index = *meta.seriesIndex;
            if (index == std::floor(index)) {
              snprintf(buf, sizeof(buf), "%d", static_cast<int>(index));
            } else {
              snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(index));
            }
            rows.push_back({tr(STR_BOOK_IN_SERIES), buf, true});
          }
        }
        if (!meta.isbn.empty()) rows.push_back({tr(STR_BOOK_ISBN), meta.isbn});
        if (!meta.asin.empty()) rows.push_back({tr(STR_BOOK_ASIN), meta.asin});
      }
    }
  }

  items.assign(rows.size(), fui::ListItem{});
  for (size_t i = 0; i < rows.size(); ++i) {
    items[i].label = rows[i].label;
    items[i].value = rows[i].value.c_str();
    items[i].actionValue = static_cast<int16_t>(i);
  }
}

void BookDetailsActivity::saveState(const JsonObject state) const {
  UiListActivity::saveState(state);
  if (chapters) saveNav(chaptersNav, state["chapters"].to<JsonArray>());
}

bool BookDetailsActivity::restoreState(const JsonObjectConst state) {
  UiListActivity::restoreState(state);
  if (state["chapters"].isNull()) return true;
  showChapters(true);
  RenderLock lock(*this);
  restoreNav(chaptersNav, state["chapters"]);
  return true;
}

const char* BookDetailsActivity::headerTitle() const { return tr(STR_BOOK_DETAILS); }

UIIcon BookDetailsActivity::rowIcon(const int index) const {
  if (chapters) return UIIcon::None;  // chapter rows share these indexes
  return index >= 0 && index < static_cast<int>(rows.size()) && rows[index].inSeries ? UIIcon::BookInSeries
                                                                                     : UIIcon::None;
}

int BookDetailsActivity::listCount() const {
  if (!chapters) return static_cast<int>(rows.size());
  return epub ? epub->getTocItemsCount() : 0;
}

// Switches tab. Opening the tab loads the book (building its cache if it has none), which gives the chapter list.
void BookDetailsActivity::showChapters(const bool show) {
  if (show == chapters) return;
  if (show && !epubTried) {
    epubTried = true;
    if (endsWithIgnoreCase(path, ".epub")) {
      // Loaded outside the render lock (it can take a while); only the hand-over is locked.
      std::shared_ptr<Epub> book;
      if (auto made = makeUniqueNoThrow<Epub>(path, "/.crosspoint")) {
        if (made->load(true, true)) book = std::shared_ptr<Epub>(made.release());
      }
      RenderLock lock(*this);
      epub = std::move(book);
      chapters = show;
      app.clearTapFlash();
      requestUpdate();
      return;
    }
  }
  RenderLock lock(*this);
  chapters = show;
  app.clearTapFlash();
  requestUpdate();
}

bool BookDetailsActivity::handleCustomInput() {
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  BaseTheme::SegmentedHeaderLayout hits;
  {
    RenderLock lock(*this);  // the render task writes these while it draws the header
    hits = headerHits;
  }
  for (int i = 0; i < hits.count; i++) {
    const Rect& r = hits.segment[i];
    if (x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height) {
      showChapters(i == 1);
      return true;
    }
  }
  return false;
}

// The header: title row with the back button, and the Information / Chapters control under it.
void BookDetailsActivity::drawChrome() {
  const char* labels[2] = {tr(STR_BOOK_INFORMATION), tr(STR_CHAPTERS)};
  BaseTheme::SegmentedHeaderSpec spec;
  spec.title = tr(STR_BOOK_DETAILS);
  spec.labels = labels;
  spec.count = 2;
  spec.selected = chapters ? 1 : 0;
  spec.back = true;
  spec.tall = true;
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawSegmentedHeader(
      renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.tallSegmentedHeaderHeight(renderer)}, spec,
      headerHits);
}

void BookDetailsActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, false, false);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + GUI.tallSegmentedHeaderHeight(renderer)), 0,
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), 0});

  fui::ListProps props;
  const bool themed = prepareThemedRows(props);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  if (!chapters) {
    props.items = items.data();
    props.count = static_cast<uint16_t>(items.size());
    syncListViewport(screen, props);
    drawRows(screen, props, themed);
    return;
  }

  if (listCount() == 0) {
    screen.centeredText(tr(STR_NO_CHAPTERS), screen.theme().bodyText);
    return;
  }
  props.count = static_cast<uint16_t>(listCount());
  syncListViewport(screen, props);
  window.refresh(renderer, *epub, activeNav().top, -1);
  props.items = window.items;
  props.itemsWindowFirst = static_cast<uint16_t>(window.start);
  drawRows(screen, props, themed);
}
