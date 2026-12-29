#pragma once

#include <GfxRenderer.h>

#include <cstdint>

#include "audio/AudioPlayer.h"
#include "components/theme/Theme.h"
#include "util/KeyRepeat.h"

class MappedInputManager;

// The transport buttons and the volume, the same on the audio screen and the player.
class AudioControls {
 public:
  static int transportHeight(const GfxRenderer& r);
  static int volumeHeight(const GfxRenderer& r);
  // Render task: the buttons from `top` down, the volume from `volumeTop`. `ready`: play does something.
  void draw(const GfxRenderer& r, const audio::NowPlaying& np, int top, int volumeTop, bool ready);
  // Loop task, on a copy taken under the render lock. True when a control was there.
  bool tap(int x, int y) const;
  const Rect& volumeTrack() const { return track_; }

  static void togglePlay();
  static constexpr int VOLUME_STEP = 5;

 private:
  enum Button : int { PREVIOUS, JUMP_BACK, PLAY, JUMP_FORWARD, NEXT, BUTTONS };
  static void press(Button button);

  Rect button_[BUTTONS];
  Rect minus_, track_, plus_;
};

// The page keys change the volume. It is drawn once they have rested: a refresh for each step would lag behind the
// finger.
class VolumeKeys {
 public:
  // True: draw the volume now.
  bool update(const MappedInputManager& input);
  bool changing() const { return changedAt_ != 0; }

 private:
  KeyRepeat repeats_[2];
  uint32_t changedAt_ = 0;
};

// The volume follows a finger on the slider, which is drawn once, when the finger lifts. On a slider that runs down, the
// most is at the top.
class VolumeDrag {
 public:
  // Where themeSliderFill() and dragline have the knob.
  static int permille(const Rect& track, int volume);
  // True: this pass is the drag's. Draw the volume once held() is false.
  bool update(const GfxRenderer& r, const MappedInputManager& input, const Rect& track);
  bool held() const { return held_; }

 private:
  bool held_ = false;
};
