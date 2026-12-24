#pragma once

#include "activities/Activity.h"

// Settings > Display > Screen offset: four pairs of arrows move each edge of the
// screen area (the part the case does not cover) in or out, live. Done saves.
class ScreenOffsetActivity final : public Activity {
 public:
  explicit ScreenOffsetActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("ScreenOffset", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  uint32_t enterRevision = 0;
};
