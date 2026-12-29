#pragma once

#include "components/SideSpans.h"

class GfxRenderer;
class MappedInputManager;

// What a finger does on a page that is read: a short line at each side of the screen, level with it. A drag to a side
// makes the line there longer, and longer again once the swipe is far enough to turn the page. A drag up or down
// stretches both lines from where the finger landed to where it is.
//
// The lines are in the margin of the page and in the darkest gray that a quick frame draws in few scans. A page whose
// picture reaches the side has none there.
namespace sidemark {
// Loop task, on every pass, before the screen on show handles the input. `page` is null on a screen without the lines.
void follow(const GfxRenderer& renderer, const MappedInputManager& input, const Turns* page);
// Holding the render lock: takes the lines off the framebuffer before a frame is drawn or the page is stored.
void restorePage(const GfxRenderer& renderer);
}  // namespace sidemark
