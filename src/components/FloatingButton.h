#pragma once

#include "components/InputFeedback.h"
#include "components/themes/BaseTheme.h"

class GfxRenderer;
class MappedInputManager;
struct MaskArt;

// The round-cornered button that floats over the lower right corner of a screen: the one thing to do there most, such
// as adding books. Only on touch screens with the icon strip.
class FloatingButton {
 public:
  // Render task, after everything under it. `area` is the part of the screen it floats over; without an icon it has the
  // square that stops a recording.
  void draw(const GfxRenderer& renderer, const Rect& area, const MaskArt* icon);
  // For a frame without it.
  void clear() { hit_ = Rect(); }
  // Loop task.
  bool tapped(const GfxRenderer& renderer, const MappedInputManager& input) const;

 private:
  Rect hit_;
};
