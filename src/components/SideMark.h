#pragma once

#include "components/SideSpans.h"

class GfxRenderer;
class MappedInputManager;

// What a finger does on a page that is read: a light gray dot at each side of the screen, level with where it landed. A
// drag to a side draws a line out of the dot at the other one, the edge of the page that turns, both ways along it. Dot
// and line get near-black once the lift would turn the page. A drag up or down draws a line from both dots
// to where the finger is.
//
// The lines are in the margin of the page. Of a dot only the half on the screen is there, behind the text. A page whose
// picture reaches the side has none.
namespace sidemark {
// What a finger did that was lifted in this pass on a page with these marks, however slow it was, in pixels. Loop task.
// Up or down (positive), 0 for anything else.
int liftedAlong();
// To the left or right (positive), far enough to turn the page.
int liftedAcross();
// Loop task, on every pass, before the screen on show handles the input. `page` is null on a screen without the lines.
void follow(const GfxRenderer& renderer, const MappedInputManager& input, const Turns* page);
// Holding the render lock: takes them off the framebuffer before a frame is drawn or the page is stored.
void restorePage(const GfxRenderer& renderer);
}  // namespace sidemark
