#include "AudioModel.h"

#include <Arduino.h>

#include <algorithm>
#include <cstring>
#include <utility>

#include "AudioUi.h"
#include "activities/RenderLock.h"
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

