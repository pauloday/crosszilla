#pragma once

#include "AudioArt.h"
#include "AudioControls.h"
#include "activities/Activity.h"
#include "audio/AudioPlayer.h"
#include "components/OptionPopup.h"

// What plays: the picture, the choices that fit it (shuffle and repeat, or speed), the sleep timer, what comes next and
// the output, over the controls and the foot of the audio screen. A tap on the bar goes to that place.
// Up / Down change the volume, Confirm plays and pauses, Back goes back.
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
  enum class Choice : uint8_t { None, Shuffle, Repeat, Speed, Sleep, List, Output };
  static constexpr int CHOICES = 5;

  void choose(Choice choice);
  void seekTo(int x, const Rect& bar);
  void pickSpeed();
  void pickSleep();
  void openList();
  bool handleTouch();
  void drawChoices(const audio::NowPlaying& np, const Rect& band);

  OptionPopup popup_;
  audioart::Maker covers_;
  VolumeKeys keys_;
  VolumeDrag volumeDrag_;
  uint32_t version_ = 0;
  uint32_t drawnAt_ = 0;
  uint32_t drawAgainMs_ = 60000;

  struct Hits {
    AudioControls controls;
    Rect bar;
    Rect choice[CHOICES];
    Choice what[CHOICES] = {};
  };
  Hits hits_;
};

