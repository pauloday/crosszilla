#pragma once

class GfxRenderer;
class MappedInputManager;

// The bar at the foot of every screen while a timer is up: what ended, how long ago, a slider for more time, and Stop,
// which becomes Start once more time is chosen. A touch on it ends the noise. The page above it goes on working.
//
// It lies over whatever the open screen draws: ActivityManager keeps it away from that screen's own frames, and the
// renderer asks for it before each frame goes to the panel (GfxRenderer::setOverlay()).
namespace timeralert {

void begin(GfxRenderer& renderer);

// Render task, under the render lock. Before a render: takes the bar off the framebuffer, and says whether the screen
// can have it, and how much of its foot (logical px) has to stay free for a keyboard.
void beforeRender(const GfxRenderer& renderer, bool allowed, int foot);
// After it: for a screen that shows its frames in another way.
void afterRender(const GfxRenderer& renderer);

// Before the screen sleeps: takes the bar off, until the next render allows it again.
void hide(const GfxRenderer& renderer);

// Loop task, on every pass: the bar comes and goes, its time goes on, the screen flashes.
void tick(const GfxRenderer& renderer);
// True while a touch is the bar's: the screen gets nothing of it.
bool handleTouch(const GfxRenderer& renderer, const MappedInputManager& input);

}  // namespace timeralert
