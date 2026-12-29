#pragma once

#include <cstdint>

#include "components/FeedbackState.h"

class GfxRenderer;
class MappedInputManager;
struct Rect;

// The mark of a control: a gray outline while the finger is on it, filled with the same gray from the lift until what
// the tap started is finished. A finger that leaves the control cancels the tap. FeedbackState.h has the rules, docs/ui-feedback.md the ways to use it.
namespace inputfeedback {
// Loop task. Paints the press at once; the same rect again keeps its token. The fill comes
// when the finger is up, or before that when the action starts under it (`acting`, a long press).
Token show(const GfxRenderer& renderer, const Rect& rect, bool acting = false);
// For a key of the keyboard whose action leaves the keys or turns them: only the right angles, at its edges, as the typed
// keys have them (Theme::drawKeyboard()).
Token showKey(const GfxRenderer& renderer, const Rect& rect);
// Keeps the current press until complete(), for work that goes on after this loop pass.
Token hold();
void complete(Token token);  // any task
void cancel();               // ends whatever is shown, held or not
void settle();               // ends a press that is not held, for a caller that draws the result itself
void reset();                // for a new screen: asks for no frame

// Around one pass of the activity loop.
class Pass {
 public:
  explicit Pass(bool touching);
  ~Pass();
  void end();  // before the pass asks for its frame
  Pass(const Pass&) = delete;
  Pass& operator=(const Pass&) = delete;

 private:
  bool ended_ = false;
};

// Render task, before it takes the render lock: gives the action of a tap a moment to finish, so that a short one takes
// one frame.
bool working();
// Render task, holding the render lock.
bool framesWait();
// Takes the press off the framebuffer before a frame is drawn.
void restorePage(const GfxRenderer& renderer);
// A frame has drawn the control at `rect`: puts the press back on it while its press lasts.
void redrawn(const GfxRenderer& renderer, const Rect& rect);

// Controls that are drawn without FreeInkUI and route their own taps. Each frame that draws one says where it is, after
// drawing it; the press is then shown for it by pressTarget().
void target(const GfxRenderer& renderer, const Rect& rect);
// The same with the corners marked around `marked`, a part of what can be touched.
void target(const GfxRenderer& renderer, const Rect& rect, const Rect& marked);
// An icon that has a ring when it is chosen, `icon` being its square: the press of the control it stands on goes on that
// circle, not on the whole control. Say it before target().
void circle(const GfxRenderer& renderer, const Rect& icon);
void clearTargets();  // for an overlay: what lies under it cannot be pressed
void coverTargets(const Rect& rect);  // the same for an overlay on a part of the screen, before it adds its own
// Loop task. ActivityManager calls it on every pass, so only loops that block a pass need to.
void pressTarget(const GfxRenderer& renderer, const MappedInputManager& input);
}  // namespace inputfeedback
