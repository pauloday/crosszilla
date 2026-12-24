#pragma once

#include <HalMemory.h>

#include "activities/Activity.h"
#include "components/QuickSettings.h"
#include "components/theme/Theme.h"
#include "util/ButtonNavigator.h"

// The icon strip and the quick settings over the screen below, opened by a
// swipe down from the top edge or a button bound to "Control center".
class FrontlightPanelActivity final : public Activity {
  ButtonNavigator buttonNavigator;
  QuickSettings quick_{renderer};
  Theme::LibraryHeaderLayout stripHits_;
  bool looped_ = false;
  // The screen below where the panel can grow to, for when it shrinks again. Render task.
  Rect below_;
  HalMemory::PsramBuffer belowPixels_;

 public:
  explicit FrontlightPanelActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  bool handleHomeGesture() override;
};
