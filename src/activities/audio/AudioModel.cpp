#include "AudioModel.h"

#include <Arduino.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>

#include "AudioUi.h"
#include "activities/RenderLock.h"
#include "audio/CoverArt.h"
#include "audio/MusicLibrary.h"
#include "audio/RecentAudio.h"

namespace audiomodel {

namespace {
audio::BookList bookList;
bool haveBooks = false;

int rankOf(const audio::BookEntry& b) { return b.finished ? 2 : b.started ? 0 : 1; }

void sortBooks(audio::BookList& list) {
  // scanBooks() returns them A to Z.
  std::stable_sort(list.begin(), list.end(), [](const audio::BookEntry& a, const audio::BookEntry& b) {
    const int ra = rankOf(a);
    const int rb = rankOf(b);
    if (ra != rb) return ra < rb;
    return ra == 0 && a.lastPlayed > b.lastPlayed;
  });
}
}  // namespace

const audio::BookList& books() { return bookList; }
bool booksRead() { return haveBooks; }

void readBooks(void (*progress)(int, int, void*), void* ctx) {
  audio::BookList fresh;
  if (!audio::scanBooks(fresh, progress, ctx)) fresh.clear();
  sortBooks(fresh);
  RenderLock lock;
  bookList.swap(fresh);
  haveBooks = true;
}

void refreshOpenBook() {
  const audio::Player& player = audio::Player::get();
  if (player.source() != audio::Source::Book || !player.book()) return;
  audio::NowPlaying np;
  player.snapshot(np);
  RenderLock lock;
  for (audio::BookEntry& b : bookList) {
    if (strcmp(b.path, np.bookPath) != 0) continue;
    b.positionMs = np.bookPositionMs;
    b.started = true;
    audio::BookState state;
    if (audio::loadBookState(b.path, state)) {
      b.finished = state.finished != 0;
      b.lastPlayed = state.lastPlayed;
    }
    break;
  }
  sortBooks(bookList);
}

void invalidate() { haveBooks = false; }

bool resumeLast() {
  audio::recent::Item item;
  return audio::recent::list(&item, 1) > 0 && audio::recent::resume(item);
}

namespace {
// The place in the queue, the chapter or the row of the podcast index; -1: none.
int placeBeside(const int direction) {
  auto& player = audio::Player::get();
  switch (player.source()) {
    case audio::Source::Music: {
      const int count = player.queueSize();
      const int at = player.queuePosition() + direction;
      if (at >= 0 && at < count) return at;
      if (at < 0 || count < 2) return -1;
      audio::NowPlaying np;
      player.snapshot(np);
      return np.repeat == audio::Repeat::Off ? -1 : 0;
    }
    case audio::Source::Book: {
      const int at = player.currentChapter() + direction;
      return player.book() && player.book()->onCard(at) ? at : -1;
    }
    case audio::Source::Podcast: {
      const audio::EpisodeToPlay* const episode = player.episode();
      auto& lib = audio::podcast::Library::get();
      if (!episode || (!lib.loaded() && !lib.load())) return -1;
      // The rows are the newest first.
      int show = 0;
      while (show < lib.showCount() && strcmp(lib.show(show).folder, episode->folder) != 0) ++show;
      if (show == lib.showCount()) return -1;
      int row = lib.findRow(static_cast<uint16_t>(show), episode->id);
      if (row < 0) return -1;
      for (row -= direction; row >= 0 && row < lib.rowCount(); row -= direction) {
        if (lib.row(row).show == show && lib.row(row).downloaded()) return row;
      }
      return -1;
    }
    default:
      return -1;
  }
}
}  // namespace

void readBeside(const int direction, Beside& out) {
  const int place = placeBeside(direction);
  if (place < 0) {
    out = Beside();
    return;
  }
  auto& player = audio::Player::get();
  char key[300];
  if (player.source() == audio::Source::Music) {
    const uint32_t id = player.queueTrack(place);
    snprintf(key, sizeof(key), "song %u", static_cast<unsigned>(id));
    if (out.key == key) return;
    out = Beside();
    audio::IndexTrack track;
    if (!audio::MusicLibrary::get().track(id, track)) return;
    out.title = track.title;
    if (out.title.empty()) {
      out.title = track.path;
      out.title.erase(0, out.title.rfind('/') + 1);
      out.title.erase(std::min(out.title.rfind('.'), out.title.size()));
    }
    out.by = track.artist[0] ? track.artist : track.albumArtist;
    out.under = track.album;
    if (track.coverType != audio::CoverType::None && track.coverLength > 0) {
      snprintf(out.cover.path, sizeof(out.cover.path), "%s", track.path);
      out.cover.offset = track.coverOffset;
      out.cover.length = track.coverLength;
      out.cover.type = track.coverType;
    } else {
      audio::cover::folderImage(track.path, out.cover);
    }
  } else if (player.source() == audio::Source::Book) {
    const audio::BookMeta& book = *player.book();
    snprintf(key, sizeof(key), "%d %s", place, book.path());
    if (out.key == key) return;
    out = Beside();
    const audio::BookChapter& chapter = book.chapter(place);
    char text[48];
    snprintf(text, sizeof(text), tr(STR_AUDIO_OF_FORMAT), place + 1, book.chapterCount());
    out.title = chapter.title[0] ? chapter.title : text;
    audioui::length(chapter.durationMs, text, sizeof(text));
    out.under = text;
    out.cover = book.cover();
  } else {
    auto& lib = audio::podcast::Library::get();
    const audio::podcast::Row& row = lib.row(place);
    snprintf(key, sizeof(key), "episode %u %u", static_cast<unsigned>(row.show), static_cast<unsigned>(row.id));
    if (out.key == key) return;
    out = Beside();
    out.title = row.title;
    char date[24] = {};
    audio::podcast::dateLabel(row.published, date, sizeof(date));
    out.under = date;
    lib.showCover(row.show, out.cover);
  }
  out.key = key;
}

bool playBeside(const int direction) {
  const int place = placeBeside(direction);
  if (place < 0) return false;
  auto& player = audio::Player::get();
  if (!player.active()) player.resume();  // stopped, for a recording: it needs its memory again
  switch (player.source()) {
    case audio::Source::Music:
      player.playInQueue(place);
      return true;
    case audio::Source::Book:
      player.playChapter(place);
      if (!player.playing()) player.resume();
      return true;
    default:
      return playEpisode(place);
  }
}

bool shuffleLibrary() {
  auto& lib = audio::MusicLibrary::get();
  if (!lib.open()) return false;
  audio::SongIds ids;
  const uint32_t count = lib.index().trackCount();
  if (count == 0) return false;
  ids.resize(count);
  for (uint32_t i = 0; i < count; ++i) ids[i] = i;
  audio::Player::get().playSongs(ids, static_cast<int>(millis() % count), true, true);
  return true;
}

bool playEpisode(const int row) {
  auto& lib = audio::podcast::Library::get();
  if (row < 0 || row >= lib.rowCount()) return false;
  const audio::podcast::Row& r = lib.row(row);
  audio::EpisodeToPlay e;
  if (!r.downloaded() || !lib.audioPath(row, e.path, sizeof(e.path))) return false;
  const audio::podcast::ShowEntry& show = lib.show(r.show);
  snprintf(e.title, sizeof(e.title), "%s", r.title);
  snprintf(e.show, sizeof(e.show), "%s", show.rec.title);
  snprintf(e.folder, sizeof(e.folder), "%s", show.folder);
  e.published = r.published;
  e.id = r.id;
  e.durationMs = r.durationS * 1000u;
  lib.showCover(r.show, e.cover);
  return audio::Player::get().playEpisode(e);
}

std::string episodeLine(const audio::podcast::Row& row) {
  char date[24] = {};
  audio::podcast::dateLabel(row.published, date, sizeof(date));
  char length[48] = {};
  if (row.positionMs > 0 && !row.played() && row.durationS * 1000u > row.positionMs) {
    audioui::timeLeft(row.durationS * 1000u - row.positionMs, length, sizeof(length));
  } else {
    audioui::length(row.durationS * 1000u, length, sizeof(length));
  }
  std::string line = date;
  if (length[0]) {
    if (!line.empty()) line += " \xC2\xB7 ";
    line += length;
  }
  return line;
}

}  // namespace audiomodel

