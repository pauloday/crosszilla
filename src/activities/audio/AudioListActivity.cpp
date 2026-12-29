#include "AudioListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstring>
#include <memory>

#include "AudioJobs.h"
#include "AudioModel.h"
#include "AudioTransferActivity.h"
#include "AudioUi.h"
#include "audio/CoverArt.h"
#include "MappedInputManager.h"
#include "audio/PodcastLibrary.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"

namespace {
// Latest shows this many: enough to scroll through, not a year of every show.
constexpr int LATEST_MAX = 100;
constexpr size_t DESCRIPTION_SHOWN = 600;

audio::podcast::Library& podcasts() { return audio::podcast::Library::get(); }

void note(const char* text) { statusline::set(text, statusline::Tone::Note, statusline::NOTE_MS); }
}  // namespace

void AudioListActivity::trackCover(const audio::IndexTrack& track, audio::CoverRef& out) {
  out = audio::CoverRef{};
  if (track.coverType == audio::CoverType::None) {
    audio::cover::folderImage(track.path, out);
    return;
  }
  snprintf(out.path, sizeof(out.path), "%s", track.path);
  out.offset = track.coverOffset;
  out.length = track.coverLength;
  out.type = track.coverType;
}

void AudioListActivity::albumCover(const audio::IndexAlbum& album, audio::CoverRef& out) {
  auto& idx = audio::MusicLibrary::get().index();
  audio::IndexTrack track{};
  const uint32_t id = album.coverTrack != audio::kIndexNone ? album.coverTrack : album.firstTrack;
  if (idx.getTrackById(id, track)) trackCover(track, out);
}

void AudioListActivity::onEnter() {
  if (kind_ == Kind::Chapters && !book_.load(path_.c_str())) LOG_ERR("AUDIO", "Cannot read the book's chapters");
  readIds();
  if (kind_ == Kind::Chapters) nav.selected = std::max(0, currentChapter());
  if (kind_ == Kind::Queue) nav.selected = audio::Player::get().queuePosition();
  const int start = nav.selected;
  AudioRowsActivity::onEnter();
  // The list opens on what plays.
  if (start > 0) moveSelectionTo(start);
}

void AudioListActivity::readIds() {
  audio::SongIds ids;
  auto& idx = audio::MusicLibrary::get().index();
  auto& lib = podcasts();
  switch (kind_) {
    case Kind::Artist: {
      audio::IndexArtist artist{};
      if (!idx.getArtist(id_, artist)) break;
      audio::SongIds albums(artist.albumCount);
      albums.resize(std::max(0, idx.artistAlbums(id_, albums.data(), static_cast<int>(albums.size()))));
      for (const uint32_t albumId : albums) {
        audio::IndexAlbum album{};
        if (!idx.getAlbum(albumId, album)) continue;
        const size_t first = ids.size();
        ids.resize(first + album.trackCount);
        const int got = idx.albumTracks(albumId, ids.data() + first, static_cast<int>(album.trackCount));
        ids.resize(first + static_cast<size_t>(std::max(0, got)));
      }
      break;
    }
    case Kind::Album: {
      audio::IndexAlbum album{};
      if (idx.getAlbum(id_, album)) {
        ids.resize(album.trackCount);
        ids.resize(std::max(0, idx.albumTracks(id_, ids.data(), static_cast<int>(ids.size()))));
      }
      break;
    }
    case Kind::Songs:
      ids.resize(idx.trackCount());
      for (uint32_t i = 0; i < ids.size(); ++i) ids[i] = idx.trackIdAt(i);
      break;
    case Kind::Playlist:
      audio::MusicLibrary::get().playlistTracks(static_cast<int>(id_), ids);
      break;
    case Kind::Queue: {
      const auto& player = audio::Player::get();
      ids.resize(static_cast<size_t>(player.queueSize()));
      for (size_t i = 0; i < ids.size(); ++i) ids[i] = player.queueTrack(static_cast<int>(i));
      break;
    }
    case Kind::Latest:
    case Kind::Downloads:
    case Kind::Show:
      for (int i = 0; i < lib.rowCount(); ++i) {
        const auto& r = lib.row(i);
        if (kind_ == Kind::Downloads && !r.downloaded()) continue;
        if (kind_ == Kind::Show && r.show != id_) continue;
        if (kind_ == Kind::Latest && ids.size() >= LATEST_MAX) break;
        ids.push_back(static_cast<uint32_t>(i));
      }
      break;
    default:
      break;
  }
  ListPager::Letters artists;
  if (kind_ == Kind::Artists) {
    for (uint32_t i = 0; i < idx.artistCount(); ++i) {
      audio::IndexArtist artist{};
      if (!idx.getArtist(i, artist)) continue;
      char key[sizeof(artist.name)];
      audio::sortKey(artist.name, key, sizeof(key));  // without "The"
      ListPager::addLetter(artists, static_cast<int>(i), key);
    }
  }
  RenderLock lock(*this);
  ids_.swap(ids);
  letters.swap(artists);
  forgetRowHeights();
}

// Reading all rows of a long list takes too long: they are on the card. An album or artist has few, some with a heading
// or a line more than the others.
UiListActivity::RowHeights AudioListActivity::rowHeights(const freeink::ui::ListProps&) const {
  return kind_ == Kind::Album || kind_ == Kind::Artist ? RowHeights::Kept : RowHeights::Same;
}

int AudioListActivity::listCount() const {
  switch (kind_) {
    case Kind::Artists:
      return static_cast<int>(audio::MusicLibrary::get().index().artistCount());
    case Kind::Playlists:
      return audio::MusicLibrary::get().playlistCount();
    case Kind::Chapters:
      return book_.chapterCount();
    default:
      return static_cast<int>(ids_.size());
  }
}

int AudioListActivity::currentChapter() const {
  const auto& player = audio::Player::get();
  if (player.source() == audio::Source::Book && player.book() && path_ == player.book()->path()) {
    return player.currentChapter();
  }
  audio::BookState state;
  if (!audio::loadBookState(path_.c_str(), state) || state.lastPlayed == 0 || book_.chapterCount() == 0) return -1;
  return book_.chapterAt(state.file, state.positionMs);
}

void AudioListActivity::fillRow(const int index, Row& row) {
  auto& music = audio::MusicLibrary::get();
  char text[48] = {};
  const auto& player = audio::Player::get();
  if (songs()) {
    audio::IndexTrack track{};
    const uint32_t id = ids_[static_cast<size_t>(index)];
    if (!music.track(id, track)) return;
    row.title = track.title;
    // An artist's or an album's songs name their artist only where it is not the album's.
    if (kind_ != Kind::Album && kind_ != Kind::Artist) {
      row.subtitle = track.artist[0] ? track.artist : tr(STR_MUSIC_UNKNOWN_ARTIST);
    } else if (track.albumArtist[0] && strcmp(track.artist, track.albumArtist) != 0) {
      row.subtitle = track.artist;
    }
    if (kind_ == Kind::Artist) {
      audio::IndexTrack before{};
      if (index == 0 || !music.track(ids_[static_cast<size_t>(index - 1)], before) ||
          before.albumIdx != track.albumIdx) {
        row.heading = track.album;
        if (track.year) row.heading += " \xC2\xB7 " + std::to_string(track.year);
      }
    }
    audioui::clockLabel(track.durationMs, text, sizeof(text));
    row.value = text;
    if (player.source() == audio::Source::Music && player.active() &&
        (kind_ == Kind::Queue ? player.queuePosition() == index : player.currentTrack() == id)) {
      row.trailing = UIIcon::Playing;
    }
    return;
  }
  if (episodes()) {
    auto& lib = podcasts();
    const int i = static_cast<int>(ids_[static_cast<size_t>(index)]);
    if (i >= lib.rowCount()) return;
    const auto& r = lib.row(i);
    row.title = r.title;
    row.subtitle = audiomodel::episodeLine(r);
    if (kind_ != Kind::Show) {
      row.picture = true;
      lib.showCover(r.show, row.cover);
    }
    const auto* open = player.active() ? player.episode() : nullptr;
    if (open && open->id == r.id && strcmp(open->folder, lib.show(r.show).folder) == 0) {
      row.trailing = UIIcon::Playing;
    } else if (r.played()) {
      row.trailing = UIIcon::Done;
    } else if (!r.downloaded()) {
      row.trailing = UIIcon::Download;
      if (r.partBytes > 0 && r.sizeBytes > r.partBytes) {
        snprintf(text, sizeof(text), "%d%%", static_cast<int>(static_cast<uint64_t>(r.partBytes) * 100 / r.sizeBytes));
        row.value = text;
      }
    }
    return;
  }
  switch (kind_) {
    case Kind::Artists: {
      audio::IndexArtist artist{};
      if (!music.index().getArtist(static_cast<uint32_t>(index), artist)) return;
      row.title = artist.name[0] ? artist.name : tr(STR_MUSIC_UNKNOWN_ARTIST);
      row.value = std::to_string(artist.trackCount);
      break;
    }
    case Kind::Playlists:
      row.title = music.playlistName(index);
      row.icon = UIIcon::Playlist;
      break;
    case Kind::Chapters: {
      const audio::BookChapter& c = book_.chapter(index);
      row.title = c.title;
      audioui::clockLabel(c.durationMs, text, sizeof(text));
      row.value = text;
      row.muted = !book_.onCard(index);
      if (index == currentChapter()) row.trailing = UIIcon::Playing;
      break;
    }
    default:
      break;
  }
}

void AudioListActivity::open(const Kind kind, const uint32_t id, const char* title) {
  auto list = makeUniqueNoThrow<AudioListActivity>(renderer, mappedInput, kind, id, title);
  if (!list) {
    LOG_ERR("AUDIO", "OOM: audio list");
    return;
  }
  startActivityForResult(std::move(list), [this](const ActivityResult&) { requestUpdate(); });
}

void AudioListActivity::playFrom(const int index) {
  auto& player = audio::Player::get();
  // The queue is listed in the order it plays: from here on in that same order.
  if (kind_ == Kind::Queue && index == player.queuePosition()) {
    finish();
    return;
  }
  player.playSongs(ids_, index, false);
  if (kind_ == Kind::Queue) {
    finish();
  } else {
    showPlaying();
  }
}

void AudioListActivity::activateIndex(const int index) {
  nav.selected = index;
  app.clearTapFlash();
  auto& music = audio::MusicLibrary::get();
  auto& player = audio::Player::get();
  if (songs()) {
    playFrom(index);
    return;
  }
  if (episodes()) {
    const int row = static_cast<int>(ids_[static_cast<size_t>(index)]);
    if (row >= podcasts().rowCount()) return;
    if (!podcasts().row(row).downloaded()) {
      download(row);
    } else if (audiomodel::playEpisode(row)) {
      showPlaying();
    } else {
      note(tr(STR_AUDIO_CANNOT_PLAY));
      requestUpdate();
    }
    return;
  }
  switch (kind_) {
    case Kind::Artists: {
      audio::IndexArtist artist{};
      if (music.index().getArtist(static_cast<uint32_t>(index), artist)) {
        open(Kind::Artist, static_cast<uint32_t>(index), artist.name[0] ? artist.name : tr(STR_MUSIC_UNKNOWN_ARTIST));
      }
      break;
    }
    case Kind::Playlists:
      open(Kind::Playlist, static_cast<uint32_t>(index), music.playlistName(index).c_str());
      break;
    case Kind::Chapters: {
      if (!book_.onCard(index)) {
        note(tr(STR_AUDIO_CHAPTER_NOT_ON_CARD));
        requestUpdate();
        return;
      }
      const bool open = player.active() && player.source() == audio::Source::Book && player.book() &&
                        path_ == player.book()->path();
      if (!open && !player.playBook(path_.c_str(), true)) return;
      player.playChapter(index);
      if (!player.playing()) player.resume();
      setResult(ActivityResult{});
      finish();
      break;
    }
    default:
      break;
  }
}

void AudioListActivity::onRowLongPress(const int index) {
  if (episodes()) {
    app.clearTapFlash();
    episodeSheet(static_cast<int>(ids_[static_cast<size_t>(index)]));
    return;
  }
  activateIndex(index);
}

void AudioListActivity::episodeSheet(const int row) {
  auto& lib = podcasts();
  if (row >= lib.rowCount()) return;
  const auto& r = lib.row(row);
  const bool have = r.downloaded();
  const bool played = r.played();
  const std::string title = r.title;
  const char* options[] = {have ? tr(STR_AUDIO_PLAY) : tr(STR_PODCAST_DOWNLOAD),
                           played ? tr(STR_PODCAST_MARK_UNPLAYED) : tr(STR_PODCAST_MARK_PLAYED),
                           tr(STR_PODCAST_ABOUT_EPISODE), tr(STR_PODCAST_DELETE_DOWNLOAD)};
  popup.show(title.c_str(), options, have ? 4 : 3, -1, [this, row, have, played, title](const int choice) {
    auto& lib = podcasts();
    if (row >= lib.rowCount()) return;
    switch (choice) {
      case 0:
        if (!have) {
          download(row);
        } else if (audiomodel::playEpisode(row)) {
          showPlaying();
        }
        break;
      case 1: {
        RenderLock lock(*this);
        lib.setPlayed(row, !played);
        break;
      }
      case 2: {
        std::string about(DESCRIPTION_SHOWN, '\0');
        const bool got = lib.readDescription(row, about.data(), about.size());
        about.resize(strlen(about.c_str()));
        const char* ok[] = {tr(STR_DONE)};
        popup.showMessage(title.c_str(), got && !about.empty() ? about.c_str() : tr(STR_PODCAST_NO_DESCRIPTION), ok, 1,
                          0, [](int) {});
        break;
      }
      case 3: {
        auto& player = audio::Player::get();
        const auto* open = player.episode();
        if (open && open->id == lib.row(row).id) player.stop();
        {
          RenderLock lock(*this);
          lib.deleteDownload(row);
        }
        if (kind_ == Kind::Downloads) readIds();
        break;
      }
      default:
        break;
    }
    requestUpdate();
  });
  requestUpdate();
}

void AudioListActivity::download(const int row) {
  auto& lib = podcasts();
  const auto& r = lib.row(row);
  auto transfer = makeUniqueNoThrow<AudioTransferActivity>(
      renderer, mappedInput, title_.c_str(), audiojobs::downloadEpisode(lib.show(r.show).folder, r.id, r.title));
  if (!transfer) {
    LOG_ERR("AUDIO", "OOM: download screen");
    return;
  }
  startActivityForResult(std::move(transfer), [this](const ActivityResult&) {
    readIds();
    requestUpdate();
  });
}

void AudioListActivity::drawEmpty(const Rect& area) {
  using Icon = Theme::EmptyIcon;
  if (episodes()) {
    GUI.drawEmptyState(renderer, area, Icon::Podcast, tr(STR_PODCAST_NO_EPISODES),
                       kind_ == Kind::Downloads ? tr(STR_PODCAST_NO_DOWNLOADS_BODY) : tr(STR_PODCAST_NO_EPISODES_BODY));
  } else if (kind_ == Kind::Playlists) {
    GUI.drawEmptyState(renderer, area, Icon::List, tr(STR_MUSIC_NO_PLAYLISTS), tr(STR_MUSIC_NO_PLAYLISTS_BODY));
  } else {
    GUI.drawEmptyState(renderer, area, Icon::Music, tr(STR_AUDIO_NOTHING_HERE), "");
  }
}

