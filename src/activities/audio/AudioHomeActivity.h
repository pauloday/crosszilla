#pragma once

#include <string>

#include "AudioArt.h"
#include "AudioControls.h"
#include "AudioModel.h"
#include "activities/UiListActivity.h"
#include "audio/RecentAudio.h"
#include "components/OptionPopup.h"
#include "voice/NoteRecorder.h"

// The audio screen: the picture of what plays, or of what play goes on with, its name and where it is. Beside the
// picture are the volume and record. Below is one of two views: what comes next and what was before, or what else was
// heard lately, which a tap plays. The icons at the foot choose the view and lead to what is on the card. A tap on the
// picture opens the player with the rest.
class AudioHomeActivity final : public UiListActivity {
 public:
  AudioHomeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : UiListActivity("AudioHome", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&& lock) override;
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  bool handleHomeGesture() override;
  navstrip::Place place() const override { return navstrip::Place::Audio; }

 protected:
  // The first of rows_ is under the picture.
  int listCount() const override { return recent_ && rowCount_ > 1 ? rowCount_ - 1 : 0; }
  void buildScreen(UiScreen&) override {}  // drawChrome() draws it all
  void activateIndex(int index) override;
  bool handleCustomInput() override { return handleTap(); }
  bool handleButtons() override;
  void navigateButtons() override {}  // the page keys are the volume
  void drawChrome() override;

 private:
  enum Tile : int { MUSIC, BOOKS, PODCASTS, RECORDINGS, TILES };
  static constexpr int PLAYER = TILES;  // what plays, as a step
  static constexpr int MAX_ROWS = audio::recent::kMaxItems + 1;

  static constexpr int ROWS_SHOWN = 3;
  static constexpr int VIEWS = 2;  // the first icons of the foot
  static constexpr int BACK = 0;
  static constexpr int ON = 1;

  // The name of something that is heard: "title - by", and `under` below it.
  struct Names {
    std::string title;
    std::string by;
    std::string under;
  };

  void open(int what);
  void seekTo(int x);
  void toggleRecording();
  void watchRecorder();
  bool handleTap();
  void readRows();  // under the render lock
  void say(const char* text);
  void playBeside(int which);
  void play();
  Names names() const;
  void drawNames(const Names& names, const Rect& area, int titleFont, int titleY, int underY, bool right = false) const;
  void drawIcon(const MaskArt& art, const Rect& cell, int middleX, int size, bool active = true) const;
  void drawCover(const Rect& box);
  void drawVolume();
  void drawProgress();
  void drawTransport();
  void drawBeside();
  void drawRecent();
  void drawFoot();

  OptionPopup popup_;
  VolumeKeys keys_;
  VolumeDrag volumeDrag_;
  audioart::Maker covers_;

  // What was heard lately, the newest first. `live_`: the first one is what the player has open, which is drawn from
  // np_. A voice note is not among the recent ones, so then the first item is empty.
  audio::recent::Item rows_[MAX_ROWS];
  int rowCount_ = 0;
  bool live_ = false;
  bool recent_ = false;     // the view
  audio::NowPlaying np_;    // as last drawn
  audiomodel::Beside beside_[2];

  voice::recorder::State recording_ = voice::recorder::State::Idle;
  uint32_t shownSeconds_ = 0;
  uint32_t version_ = 0;
  uint32_t drawnAt_ = 0;
  uint32_t drawAgainMs_ = 60000;

  // Render writes, loop reads, under RenderLock.
  struct Hits {
    Theme::LibraryHeaderLayout header;
    Rect cover;
    Rect record;
    Rect minus, volume, plus;
    Rect progress;
    Rect track;  // of the progress, across; empty while there is none
    Rect play;
    Rect skip[2];    // in the view of the recent ones
    Rect beside[2];  // the rows of the other view
    Rect row[ROWS_SHOWN];
    int firstRow = 0;
    Rect foot[VIEWS + TILES];
  };
  Hits hits_;
};
