#pragma once

#include "activities/Activity.h"

// Picks the reader touch-zone layout (SETTINGS.tapTargets) from four previews.
class TapTargetsActivity final : public Activity {
 public:
  explicit TapTargetsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("TapTargets", renderer, mappedInput) {}

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  // Card with the focus ring; row-major index into the 2x2 grid.
  uint8_t focus = 0;

  void select(uint8_t index);
};
