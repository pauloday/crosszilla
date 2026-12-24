#pragma once

#include "AudioControls.h"
#include "activities/Activity.h"
#include "audio/RecentAudio.h"
#include "components/OptionPopup.h"
#include "voice/NoteRecorder.h"

// The audio screen: record, the ways to what is on the card, and the controls of what plays. A tap on what plays, at
// the foot, opens the player with the rest.
class AudioHomeActivity final : public Activity {
 public:
  AudioHomeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("AudioHome", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  bool handleHomeGesture() override;
  navstrip::Place place() const override { return navstrip::Place::Audio; }

 private:
  enum Tile : int { MUSIC, BOOKS, PODCASTS, RECORDINGS, TILES };
  static constexpr int PLAYER = TILES;  // the foot, as a step

  void open(int what);
  void toggleRecording();
  void watchRecorder();
  bool handleTap();
  void readLast();
  void say(const char* text);
  void drawRecord(const Rect& cell);
  TitleFoot foot(const audio::NowPlaying& np) const;

  OptionPopup popup_;
  VolumeKeys keys_;
  VolumeDrag volumeDrag_;
  // What was heard last, while nothing is loaded.
  audio::recent::Item last_;
  voice::recorder::State recording_ = voice::recorder::State::Idle;
  uint32_t shownSeconds_ = 0;
  uint32_t version_ = 0;
  uint32_t drawnAt_ = 0;
  uint32_t drawAgainMs_ = 60000;

  struct Hits {
    Theme::LibraryHeaderLayout header;
    Rect record;
    Rect tile[TILES];
    AudioControls controls;
    Rect foot;
  };
  Hits hits_;
};
