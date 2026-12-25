#pragma once

class GfxRenderer;

// The clock in place of the battery: a disc that is full to the battery's level like a cup, black on white and white on
// black, with the hands and, in the last hour of a timer, a wedge from now to the minute it ends. The part that is not
// full has a dotted border.
namespace clockface {

constexpr int SIZE = 38;  // design px, as wide as the rings of the lights

struct Face {
  int hour = 0;
  int minute = 0;
  int percent = 100;   // of the battery
  int timerLeft = 0;   // minutes, 0 = no wedge
};
void draw(const GfxRenderer& r, int centerX, int centerY, const Face& face);

}  // namespace clockface
