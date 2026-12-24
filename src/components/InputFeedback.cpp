#include "InputFeedback.h"

#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalMemory.h>
#include <Logging.h>

#include <algorithm>

#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "components/theme/Shade.h"

namespace inputfeedback {
namespace {
FeedbackState state;
const GfxRenderer* shownRenderer = nullptr;
Rect shownRect{};
bool shownFull = false;     // all of it, not the outline
constexpr int OUTLINE = 3;  // design px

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
  int count = 0;
  uint32_t page = 0;
} targets;

bool sameRect(const Rect& a, const Rect& b) {
  return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

void fillTone(const GfxRenderer& renderer, const int x, const int y, const int width, const int height,
              const int level) {
  if (width <= 0 || height <= 0) return;
  if (renderer.isGrayFrame()) {
    renderer.fillRect(x, y, width, height, true);
    renderer.tintGray(x, y, width, height, level);
    return;
  }
  renderer.fillRectDither(x, y, width, height, level >= 8 ? Color::DarkGray : Color::LightGray);
}

// Freed when it is put back: a press lasts a moment, and a wide control takes up to 100 KB. Without the memory the
// gray stays until the next full frame.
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

// Under the render lock. Saves what the control looks like, then grays it, or with `full` false only its edge: the
// background turns to the press gray, and text and icon stay black, or white on a black control.
void tint(const GfxRenderer& renderer, const Rect& rect, const bool full) {
  const int line = std::min({designToLogical(renderer, OUTLINE), rect.width / 2, rect.height / 2});
  const Rect edges[] = {
      Rect(rect.x, rect.y, rect.width, line), Rect(rect.x, rect.y + rect.height - line, rect.width, line),
      Rect(rect.x, rect.y + line, line, rect.height - 2 * line),
      Rect(rect.x + rect.width - line, rect.y + line, line, rect.height - 2 * line)};
  const auto eachPart = [&](const auto& gray) {
    if (full) {
      gray(rect);
    } else {
      for (const Rect& edge : edges) {
        if (edge.width > 0 && edge.height > 0) gray(edge);
      }
    }
  };
  const auto clip = renderer.getClipRect();
  renderer.setClipRect(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight());
  savePage(renderer, rect);
  if (renderer.isGrayFrame()) {
    const bool dark = isDark(renderer, rect);
    uint8_t lut[16];
    for (int level = 0; level < 16; ++level) {
      // A black control takes the same gray counted from black, against which its white icon stands out.
      if (dark) {
        lut[level] = static_cast<uint8_t>(std::min(level, Shade::INK - Shade::INTERACTION_PRESS));
      } else {  // gray text would vanish into the press gray
        lut[level] =
            static_cast<uint8_t>(level >= Shade::SECONDARY ? Shade::INK : std::max(level, Shade::INTERACTION_PRESS));
      }
    }
    eachPart([&](const Rect& r) { renderer.remapGray(r.x, r.y, r.width, r.height, lut); });
  } else {
    eachPart([&](const Rect& r) {
      renderer.fillRectDither(r.x, r.y, r.width, r.height, Color::LightGray, GfxRenderer::DitherMode::PreserveInk);
    });
  }
  state.painted();
  renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);
}
}  // namespace

Token show(const GfxRenderer& renderer, const Rect& rect, const bool acting) {
  if (rect.width <= 0 || rect.height <= 0) return 0;
  const bool full = acting || !state.touching();
  const Token current = state.current();
  const bool same = current != 0 && !state.held() && shownRenderer == &renderer && sameRect(shownRect, rect);
  if (same && (shownFull || !full)) return current;
  renderer.powerUpSoon();
  RenderLock lock;
  shownRenderer = &renderer;
  shownRect = rect;
  shownFull = full;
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
  tint(renderer, rect, full);
  // The panel draws it while the action already runs. Where it cannot, no whole frame is drawn for the gray alone. An
  // outline that is on the panel already still needs the frame that takes it off.
  if (!renderer.displayPress(changed.x, changed.y, changed.width, changed.height) && !same) {
    putBack(renderer);
    state.drawn();
  }
  if (ownGrayFrame) renderer.endGrayFrame();
  return token;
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
  tint(renderer, rect, shownFull);
}

void target(const GfxRenderer& renderer, const Rect& rect) {
  if (rect.width <= 0 || rect.height <= 0) return;
  if (targets.page != renderer.inkResetCount()) clearTargets();
  targets.page = renderer.inkResetCount();
  redrawn(renderer, rect);
  for (int i = 0; i < targets.count; ++i) {
    if (sameRect(targets.rect[i], rect)) return;
  }
  if (targets.count < MAX_TARGETS) targets.rect[targets.count++] = rect;
}

void clearTargets() { targets.count = 0; }

void pressTarget(const GfxRenderer& renderer, const MappedInputManager& input) {
  static bool fingerDown = false;
  int x = 0;
  int y = 0;
  if (!input.wasScreenTouchPressed(x, y)) {
    if (!fingerDown || input.isScreenTouchHeld(x, y)) return;
    fingerDown = false;
    if (state.held() || state.current() == 0) return;
    if (input.wasScreenTapped(x, y) && contains(shownRect, x, y)) {
      show(renderer, shownRect, /*acting=*/true);
      return;
    }
    // Lifted somewhere else: nothing was asked for. In a loop that blocks a pass, the gray would stay on.
    cancel();
    return;
  }
  fingerDown = true;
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
