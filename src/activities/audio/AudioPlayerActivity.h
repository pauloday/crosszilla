#pragma once

#include "AudioArt.h"
#include "activities/Activity.h"
#include "audio/AudioConfig.h"
#include "audio/AudioPlayer.h"
#include "components/OptionPopup.h"
#include "util/KeyRepeat.h"

#if CROSSFADE_AUDIO

// What plays: the picture, titles, where it is, the transport buttons, the volume and, on the segmented control at the
// foot, the choices that fit it (shuffle and repeat, or speed), the sleep timer, what comes next and the output.
// Up / Down change the volume, Confirm plays and pauses, Back goes back to the list.
class AudioPlayerActivity final : public Activity {
 public:
  AudioPlayerActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("AudioPlayer", renderer, mappedInput) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool restoreState(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;

 private:
  enum Button : int { PREVIOUS, JUMP_BACK, PLAY, JUMP_FORWARD, NEXT, BUTTONS };
  enum class Choice : uint8_t { None, Shuffle, Repeat, Speed, Sleep, List, Output };
  static constexpr int CHOICES = 5;

  void press(Button button);
  void choose(Choice choice);
  void seekTo(int x, const Rect& bar);
  void pickSpeed();
  void pickSleep();
  void openList();
  bool handleTouch();
  void drawTransport(const audio::NowPlaying& np, int y);
  void drawChoices(const audio::NowPlaying& np, const Rect& band);
  uint32_t redrawEveryMs(const audio::NowPlaying& np) const;

  OptionPopup popup_;
  audioart::Maker covers_;
  KeyRepeat repeats_[2];
  uint32_t version_ = 0;
  uint32_t drawnAt_ = 0;
  uint32_t drawnPositionMs_ = 0;
  uint32_t volumeAt_ = 0;  // a key changed the volume: drawn once it rests

  struct Hits {
    Rect button[BUTTONS];
    Rect bar;
    Rect minus, track, plus;
    Rect choice[CHOICES];
    Choice what[CHOICES] = {};
  };
  Hits hits_;
};

#endif
