#include "DragLine.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalMemory.h>
#include <Logging.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdlib>

#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "components/MaskIcon.h"
#include "components/theme/Shade.h"
#include "components/theme/Theme.h"

namespace dragline {
namespace {
// Design px (see designToLogical).
constexpr int DOT = 5;
constexpr int DOT_STEP = 10;  // from the middle of a dot to the next
constexpr int ARROW_LENGTH = 18;
constexpr int ARROW_HALF_WIDTH = 7;
constexpr int LEAST = 12;  // a finger that moves less is a tap

// The darker of the two grays that a quick frame can draw (see Shade.h).
constexpr int GRAY = Shade::INK - Shade::INTERACTION_PRESS;

// A little more than the panel needs for a quick frame. One that comes sooner waits for the last, and the loop with it:
// the light would lag behind the finger.
constexpr uint32_t FRAME_MS = 230;
// The frame of the lift takes the line off. Without one by then, the slider has asked for none.
constexpr uint32_t UNANSWERED_MS = 1000;

constexpr int STEP = 3;  // logical px that the finger moves before the line follows

struct Point {
  int x = 0;
  int y = 0;
};

// Loop task.
enum class Phase : uint8_t { None, Following, Lifted };
Phase phase = Phase::None;
Point start;
Point finger;
Point drawnTo;
uint32_t visit = 0;
uint32_t shownAt = 0;
bool refused = false;  // the panel cannot draw it alone

// What the line covered, in panel pixels as the screen is held. Under the render lock.
struct Saved {
  HalMemory::PsramBuffer pixels;
  size_t bytes = 0;
  Rect rect;
  uint32_t page = 0;  // GfxRenderer::inkResetCount() when it was drawn
  GfxRenderer::Orientation orientation = GfxRenderer::Portrait;
  bool inverted = false;
} saved;
std::atomic<bool> painted{false};

// In a gray frame and in panel pixels.
void putBack(const GfxRenderer& renderer) {
  painted.store(false, std::memory_order_release);
  if (!saved.pixels) return;
  // Not over a page that was drawn since.
  if (saved.page == renderer.inkResetCount() && saved.orientation == renderer.getOrientation() &&
      saved.inverted == display.isInverted()) {
    const Rect& r = saved.rect;
    renderer.copyBufferToRegion(r.x, r.y, r.width, r.height, saved.pixels.get(), saved.bytes);
  }
  saved.pixels.reset();
}

bool save(const GfxRenderer& renderer, const Rect& rect) {
  saved.bytes = renderer.getRegionByteSize(rect.x, rect.y, rect.width, rect.height);
  if (saved.bytes == 0) return false;
  saved.pixels = HalMemory::allocatePsram(saved.bytes);
  if (!saved.pixels) {
    LOG_ERR("DRAG", "OOM: %u bytes", static_cast<unsigned>(saved.bytes));
    return false;
  }
  if (!renderer.copyRegionToBuffer(rect.x, rect.y, rect.width, rect.height, saved.pixels.get(), saved.bytes)) {
    saved.pixels.reset();
    return false;
  }
  saved.rect = rect;
  saved.page = renderer.inkResetCount();
  saved.orientation = renderer.getOrientation();
  saved.inverted = display.isInverted();
  return true;
}

// Draws in panel pixels, which keeps the dots even at every angle.
class Pen {
 public:
  Pen(const GfxRenderer& renderer, const Point& from, const Point& to)
      : renderer_(renderer),
        design_(designToLogical(renderer, 100) * renderer.uiScale() / 100),
        x1_(from.x * renderer.uiScale()),
        y1_(from.y * renderer.uiScale()),
        x2_(to.x * renderer.uiScale()),
        y2_(to.y * renderer.uiScale()),
        physical_(renderer),
        clip_(renderer.getClipRect()) {
    renderer.setClipRect(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight());
  }
  ~Pen() { renderer_.setClipRect(clip_[0], clip_[1], clip_[2], clip_[3]); }
  Pen(const Pen&) = delete;
  Pen& operator=(const Pen&) = delete;

  Rect bounds() const {
    const int reach = static_cast<int>(std::ceil(ARROW_HALF_WIDTH * design_)) + 1;
    const int left = std::max(0, round(std::min(x1_, x2_)) - reach);
    const int top = std::max(0, round(std::min(y1_, y2_)) - reach);
    const int right = std::min(renderer_.getScreenWidth(), round(std::max(x1_, x2_)) + reach + 1);
    const int bottom = std::min(renderer_.getScreenHeight(), round(std::max(y1_, y2_)) + reach + 1);
    return Rect(left, top, right - left, bottom - top);
  }

  // The dots count from the start, so they stay where they are while the line grows.
  void line(const bool head) const {
    const float length = std::hypot(x2_ - x1_, y2_ - y1_);
    if (length <= 0) return;
    const float ux = (x2_ - x1_) / length;
    const float uy = (y2_ - y1_) / length;
    const float arrow = head ? std::min(ARROW_LENGTH * design_, length) : 0;
    const float end = head ? length - arrow - DOT * design_ / 2 : length;
    for (float at = 0; at <= end; at += DOT_STEP * design_) dot(x1_ + ux * at, y1_ + uy * at);
    if (!head) return;
    const float side = arrow * ARROW_HALF_WIDTH / ARROW_LENGTH;
    const float backX = x2_ - ux * arrow;
    const float backY = y2_ - uy * arrow;
    triangle({x2_, backX - uy * side, backX + uy * side}, {y2_, backY + ux * side, backY - ux * side});
  }

 private:
  static int round(const float v) { return static_cast<int>(std::lround(v)); }

  void row(const int x, const int y, const int width) const {
    renderer_.fillRect(x, y, width, 1, true);
    renderer_.tintGray(x, y, width, 1, GRAY);
  }

  void dot(const float x, const float y) const {
    const float r = DOT * design_ / 2;
    const int reach = static_cast<int>(r);
    for (int dy = -reach; dy <= reach; ++dy) {
      const int half = static_cast<int>(std::sqrt(r * r - dy * dy));
      row(round(x) - half, round(y) + dy, 2 * half + 1);
    }
  }

  void triangle(const std::array<float, 3>& xs, const std::array<float, 3>& ys) const {
    const auto [top, bottom] = std::minmax_element(ys.begin(), ys.end());
    for (int y = static_cast<int>(std::ceil(*top)); y <= *bottom; ++y) {
      float left = INFINITY;
      float right = -INFINITY;
      for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        if ((y < ys[i]) == (y < ys[j])) continue;
        const float x = xs[i] + (y - ys[i]) * (xs[j] - xs[i]) / (ys[j] - ys[i]);
        left = std::min(left, x);
        right = std::max(right, x);
      }
      if (left <= right) row(round(left), y, round(right) - round(left) + 1);
    }
  }

  const GfxRenderer& renderer_;
  // Read while logical sizes still apply, so before physical_.
  const float design_;  // panel pixels in a design px
  const float x1_;
  const float y1_;
  const float x2_;
  const float y2_;
  const GfxRenderer::PhysicalScope physical_;
  const std::array<int, 4> clip_;
};

bool dragged(const GfxRenderer& renderer) {
  const int least = designToLogical(renderer, LEAST);
  const int dx = finger.x - start.x;
  const int dy = finger.y - start.y;
  return dx * dx + dy * dy >= least * least;
}

// The line to the finger, in place of the one before it.
void draw(const GfxRenderer& renderer, const bool head) {
  // A frame in progress takes the line off anyway, and the next pass draws it again.
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;
  const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
  if (!renderer.isGrayFrame()) {
    refused = true;
    return;
  }
  {
    const Pen pen(renderer, start, finger);
    const Rect rect = pen.bounds();
    Rect changed = rect;
    if (saved.pixels) {
      const Rect& old = saved.rect;
      changed.x = std::min(rect.x, old.x);
      changed.y = std::min(rect.y, old.y);
      changed.width = std::max(rect.x + rect.width, old.x + old.width) - changed.x;
      changed.height = std::max(rect.y + rect.height, old.y + old.height) - changed.y;
    }
    putBack(renderer);
    if (save(renderer, rect)) {
      pen.line(head);
      painted.store(true, std::memory_order_release);
    }
    // Where the panel cannot draw it alone, no whole frame is drawn for it.
    if (!renderer.displayPress(changed.x, changed.y, changed.width, changed.height)) {
      putBack(renderer);
      refused = true;
    }
  }
  drawnTo = finger;
  shownAt = millis();
  if (ownGrayFrame) renderer.endGrayFrame();
}
}  // namespace

void begin(const GfxRenderer& renderer, const int x, const int y) {
  if (phase == Phase::Following) return;
  phase = Phase::Following;
  start = finger = {x, y};
  visit = activityManager.visit();
  refused = false;
  renderer.powerUpSoon();
}

void follow(const GfxRenderer& renderer, const MappedInputManager& input) {
  if (phase == Phase::None) return;
  if (visit != activityManager.visit()) {
    phase = Phase::None;
    return;
  }
  if (phase == Phase::Lifted) {
    if (painted.load(std::memory_order_acquire)) {
      if (millis() - shownAt < UNANSWERED_MS) return;
      activityManager.requestUpdate();
    }
    phase = Phase::None;
    return;
  }
  int x = 0;
  int y = 0;
  if (!input.isScreenTouchHeld(x, y)) {
    phase = Phase::Lifted;
    if (!refused && dragged(renderer)) draw(renderer, /*head=*/true);
    return;
  }
  finger = {x, y};
  if (refused || millis() - shownAt < FRAME_MS) return;
  if (painted.load(std::memory_order_acquire)) {
    if (std::abs(x - drawnTo.x) < STEP && std::abs(y - drawnTo.y) < STEP) return;
  } else if (!dragged(renderer)) {
    return;
  }
  draw(renderer, /*head=*/false);
}

bool shown() { return painted.load(std::memory_order_acquire); }

void restorePage(const GfxRenderer& renderer) {
  if (!saved.pixels) return;
  // Outside a gray frame the copy would drop the gray levels of the whole page.
  const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
  {
    const GfxRenderer::PhysicalScope physical(renderer);
    putBack(renderer);
  }
  if (ownGrayFrame) renderer.endGrayFrame();
}
}  // namespace dragline
