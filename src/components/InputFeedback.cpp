#include "InputFeedback.h"

#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalMemory.h>
#include <Logging.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "components/theme/Theme.h"

namespace inputfeedback {
namespace {
FeedbackState state;
const GfxRenderer* shownRenderer = nullptr;
Rect shownRect{};
bool shownActing = false;  // with the right angles
bool shownKey = false;     // a key of the keyboard: without the dots

// Loop task: where the finger landed, and since when it is gone from the control it landed on.
int landedX = 0;
int landedY = 0;
bool gone = false;
unsigned long goneAt = 0;
constexpr unsigned long WIPE_AFTER_MS = 200;

// Design px. A black control has round corners, so the angles sit further in.
constexpr int INSET = 4;
constexpr int DARK_INSET = 8;
constexpr int LEAVE_MARGIN = 20;  // a finger rolls a little during a tap
constexpr int LEAVE_TRAVEL = 52;

// What the press covered. Under the render lock.
struct Saved {
  HalMemory::PsramBuffer pixels;
  size_t bytes = 0;
  Rect rect;
  uint32_t page = 0;  // GfxRenderer::inkResetCount() when it was painted
  GfxRenderer::Orientation orientation = GfxRenderer::Portrait;
  bool inverted = false;
} saved;

constexpr int MAX_TARGETS = 32;
struct Targets {
  Rect rect[MAX_TARGETS];
  Rect marked[MAX_TARGETS];  // where the corners go
  int count = 0;
  uint32_t page = 0;
} targets;

bool sameRect(const Rect& a, const Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

// Where the corners of the control at `rect` go.
Rect markedPart(const Rect& rect) {
  for (int i = 0; i < targets.count; ++i) {
    if (sameRect(targets.rect[i], rect)) return targets.marked[i];
  }
  return rect;
}

// Freed when it is put back: a press lasts a moment, and a wide control takes up to 100 KB. Without the memory the
// angles stay until the next full frame.
void savePage(const GfxRenderer& renderer, const Rect& rect) {
  const size_t bytes = renderer.getRegionByteSize(rect.x, rect.y, rect.width, rect.height);
  if (bytes == 0) return;
  saved.pixels = HalMemory::allocatePsram(bytes);
  if (!saved.pixels) {
    LOG_ERR("PRESS", "OOM: %u bytes", static_cast<unsigned>(bytes));
    return;
  }
  if (!renderer.copyRegionToBuffer(rect.x, rect.y, rect.width, rect.height, saved.pixels.get(), bytes)) {
    saved.pixels.reset();
    return;
  }
  saved.bytes = bytes;
  saved.rect = rect;
  saved.page = renderer.inkResetCount();
  saved.orientation = renderer.getOrientation();
  saved.inverted = display.isInverted();
}

void putBack(const GfxRenderer& renderer) {
  if (!saved.pixels) return;
  // Not over a page that was drawn since.
  if (saved.page == renderer.inkResetCount() && saved.orientation == renderer.getOrientation() &&
      saved.inverted == display.isInverted()) {
    const Rect& r = saved.rect;
    // Outside a gray frame the copy would drop the gray levels of the whole page.
    const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
    renderer.copyBufferToRegion(r.x, r.y, r.width, r.height, saved.pixels.get(), saved.bytes);
    if (ownGrayFrame) renderer.endGrayFrame();
  }
  saved.pixels.reset();
}

bool isDark(const GfxRenderer& renderer, const Rect& rect) {
  int dark = 0;
  for (const int x : {rect.x + rect.width / 8, rect.x + rect.width * 7 / 8}) {
    for (const int y : {rect.y + rect.height / 8, rect.y + rect.height * 7 / 8}) dark += renderer.grayAt(x, y) >= 12;
  }
  return dark >= 3;
}

// Under the render lock. Saves what the control looks like, then draws a dot inside each of its corners, and right angles
// around the dots once it is `acting`: black, or white on a black control.
void mark(const GfxRenderer& renderer, const Rect& control, const bool acting) {
  const Rect rect = markedPart(control);
  const auto clip = renderer.getClipRect();
  renderer.setClipRect(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight());
  savePage(renderer, rect);
  const bool dark = isDark(renderer, rect);
  const int inset = shownKey ? 0 : designToLogical(renderer, dark ? DARK_INSET : INSET);
  const int line = designToLogical(renderer, DOT_SMALL);
  const int left = rect.x + inset;
  const int top = rect.y + inset;
  const int right = rect.x + rect.width - inset;
  const int bottom = rect.y + rect.height - inset;
  const int dot = std::min({designToLogical(renderer, DOT_MEDIUM), (right - left) / 3, (bottom - top) / 3});
  if (dot > 0 && !shownKey) {
    // As far inside the angle as it can be with no white between them: its edge goes through the angle's inner corner.
    const int in = std::max(0, line - static_cast<int>(std::ceil(dot * 0.146f)));  // (1 - 1 / sqrt(2)) / 2
    for (const int y : {top + in, bottom - in - dot}) {
      for (const int x : {left + in, right - in - dot}) {
        renderer.fillRoundedRect(x, y, dot, dot, dot / 2, dark ? Color::White : Color::Black);
      }
    }
  }
  if (acting) themeCornerAngles(renderer, Rect(left, top, right - left, bottom - top), !dark);
  state.painted();
  renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);
}

// The finger is off the control, or went so far on it that its lift is no tap (InputManager::TOUCH_TAP_RELEASE_SLOP_PX).
bool leftControl(const GfxRenderer& renderer, const int x, const int y) {
  const int margin = designToLogical(renderer, LEAVE_MARGIN);
  const int travel = designToLogical(renderer, LEAVE_TRAVEL);
  return x < shownRect.x - margin || x >= shownRect.x + shownRect.width + margin || y < shownRect.y - margin ||
         y >= shownRect.y + shownRect.height + margin || std::abs(x - landedX) > travel || std::abs(y - landedY) > travel;
}

// Takes the dots of a press that the finger left off the panel. Most swipes ask for a frame of their own, which does it
// without a quick frame before it.
void wipeLeft(const GfxRenderer& renderer) {
  if (!gone) return;
  if (state.visible()) {
    if (millis() - goneAt < WIPE_AFTER_MS) return;
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) return;
    if (state.visible()) {
      const Rect rect = saved.rect;
      const bool restored = saved.pixels != nullptr;
      const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
      putBack(renderer);
      const bool shown = restored && renderer.displayPress(rect.x, rect.y, rect.width, rect.height);
      if (ownGrayFrame) renderer.endGrayFrame();
      state.drawn();
      if (!shown) activityManager.requestUpdate();
    }
  }
  gone = false;
}

Token showPress(const GfxRenderer& renderer, const Rect& rect, bool acting, const bool key) {
  if (rect.width <= 0 || rect.height <= 0) return 0;
  acting = acting || !state.touching();
  const Token current = state.current();
  const bool same = current != 0 && !state.held() && shownRenderer == &renderer && sameRect(shownRect, rect);
  if (same && state.visible() && (shownActing || !acting)) return current;
  gone = false;
  renderer.powerUpSoon();
  RenderLock lock;
  shownRenderer = &renderer;
  shownRect = rect;
  shownActing = acting;
  shownKey = key;
  const Token token = same ? current : state.begin();
  const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
  Rect changed = rect;
  if (saved.pixels) {  // a press that this one replaces
    const Rect& old = saved.rect;
    changed.x = std::min(rect.x, old.x);
    changed.y = std::min(rect.y, old.y);
    changed.width = std::max(rect.x + rect.width, old.x + old.width) - changed.x;
    changed.height = std::max(rect.y + rect.height, old.y + old.height) - changed.y;
  }
  putBack(renderer);
  mark(renderer, rect, acting);
  // The panel draws it while the action already runs. Where it cannot, no whole frame is drawn for the press alone. Dots
  // that are on the panel already still need the frame that takes them off.
  if (!renderer.displayPress(changed.x, changed.y, changed.width, changed.height) && !same) {
    putBack(renderer);
    state.drawn();
  }
  if (ownGrayFrame) renderer.endGrayFrame();
  return token;
}
}  // namespace

Token show(const GfxRenderer& renderer, const Rect& rect, const bool acting) {
  return showPress(renderer, rect, acting, /*key=*/false);
}

Token showKey(const GfxRenderer& renderer, const Rect& rect) {
  return showPress(renderer, rect, /*acting=*/true, /*key=*/true);
}

Token hold() { return state.hold(); }

void complete(const Token token) {
  if (state.complete(token)) activityManager.requestUpdate();
}

void cancel() {
  if (state.cancel()) activityManager.requestUpdate();
}

void settle() { state.finish(state.current()); }

void reset() { state.reset(); }

Pass::Pass(const bool touching) { state.beginPass(touching); }

Pass::~Pass() { end(); }

void Pass::end() {
  if (ended_) return;
  ended_ = true;
  if (state.endPass()) activityManager.requestUpdate();
}

bool working() { return state.working(); }

bool framesWait() { return state.framesWait(); }

void restorePage(const GfxRenderer& renderer) {
  state.drawn();
  putBack(renderer);
}

void redrawn(const GfxRenderer& renderer, const Rect& rect) {
  // Once in a frame: restorePage() has emptied `saved`.
  if (state.current() == 0 || saved.pixels || shownRenderer != &renderer || !sameRect(shownRect, rect)) return;
  mark(renderer, rect, shownActing);
}

void target(const GfxRenderer& renderer, const Rect& rect) { target(renderer, rect, rect); }

void target(const GfxRenderer& renderer, const Rect& rect, const Rect& marked) {
  if (rect.width <= 0 || rect.height <= 0) return;
  if (targets.page != renderer.inkResetCount()) clearTargets();
  targets.page = renderer.inkResetCount();
  int i = 0;
  while (i < targets.count && !sameRect(targets.rect[i], rect)) ++i;
  if (i < MAX_TARGETS) {
    targets.rect[i] = rect;
    targets.marked[i] = marked;
    targets.count = std::max(targets.count, i + 1);
  }
  redrawn(renderer, rect);
}

void clearTargets() { targets.count = 0; }

void coverTargets(const Rect& r) {
  int kept = 0;
  for (int i = 0; i < targets.count; ++i) {
    const Rect& t = targets.rect[i];
    if (t.x < r.x + r.width && t.x + t.width > r.x && t.y < r.y + r.height && t.y + t.height > r.y) continue;
    targets.rect[kept] = targets.rect[i];
    targets.marked[kept++] = targets.marked[i];
  }
  targets.count = kept;
}

void pressTarget(const GfxRenderer& renderer, const MappedInputManager& input) {
  static bool fingerDown = false;
  wipeLeft(renderer);
  int x = 0;
  int y = 0;
  if (!input.wasScreenTouchPressed(x, y)) {
    if (fingerDown && state.current() != 0 && !state.held() && input.lastScreenTouch(x, y) &&
        leftControl(renderer, x, y)) {
      input.cancelTap();
      state.drop();
      gone = true;
      goneAt = millis();
    }
    if (!fingerDown || input.isScreenTouchHeld(x, y)) return;
    fingerDown = false;
    if (state.held() || state.current() == 0) return;
    if (input.wasScreenTapped(x, y) && contains(shownRect, x, y)) {
      show(renderer, shownRect, /*acting=*/true);
      return;
    }
    // Lifted somewhere else: nothing was asked for. In a loop that blocks a pass, the press would stay on.
    cancel();
    return;
  }
  fingerDown = true;
  landedX = x;
  landedY = y;
  Rect hit;
  {
    // A frame in progress is about to change the screen: do not wait for it.
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock() || targets.page != renderer.inkResetCount()) return;
    for (int i = targets.count - 1; i >= 0; --i) {  // the one drawn last lies on top
      const Rect& r = targets.rect[i];
      if (!contains(r, x, y)) continue;
      hit = r;
      break;
    }
  }
  show(renderer, hit);
}
}  // namespace inputfeedback
