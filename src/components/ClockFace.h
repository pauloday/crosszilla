#pragma once

class GfxRenderer;

// The clock in place of the battery: the hands, and a border that is solid up to the battery's level like a cup. 12, 3,
// 6 and 9 are drops that point to the middle, the other hours lines on the border and dots above it. In the last hour of
// a timer a dot on the border marks the minute it ends.
namespace clockface {

constexpr int SIZE = 38;  // design px, as wide as the rings of the lights

struct Face {
  int hour = 0;
  int minute = 0;
  int percent = 100;   // of the battery
  bool charging = false;  // a bolt instead of the drop at 12
  int timerEnd = -1;   // the minute of the hour, -1 = no dot
};
void draw(const GfxRenderer& r, int centerX, int centerY, const Face& face);

}  // namespace clockface
