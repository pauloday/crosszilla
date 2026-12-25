#pragma once

#include <FreeInkUIIcon.h>

#include "AudioArt.h"
#include "AudioControls.h"
#include "activities/UiListActivity.h"
#include "audio/RecentAudio.h"
#include "components/OptionPopup.h"
#include "voice/NoteRecorder.h"

// The audio screen: the picture of what plays, beside it record and the ways to what is on the card, then where it is,
// the controls, what was heard lately and the volume. What plays, or what play goes on with, is first in that list. A
// tap on it or on the picture opens the player with the rest; a tap on another row plays that.
class AudioHomeActivity final : public UiListActivity {
 public:
  AudioHomeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : UiListActivity("AudioHome", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&& lock) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  bool handleHomeGesture() override;
  navstrip::Place place() const override { return navstrip::Place::Audio; }

 protected:
  int listCount() const override { return rowCount_; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onRowAction(const freeink::ui::ActionEvent& event) override;
  bool handleCustomInput() override { return handleTap(); }
  bool handleButtons() override;
  void navigateButtons() override {}  // the page keys are the volume
  void drawChrome() override;
  void drawFooter() override;

 private:
  enum Tile : int { MUSIC, BOOKS, PODCASTS, RECORDINGS, TILES };
  static constexpr int PLAYER = TILES;  // what plays, as a step
  static constexpr int MAX_ROWS = audio::recent::kMaxItems + 1;

  struct Layout {
    Rect cover;
    Rect tile[TILES];
    Rect progress;  // its tap area
    int progressY;  // the middle of its line
    int controls;
    Rect list;
    int volume;
  };
  Layout layout() const;

  void open(int what);
  void seekTo(int x);
  void toggleRecording();
  void watchRecorder();
  bool handleTap();
  void readRows();  // under the render lock
  void say(const char* text);
  void drawCover(const Rect& box);
  void drawProgress(const Layout& at);
  void rowValue(int index, char* out, size_t cap) const;

  OptionPopup popup_;
  VolumeKeys keys_;
  VolumeDrag volumeDrag_;
  audioart::Maker covers_;

  // What was heard lately, the newest first. `live_`: the first one is what the player has open, which is drawn from
  // np_. A voice note is not among the recent ones, so then the first item is empty.
  audio::recent::Item rows_[MAX_ROWS];
  int rowCount_ = 0;
  bool live_ = false;
  audio::NowPlaying np_;  // as last drawn
  freeink::ui::ListItem items_[MAX_ROWS];
  char values_[MAX_ROWS][48] = {};

  voice::recorder::State recording_ = voice::recorder::State::Idle;
  uint32_t shownSeconds_ = 0;
  uint32_t version_ = 0;
  uint32_t drawnAt_ = 0;
  uint32_t drawAgainMs_ = 60000;

  // Render writes, loop reads, under RenderLock.
  struct Hits {
    Theme::LibraryHeaderLayout header;
    AudioControls controls;
    Rect track;  // of the progress; empty while there is none
  };
  Hits hits_;
};
