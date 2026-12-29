#pragma once

#include <string>

#include "AudioRowsActivity.h"
#include "audio/MusicLibrary.h"

// A list opened from the audio home or the player: an artist's or an album's songs, a book's chapters, a show's
// episodes. Header with a back arrow, rows, and what plays at the foot.
class AudioListActivity final : public AudioRowsActivity {
 public:
  enum class Kind : uint8_t {
    Artists,
    Artist,     // id: the artist; its songs under the names of the albums
    Album,      // id: the album; its songs
    Songs,      // every song, A to Z
    Playlists,
    Playlist,   // id: the playlist
    Queue,      // what plays after what
    Chapters,   // path: the book
    Latest,     // the newest episodes of every show
    Downloads,  // the episodes on the card
    Show        // id: the show; its episodes
  };

  AudioListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Kind kind, uint32_t id, std::string title,
                    std::string path = {})
      : AudioRowsActivity("AudioList", renderer, mappedInput),
        kind_(kind),
        id_(id),
        title_(std::move(title)),
        path_(std::move(path)) {}

  void onEnter() override;

  static void albumCover(const audio::IndexAlbum& album, audio::CoverRef& out);
  static void trackCover(const audio::IndexTrack& track, audio::CoverRef& out);

 protected:
  int listCount() const override;
  RowHeights rowHeights(const freeink::ui::ListProps&) const override;
  void fillRow(int index, Row& row) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  const char* headerTitle() const override { return title_.c_str(); }
  void drawEmpty(const Rect& area) override;

 private:
  bool songs() const {
    return kind_ == Kind::Artist || kind_ == Kind::Album || kind_ == Kind::Songs || kind_ == Kind::Playlist ||
           kind_ == Kind::Queue;
  }
  bool episodes() const { return kind_ == Kind::Latest || kind_ == Kind::Downloads || kind_ == Kind::Show; }
  void readIds();
  void open(Kind kind, uint32_t id, const char* title);
  void playFrom(int index);
  void download(int row);
  void episodeSheet(int row);
  int currentChapter() const;

  Kind kind_;
  uint32_t id_;
  std::string title_;
  std::string path_;
  audio::SongIds ids_;  // track ids, or rows of the podcast index
  audio::BookMeta book_;
};

