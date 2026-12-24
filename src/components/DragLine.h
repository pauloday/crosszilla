#pragma once

class GfxRenderer;
class MappedInputManager;
struct Rect;

// What a drag of a slider shows, as the slider itself is drawn only when the finger lifts: its dotted line fills in
// from the knob to where the knob will be after the lift, and stays so until the frame with the new value. A tap shows
// nothing.
//
// A slider calls begin() when a finger lands on it and moveTo() while the finger is down, and asks for a frame when the
// finger lifts. ActivityManager does the rest.
namespace dragline {
// Loop task. `track` is the one of themeSlider(), and `permille` where it has the knob.
void begin(const GfxRenderer& renderer, const Rect& track, int permille);
// Loop task: where the knob will be if the finger lifts now.
void moveTo(int permille);
// Loop task, on every pass, before the screen on show handles the input.
void follow(const GfxRenderer& renderer, const MappedInputManager& input);
// Holding the render lock: themeSlider() has drawn the knob there. The line fills in from the knob on the glass, which a
// frame during the drag can move.
void knobDrawn(const GfxRenderer& renderer, const Rect& track, int permille);
// The line is filled in on the glass, and no frame has been drawn since.
bool shown();
// Render task, holding the render lock: takes the fill off the framebuffer before a frame is drawn.
void restorePage(const GfxRenderer& renderer);
}  // namespace dragline
