#pragma once

class GfxRenderer;
class MappedInputManager;

// What a drag of a slider shows, as the slider itself is drawn only when the finger lifts: a straight line of gray dots
// from where the drag began to the finger. On the lift it gets an arrowhead, until the frame with the new value. A tap
// shows neither.
//
// A slider calls begin() when a finger lands on its track, and asks for a frame when the finger lifts. ActivityManager
// does the rest.
namespace dragline {
// Loop task. Logical pixels.
void begin(const GfxRenderer& renderer, int x, int y);
// Loop task, on every pass, before the screen on show handles the input.
void follow(const GfxRenderer& renderer, const MappedInputManager& input);
// Loop task: the line is on the panel.
bool shown();
// Render task, holding the render lock: takes the line off the framebuffer before a frame is drawn.
void restorePage(const GfxRenderer& renderer);
}  // namespace dragline
