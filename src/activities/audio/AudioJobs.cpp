#include "AudioJobs.h"

#if CROSSFADE_AUDIO

#include <Arduino.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <PsramAlloc.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <new>

#include "AudioModel.h"
#include "activities/RenderLock.h"
#include "audio/AudioLog.h"
#include "audio/AudioPlayer.h"
#include "audio/BookChapterList.h"
#include "audio/PodcastFeed.h"
#include "audio/PodcastLibrary.h"
#include "audio/PodcastUpdate.h"

namespace audiojobs {

namespace {

using Run = AudioTransferActivity::Run;
namespace podcast = audio::podcast;
namespace librivox = apps::audiobooks::librivox;

constexpr int SCRATCH = podcast::kKeepPerShow * 2;
constexpr size_t LIST_MAX = 512 * 1024;  // a book's chapter list

// Freed with the scope.
template <class T>
struct Block {
  explicit Block(const int count) : p(static_cast<T*>(psram::alloc(sizeof(T) * count))) {}
  ~Block() { std::free(p); }
  Block(const Block&) = delete;
  Block& operator=(const Block&) = delete;
  T* p;
};

struct FeedMemory {
  Block<podcast::Episode> slots{podcast::kKeepPerShow};
  Block<podcast::Episode> scratch{SCRATCH};
  Block<podcast::Known> known{SCRATCH};
  Block<podcast::FeedParser> parser{1};
  bool ok() const { return slots.p && scratch.p && known.p && parser.p; }
};

// Reads one feed and merges what is new into the show's files. False: nothing usable came.
bool readFeed(Run& run, FeedMemory& mem, const char* url) {
  auto& lib = podcast::Library::get();
  auto* parser = new (mem.parser.p) podcast::FeedParser(mem.slots.p, podcast::kKeepPerShow);
  const int known = lib.knownEpisodes(url, mem.known.p, SCRATCH, mem.scratch.p, SCRATCH);
  if (known > 0) parser->readNewOnly(mem.known.p, known);
  bool cut = false;
  bool broken = false;
  const bool whole = HttpDownloader::fetchUrl(url, [&](const uint8_t* data, const size_t length) {
    cut = run.cancelled();
    if (cut) return false;
    const bool more = parser->feed(reinterpret_cast<const char*>(data), length);
    broken = parser->error()[0] != '\0';
    return more;
  });
  const bool stopped = parser->stopped();
  const bool rss = (whole || stopped) && parser->finish();
  const auto end = cut ? podcast::update::ReadEnd::Cut
                       : podcast::update::readEnd(stopped ? 200 : HttpDownloader::lastStatus(), whole, stopped, broken, rss);
  auto after = podcast::update::after(end, parser->count());
  audio::log::line("podcasts: feed %s, %d items, %d kept", podcast::update::readEndName(end), parser->itemsSeen(),
                   parser->count());
  if (after.store) {
    RenderLock lock;
    after.ok = lib.storeFeed(url, parser->show(), mem.slots.p, parser->count(), mem.scratch.p, SCRATCH,
                             parser->descriptions()) >= 0;
  }
  parser->~FeedParser();
  return after.ok;
}

void fetchArtwork(Run& run) {
  auto& lib = podcast::Library::get();
  for (int s = 0; s < lib.showCount() && !run.cancelled(); ++s) {
    const auto& show = lib.show(s);
    if (show.rec.coverFile[0] || !show.rec.artwork[0]) continue;
    char path[200];
    lib.artworkPath(s, path, sizeof(path));
    if (run.save(show.rec.artwork, path, false) != HttpDownloader::OK) continue;
    RenderLock lock;
    const char* name = strrchr(path, '/');
    lib.setCoverFetched(s, name ? name + 1 : path);
  }
}

bool readWhole(const std::string& path, std::string& out) {
  HalFile f = Storage.open(path.c_str(), O_RDONLY);
  if (!f || f.fileSize() > LIST_MAX) return false;
  out.resize(static_cast<size_t>(f.fileSize()));
  const int got = out.empty() ? 0 : f.read(out.data(), out.size());
  return got == static_cast<int>(out.size()) && got > 0;
}

bool writeWhole(const std::string& path, const std::string& text) {
  HalFile f = Storage.open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC);
  if (!f) return false;
  const bool ok = f.write(reinterpret_cast<const uint8_t*>(text.data()), text.size()) == text.size();
  f.close();
  return ok;
}

std::string listPath(const std::string& folder) { return folder + "/" + audio::kBookChapterList; }

// The folder is this book's: the one an earlier download of it made.
bool holdsBook(const std::string& folder, const uint32_t id) {
  std::string text;
  audio::ListedBook listed;
  return readWhole(listPath(folder), text) && audio::parseChapterList(text.c_str(), listed) && listed.librivox == id;
}

std::string makeBookFolder(const librivox::Book& book) {
  for (int n = 1; n <= 20; ++n) {
    char name[librivox::kFolderBytes];
    librivox::folderName(book.author, book.title, book.id, n, name, sizeof(name));
    const std::string path = std::string(audio::kBooksDir) + "/" + name;
    if (!Storage.exists(path.c_str())) return Storage.mkdir(path.c_str()) ? path : std::string();
    if (holdsBook(path, book.id)) return path;
  }
  return {};
}

void fetchChapters(Run& run, const std::string& folder) {
  std::string text;
  audio::ListedBook book;
  if (!readWhole(listPath(folder), text) || !audio::parseChapterList(text.c_str(), book) || book.chapters.empty()) {
    run.end(tr(STR_DOWNLOAD_FAILED), tr(STR_AUDIO_CARD_ERROR));
    return;
  }
  text = std::string();
  run.say(tr(STR_DOWNLOADING), book.title.c_str());
  const std::string cover = folder + "/cover.jpg";
  if (!book.cover.empty() && !Storage.exists(cover.c_str())) run.save(book.cover, cover, false, 0, 0);

  const int total = static_cast<int>(book.chapters.size());
  uint64_t length = 0;
  for (const auto& c : book.chapters) length += c.lengthMs;
  uint64_t before = 0;
  for (int i = 0; i < total && !run.cancelled(); ++i) {
    const audio::ListedChapter& c = book.chapters[static_cast<size_t>(i)];
    const std::string path = folder + "/" + c.file;
    const int from = length ? static_cast<int>(before * 100 / length) : 0;
    before += c.lengthMs;
    if (Storage.exists(path.c_str())) continue;
    char url[512];
    if (c.url.empty()) continue;
    const char* address = librivox::directUrl(c.url.c_str(), url, sizeof(url)) ? url : c.url.c_str();
    const auto result = run.save(address, path, true, from, length ? static_cast<int>(before * 100 / length) : 0);
    audiomodel::invalidate();
    if (result == HttpDownloader::OK) {
      audio::Player::get().refreshBook(folder.c_str());  // the book may be the one that is open
      continue;
    }
    if (result != HttpDownloader::ABORTED) {
      char message[96];
      snprintf(message, sizeof(message), tr(STR_AUDIO_BOOK_PARTLY_FORMAT), i, total);
      run.end(tr(STR_DOWNLOAD_FAILED), message);
    }
    return;
  }
}

}  // namespace

Job updateFeeds(std::string only) {
  return [only](Run& run) {
    auto& lib = podcast::Library::get();
    {
      RenderLock lock;
      lib.load();
    }
    const int feeds = lib.feedCount();
    if (feeds == 0) {
      run.end(tr(STR_AUDIO_EMPTY_PODCASTS), tr(STR_AUDIO_EMPTY_PODCASTS_BODY));
      return;
    }
    podcast::FeedParser::setAllocator(&psram::alloc, &psram::grow, &std::free);
    FeedMemory mem;
    if (!mem.ok()) {
      run.end(tr(STR_PODCAST_UPDATE_FAILED), tr(STR_MEMORY_ERROR));
      return;
    }
    const int before = lib.rowCount();
    std::string failed;
    int failures = 0;
    for (int i = 0; i < feeds && !run.cancelled(); ++i) {
      const std::string url = lib.feedUrl(i);
      if (!only.empty() && url != only) continue;
      const int show = lib.showForFeed(url.c_str());
      const std::string name = show >= 0 ? lib.show(show).rec.title : lib.feedName(i);
      run.say(tr(STR_PODCAST_UPDATING), name.c_str());
      if (only.empty()) run.progress(i * 100 / feeds);
      if (readFeed(run, mem, url.c_str()) || run.cancelled()) continue;
      ++failures;
      if (failures <= 3 && !name.empty()) failed += (failed.empty() ? "" : ", ") + name;
    }
    {
      RenderLock lock;
      lib.load();
    }
    if (!run.cancelled()) fetchArtwork(run);
    if (run.cancelled()) return;
    if (failures > 0) {
      run.end(tr(STR_PODCAST_UPDATE_FAILED), failed);
      return;
    }
    char text[64];
    snprintf(text, sizeof(text), tr(STR_PODCAST_NEW_EPISODES_FORMAT), std::max(0, lib.rowCount() - before));
    if (only.empty()) run.end(tr(STR_PODCAST_UP_TO_DATE), text);
  };
}

Job downloadEpisode(std::string folder, const uint32_t id, std::string title) {
  return [folder = std::move(folder), id, title = std::move(title)](Run& run) {
    auto& lib = podcast::Library::get();
    run.say(tr(STR_DOWNLOADING), title.c_str());
    int row = -1;
    for (int s = 0; s < lib.showCount(); ++s) {
      if (folder == lib.show(s).folder) row = lib.findRow(static_cast<uint16_t>(s), id);
    }
    Block<podcast::Episode> episode(1);
    char path[256];
    if (row < 0 || !episode.p || !lib.readEpisode(row, *new (episode.p) podcast::Episode()) ||
        !lib.audioPath(row, path, sizeof(path))) {
      run.end(tr(STR_DOWNLOAD_FAILED), tr(STR_AUDIO_CARD_ERROR));
      return;
    }
    const auto result = run.save(episode.p->url, path, true);
    {
      RenderLock lock;
      lib.refreshDownload(row);
    }
    if (result != HttpDownloader::OK && result != HttpDownloader::ABORTED) {
      run.end(tr(STR_DOWNLOAD_FAILED), tr(STR_AUDIO_DOWNLOAD_KEPT));
    }
  };
}

Job downloadBook(std::shared_ptr<librivox::Book> book) {
  return [book](Run& run) {
    const std::string folder = makeBookFolder(*book);
    // The list goes first: the book is known whole, chapters still to come included, before any of it is on the card.
    if (folder.empty() || !writeWhole(listPath(folder), librivox::chapterList(*book))) {
      run.end(tr(STR_DOWNLOAD_FAILED), tr(STR_AUDIO_CARD_ERROR));
      return;
    }
    audiomodel::invalidate();
    fetchChapters(run, folder);
  };
}

Job downloadRest(std::string path) {
  return [path = std::move(path)](Run& run) { fetchChapters(run, path); };
}

}  // namespace audiojobs

#endif  // CROSSFADE_AUDIO
