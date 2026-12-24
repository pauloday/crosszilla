#include "AudioFindActivity.h"

#if CROSSFADE_AUDIO

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <PsramAlloc.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <new>

#include "AudioJobs.h"
#include "AudioTransferActivity.h"
#include "AudioUi.h"
#include "MappedInputManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "audio/PodcastLibrary.h"
#include "components/InputFeedback.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"

namespace {

namespace dir = audio::podcast::dir;
namespace librivox = apps::audiobooks::librivox;

constexpr const char* REGION_FILE = "/.crosspoint/apps/audio/find.txt";
constexpr size_t ANSWER_MAX = 192 * 1024;  // Apple's 25 shows are about 60 KB
constexpr size_t ABOUT_SHOWN = 420;

enum PodcastMenu : int { SEARCH, TOP, CATEGORIES, COUNTRY, PODCAST_MENU };
enum BookMenu : int { TITLE, AUTHOR, POPULAR, LATEST, GENRES, LANGUAGE, BOOK_MENU };

const char* uiCode() { return LANGUAGE_CODES[static_cast<int>(I18N.getLanguage())]; }

// Apple's categories, in the reader's language where this build has the word.
const char* categoryName(const int i) { return dir::category(i).name; }

std::string shortened(const char* text) {
  std::string out = text;
  if (out.size() <= ABOUT_SHOWN) return out;
  size_t cut = ABOUT_SHOWN;
  while (cut > 0 && out[cut] != ' ') --cut;
  out.resize(cut);
  return out + "\xE2\x80\xA6";
}

}  // namespace

void AudioFindActivity::onEnter() {
  librivox::setAllocator(&psram::alloc, &psram::grow, &std::free);
  loadRegion();
  levels_.push_back({List::Menu, 0, podcasts() ? tr(STR_PODCAST_FIND_PODCASTS) : tr(STR_AUDIO_FIND_AUDIOBOOKS),
                     freeink::ui::ListNav{}});
  AudioRowsActivity::onEnter();
}

void AudioFindActivity::onExit() {
  if (statusOn_) statusline::clear();
  AudioRowsActivity::onExit();
}

// The file holds the country's two letters and the language's name, a line each.
void AudioFindActivity::loadRegion() {
  char text[80] = {};
  if (HalFile f = Storage.open(REGION_FILE, O_RDONLY)) f.read(text, sizeof(text) - 1);
  char* second = strchr(text, '\n');
  if (second) *second++ = '\0';
  if (second) {
    if (char* end = strchr(second, '\n')) *end = '\0';
  }
  if (podcasts()) {
    region_ = dir::countryIndex(text) >= 0 ? text : dir::countryForLanguage(uiCode());
  } else {
    region_ = second && librivox::languageIndex(second) >= 0 ? second : librivox::languageForUi(uiCode());
  }
}

void AudioFindActivity::saveRegion() {
  char text[80] = {};
  if (HalFile f = Storage.open(REGION_FILE, O_RDONLY)) f.read(text, sizeof(text) - 1);
  std::string first = text;
  std::string second;
  const size_t cut = first.find('\n');
  if (cut != std::string::npos) {
    second = first.substr(cut + 1);
    first.resize(cut);
    if (const size_t end = second.find('\n'); end != std::string::npos) second.resize(end);
  }
  (podcasts() ? first : second) = region_;
  Storage.mkdir("/.crosspoint/apps/audio");
  HalFile f = Storage.open(REGION_FILE, O_WRONLY | O_CREAT | O_TRUNC);
  if (!f) return;
  const std::string out = first + "\n" + second + "\n";
  f.write(reinterpret_cast<const uint8_t*>(out.data()), out.size());
}

int AudioFindActivity::listCount() const {
  const Level& level = levels_.back();
  switch (level.list) {
    case List::Menu:
      return podcasts() ? PODCAST_MENU : BOOK_MENU;
    case List::Topics:
      return podcasts() ? dir::categoryCount() : librivox::topGenreCount();
    case List::Subtopics:
      return librivox::familyCount(level.topic);
    case List::Regions:
      return podcasts() ? dir::countryCount() : librivox::languageCount();
    case List::Results:
      return podcasts() ? shows_.count() : books_.count() + (books_.more() && books_.count() > 0 ? 1 : 0);
  }
  return 0;
}

void AudioFindActivity::fillRow(const int index, Row& row) {
  const Level& level = levels_.back();
  switch (level.list) {
    case List::Menu:
      if (podcasts()) {
        const char* titles[] = {tr(STR_SEARCH), tr(STR_PODCAST_TOP_SHOWS), tr(STR_PODCAST_CATEGORIES),
                                tr(STR_PODCAST_COUNTRY)};
        row.title = titles[index];
        if (index == COUNTRY) {
          const int c = dir::countryIndex(region_.c_str());
          row.value = c >= 0 ? dir::country(c).name : region_;
        }
      } else {
        const char* titles[] = {tr(STR_AUDIO_SEARCH_TITLES), tr(STR_AUDIO_SEARCH_AUTHORS), tr(STR_AUDIO_POPULAR),
                                tr(STR_AUDIO_NEWEST),        tr(STR_AUDIO_GENRES),         tr(STR_LANGUAGE)};
        row.title = titles[index];
        if (index == LANGUAGE) row.value = region_;
      }
      if (row.value.empty()) row.trailing = UIIcon::NextTertiary;
      return;
    case List::Topics:
      row.title = podcasts() ? categoryName(index) : librivox::genreShown(librivox::topGenre(index));
      return;
    case List::Subtopics:
      row.title = librivox::genreShown(librivox::familyMember(level.topic, index));
      return;
    case List::Regions: {
      row.title = podcasts() ? dir::country(index).name : librivox::language(index);
      const bool chosen = region_ == (podcasts() ? dir::country(index).code : librivox::language(index));
      row.icon = chosen ? UIIcon::RadioChecked : UIIcon::RadioUnchecked;
      return;
    }
    case List::Results:
      break;
  }
  if (podcasts()) {
    const dir::Found& show = shows_.at(index);
    row.title = show.name;
    row.subtitle = show.author;
    const auto& lib = audio::podcast::Library::get();
    for (int i = 0; i < lib.feedCount(); ++i) {
      if ((show.feedUrl[0] && dir::sameFeed(lib.feedUrl(i), show.feedUrl)) ||
          dir::sameName(lib.feedName(i), show.name)) {
        row.trailing = UIIcon::Done;
      }
    }
    return;
  }
  if (index >= books_.count()) {
    row.title = tr(STR_AUDIO_MORE);
    return;
  }
  const librivox::Entry& book = books_.at(index);
  row.title = book.title;
  row.subtitle = book.author;
  if (book.seconds) {
    char length[48];
    audioui::length(book.seconds * 1000u, length, sizeof(length));
    if (!row.subtitle.empty()) row.subtitle += " \xC2\xB7 ";
    row.subtitle += length;
  }
}

void AudioFindActivity::push(const List list, const int topic, std::string title) {
  app.clearTapFlash();
  {
    RenderLock lock(*this);
    levels_.back().nav = nav;
    levels_.push_back({list, topic, std::move(title), freeink::ui::ListNav{}});
    nav = freeink::ui::ListNav{};
    if (list == List::Results) {
      shows_.clear();
      books_.clear();
      failed_ = false;
    }
  }
  if (list == List::Regions) {
    // The list opens on the one chosen.
    for (int i = 0; i < listCount(); ++i) {
      if (region_ == (podcasts() ? dir::country(i).code : librivox::language(i))) moveSelectionTo(i);
    }
  }
  requestUpdate();
}

void AudioFindActivity::onBackButton() {
  if (levels_.size() == 1) {
    finish();
    return;
  }
  {
    RenderLock lock(*this);
    levels_.pop_back();
    nav = levels_.back().nav;
  }
  requestUpdate();
}

// Without what was found: it is not on the card, and asking again takes a connection.
void AudioFindActivity::saveState(const JsonObject state) const {
  state["what"] = static_cast<int>(what_);
  state["text"] = text_;
  const JsonArray lists = state["lists"].to<JsonArray>();
  for (size_t i = 0; i < levels_.size() && levels_[i].list != List::Results; ++i) {
    const JsonObject level = lists.add<JsonObject>();
    level["list"] = static_cast<int>(levels_[i].list);
    level["topic"] = levels_[i].topic;
    level["title"] = levels_[i].title;
    saveNav(i + 1 == levels_.size() ? nav : levels_[i].nav, level["nav"].to<JsonArray>());
  }
}

bool AudioFindActivity::restoreState(const JsonObjectConst state) {
  if ((state["what"] | -1) != static_cast<int>(what_)) return false;
  RenderLock lock(*this);
  text_ = state["text"] | "";
  const JsonArrayConst lists = state["lists"];
  for (size_t i = 0; i < lists.size(); ++i) {
    const JsonObjectConst level = lists[i];
    if (i > 0) {
      levels_.push_back({static_cast<List>(level["list"] | 0), level["topic"] | 0, level["title"] | "", {}});
    }
    restoreNav(levels_.back().nav, level["nav"]);
  }
  nav = levels_.back().nav;
  return true;
}

void AudioFindActivity::typeText(const bool author) {
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_SEARCH), text_);
  if (!keyboard) return;
  startActivityForResult(std::move(keyboard), [this, author](const ActivityResult& result) {
    if (result.isCancelled) return;
    const std::string typed = std::get<KeyboardResult>(result.data).text;
    if (typed.find_first_not_of(' ') == std::string::npos) return;
    text_ = typed;
    category_ = -1;
    kind_ = author ? librivox::Kind::Author : librivox::Kind::Title;
    push(List::Results, 0, text_);
    ask(Ask::Results);
  });
}

void AudioFindActivity::activateIndex(const int index) {
  if (next_ != Ask::None) return;
  nav.selected = index;
  app.clearTapFlash();
  const Level level = levels_.back();
  switch (level.list) {
    case List::Menu:
      if (podcasts()) {
        if (index == SEARCH) {
          typeText(false);
        } else if (index == TOP) {
          text_.clear();
          category_ = -1;
          push(List::Results, 0, tr(STR_PODCAST_TOP_SHOWS));
          ask(Ask::Results);
        } else if (index == CATEGORIES) {
          push(List::Topics, 0, tr(STR_PODCAST_CATEGORIES));
        } else {
          push(List::Regions, 0, tr(STR_PODCAST_COUNTRY));
        }
      } else if (index == TITLE || index == AUTHOR) {
        typeText(index == AUTHOR);
      } else if (index == GENRES) {
        push(List::Topics, 0, tr(STR_AUDIO_GENRES));
      } else if (index == LANGUAGE) {
        push(List::Regions, 0, tr(STR_LANGUAGE));
      } else {
        kind_ = index == POPULAR ? librivox::Kind::Popular : librivox::Kind::Latest;
        push(List::Results, 0, index == POPULAR ? tr(STR_AUDIO_POPULAR) : tr(STR_AUDIO_NEWEST));
        ask(Ask::Results);
      }
      break;
    case List::Topics:
      if (podcasts()) {
        text_.clear();
        category_ = index;
        push(List::Results, 0, categoryName(index));
        ask(Ask::Results);
        break;
      }
      if (librivox::familyCount(librivox::topGenre(index)) > 1) {
        const int top = librivox::topGenre(index);
        push(List::Subtopics, top, librivox::genreShown(top));
        break;
      }
      genre_ = librivox::topGenre(index);
      kind_ = librivox::Kind::Genre;
      push(List::Results, 0, librivox::genreShown(genre_));
      ask(Ask::Results);
      break;
    case List::Subtopics:
      genre_ = librivox::familyMember(level.topic, index);
      kind_ = librivox::Kind::Genre;
      push(List::Results, 0, librivox::genreShown(genre_));
      ask(Ask::Results);
      break;
    case List::Regions:
      region_ = podcasts() ? dir::country(index).code : librivox::language(index);
      saveRegion();
      onBackButton();
      break;
    case List::Results:
      picked_ = index;
      if (podcasts()) {
        // The charts give no feed address: it is looked up first.
        if (shows_.at(index).feedUrl[0]) {
          showPodcast(index);
        } else {
          ask(Ask::Show);
        }
      } else {
        ask(index >= books_.count() ? Ask::More : Ask::Book);
      }
      break;
  }
}

void AudioFindActivity::say(const char* text) {
  statusline::set(text, statusline::Tone::Note, statusline::NOTE_MS);
  requestUpdate();
}

void AudioFindActivity::ask(const Ask what) {
  next_ = what;
  if (!audionet::connected()) {
    auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
    if (!wifi) {
      next_ = Ask::None;
      return;
    }
    startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
      if (result.isCancelled || !audionet::connected()) {
        next_ = Ask::None;
        failed_ = true;
      }
      frameOut_ = false;
      requestUpdate();
    });
    return;
  }
  press_ = inputfeedback::hold();
  statusline::set(tr(STR_LOADING));
  statusOn_ = true;
  frameOut_ = false;
  requestUpdate();
}

void AudioFindActivity::work() {
  if (next_ == Ask::None || !frameOut_ || !audionet::connected()) return;
  const Ask what = next_;
  busy_ = true;
  cancel_ = false;
  run(what);
  busy_ = false;
  next_ = Ask::None;
  inputfeedback::complete(press_);
  endStatus();
  requestUpdate();
  if (cancel_ && (what == Ask::Results)) onBackButton();
}

// Before a sheet or a note goes up: the sheet keeps the frame under it, and a note would be cleared with the wait.
void AudioFindActivity::endStatus() {
  if (!statusOn_) return;
  statusline::clear();
  statusOn_ = false;
  requestUpdateAndWait();
}

bool AudioFindActivity::cancelled() {
  mappedInput.update(true);
  inputfeedback::pressTarget(renderer, mappedInput);
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) || mappedInput.wasHomeGesture()) cancel_ = true;
  return cancel_;
}

void AudioFindActivity::run(const Ask what) {
  bool ok = false;
  switch (what) {
    case Ask::Results:
      ok = podcasts() ? fetchPodcasts() : fetchBooks(false);
      if (!ok) failed_ = true;
      return;
    case Ask::More:
      ok = fetchBooks(true);
      break;
    case Ask::Show: {
      char url[256];
      std::string body;
      dir::FoundList one(1);
      ok = dir::apple().lookup(shows_.at(picked_).id, region_.c_str(), url, sizeof(url)) &&
           audionet::get(url, body, ANSWER_MAX, &cancelledTrampoline, this) && one.reserve() &&
           dir::apple().read(dir::Answer::Search, body.data(), body.size(), one) > 0 && one.at(0).feedUrl[0];
      if (ok) {
        {
          RenderLock lock(*this);
          memcpy(shows_.at(picked_).feedUrl, one.at(0).feedUrl, sizeof(shows_.at(picked_).feedUrl));
        }
        endStatus();
        showPodcast(picked_);
      }
      break;
    }
    case Ask::Book:
      ok = fetchBook();
      endStatus();
      if (ok) offerBook();
      break;
    default:
      return;
  }
  endStatus();
  if (!ok && !cancel_) say(tr(STR_AUDIO_NO_ANSWER));
}

bool AudioFindActivity::fetchPodcasts() {
  char url[512];
  const auto& apple = dir::apple();
  const bool built = !text_.empty()   ? apple.search(text_.c_str(), region_.c_str(), dir::kMaxFound, url, sizeof(url))
                     : category_ >= 0 ? apple.categoryTop(region_.c_str(), dir::category(category_).id, dir::kMaxFound,
                                                          url, sizeof(url))
                                      : apple.top(region_.c_str(), dir::kMaxFound, url, sizeof(url));
  const dir::Answer kind = !text_.empty()   ? dir::Answer::Search
                           : category_ >= 0 ? dir::Answer::Category
                                            : dir::Answer::Top;
  std::string body;
  if (!built || !audionet::get(url, body, ANSWER_MAX, &cancelledTrampoline, this)) return false;
  RenderLock lock(*this);
  if (!shows_.reserve()) return false;
  shows_.clear();
  return apple.read(kind, body.data(), body.size(), shows_) >= 0;
}

// The answer is read as it arrives; its reader needs 2 KB, taken outside the stack.
bool AudioFindActivity::fetchBooks(const bool more) {
  librivox::Ask a;
  a.kind = kind_;
  a.text = text_.c_str();
  a.genre = genre_ >= 0 ? librivox::genreName(genre_) : "";
  a.offset = more ? books_.nextOffset() : 0;
  a.language = region_.c_str();
  if (kind_ == librivox::Kind::Latest) {
    const time_t now = time(nullptr);
    constexpr int64_t FLOOR = 1764547200;  // 1 December 2025: a clock before it is not set
    a.since = librivox::latestSince(now > FLOOR ? now : 0, FLOOR);
  }
  char url[512];
  if (!librivox::listUrl(a, url, sizeof(url)) || !audionet::memoryOk()) return false;
  librivox::BookList page;
  std::unique_ptr<librivox::Reader> reader(
      kind_ == librivox::Kind::Popular ? new (std::nothrow) librivox::Reader(&page, librivox::Reader::Answer::Popular)
                                       : new (std::nothrow) librivox::Reader(&page, region_.c_str()));
  if (!reader) return false;
  HttpDownloader::FetchOptions options;
  int status = 0;
  options.statusOut = &status;
  const bool got = HttpDownloader::fetchUrl(
      url,
      [&](const uint8_t* data, const size_t length) {
        return !cancelled() && reader->feed(reinterpret_cast<const char*>(data), length);
      },
      options);
  if (cancel_) return false;
  // Nothing found is answered with a 404.
  if (!got && status == 404) return true;
  if (!reader->finish() && !reader->notFound() && page.count() == 0) return false;
  RenderLock lock(*this);
  for (int i = 0; i < page.count(); ++i) {
    if (librivox::Entry* e = books_.add()) *e = page.at(i);
  }
  if (kind_ == librivox::Kind::Popular) {
    books_.setMore(false, 0);
  } else {
    books_.pageRead(a.offset, reader->seen());
  }
  return true;
}

bool AudioFindActivity::fetchBook() {
  librivox::Entry& entry = books_.at(picked_);
  char url[512];
  const auto read = [&](librivox::Reader& reader) {
    return audionet::memoryOk() &&
           HttpDownloader::fetchUrl(url,
                                    [&](const uint8_t* data, const size_t length) {
                                      return !cancelled() && reader.feed(reinterpret_cast<const char*>(data), length);
                                    }) &&
           reader.finish();
  };
  if (entry.id == 0) {
    // Popular comes from archive.org: the book's number at LibriVox is looked up by its title.
    std::unique_ptr<librivox::Reader> lookup(new (std::nothrow) librivox::Reader(static_cast<const char*>(entry.item)));
    if (!lookup || !librivox::lookupUrl(entry.title, url, sizeof(url)) || !read(*lookup) || !lookup->foundId()) {
      return false;
    }
    entry.id = lookup->foundId();
  }
  book_ = std::make_shared<librivox::Book>();
  std::unique_ptr<librivox::Reader> reader(new (std::nothrow) librivox::Reader(book_.get()));
  return reader && librivox::bookUrl(entry.id, url, sizeof(url)) && read(*reader) && book_->downloadable();
}

void AudioFindActivity::offerBook() {
  char size[16];
  librivox::sizeText(book_->bytes(), size, sizeof(size));
  char length[48];
  audioui::length(book_->seconds * 1000u, length, sizeof(length));
  std::string text = std::string(book_->author) + " \xC2\xB7 " + length + " \xC2\xB7 " + size;
  if (book_->about[0]) text += ". " + shortened(book_->about);
  const char* options[] = {tr(STR_PODCAST_DOWNLOAD), tr(STR_CANCEL)};
  popup.showMessage(book_->title, text.c_str(), options, 2, -1, [this](const int choice) {
    if (choice != 0) return;
    auto transfer = makeUniqueNoThrow<AudioTransferActivity>(renderer, mappedInput, tr(STR_APP_AUDIOBOOKS),
                                                             audiojobs::downloadBook(book_));
    if (!transfer) return;
    startActivityForResult(std::move(transfer), [this](const ActivityResult& result) {
      if (result.isCancelled) {
        requestUpdate();
      } else {
        say(tr(STR_DOWNLOAD_COMPLETE));
      }
    });
  });
}

void AudioFindActivity::showPodcast(const int index) {
  const dir::Found& show = shows_.at(index);
  std::string text = show.author;
  if (show.genre[0]) text += (text.empty() ? "" : " \xC2\xB7 ") + std::string(show.genre);
  if (const char* about = shows_.about(index); about && about[0]) text += ". " + shortened(about);
  const char* options[] = {tr(STR_PODCAST_SUBSCRIBE), tr(STR_CANCEL)};
  popup.showMessage(show.name, text.c_str(), options, 2, -1, [this, index](const int choice) {
    if (choice == 0) subscribe(index);
  });
  requestUpdate();
}

void AudioFindActivity::subscribe(const int index) {
  const dir::Found& show = shows_.at(index);
  auto& lib = audio::podcast::Library::get();
  bool added = false;
  {
    RenderLock lock(*this);
    if (!lib.loaded()) lib.load();
    added = lib.addFeed(show.feedUrl, show.name);
  }
  if (!added) {
    say(tr(STR_PODCAST_SUBSCRIBED));  // it is there already
    return;
  }
  // Its episodes are fetched at once: the show opens with something in it.
  auto transfer = makeUniqueNoThrow<AudioTransferActivity>(renderer, mappedInput, tr(STR_APP_PODCASTS),
                                                           audiojobs::updateFeeds(show.feedUrl));
  if (!transfer) return;
  startActivityForResult(std::move(transfer), [this](const ActivityResult&) { say(tr(STR_PODCAST_SUBSCRIBED)); });
}

void AudioFindActivity::drawEmpty(const Rect& area) {
  if (next_ != Ask::None || busy_) return;
  using Icon = BaseTheme::EmptyIcon;
  if (failed_) {
    GUI.drawEmptyState(renderer, area, Icon::Cloud, tr(STR_AUDIO_NO_ANSWER), tr(STR_AUDIO_NO_ANSWER_BODY));
  } else {
    GUI.drawEmptyState(renderer, area, podcasts() ? Icon::Podcast : Icon::Book, tr(STR_AUDIO_NOTHING_FOUND),
                       tr(STR_AUDIO_NOTHING_FOUND_BODY));
  }
}

void AudioFindActivity::render(RenderLock&& lock) {
  AudioRowsActivity::render(std::move(lock));
  frameOut_ = true;
}

#endif  // CROSSFADE_AUDIO
