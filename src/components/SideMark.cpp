#include "SideMark.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>

#include <algorithm>
#include <cstdlib>

#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "components/MaskIcon.h"
#include "components/theme/Shade.h"
#include "components/theme/Theme.h"

namespace sidemark {
namespace {
// Design px.
constexpr int TAP = 18;
constexpr int DRAG = 45;
constexpr int TURN = 90;
constexpr int LEAST = 14;  // InputManager::TOUCH_TAP_SLOP_PX
constexpr int SWIPE = 45;  // InputManager::TOUCH_SWIPE_MIN_PX
constexpr int STEP = 20;   // the end of a line follows a moving finger in steps: each is a frame, which wears on the page
constexpr int SETTLED = 3;

constexpr uint32_t RESTS_MS = 150;  // a finger that stays this long gets the end of the line right next to it
// A little more than the panel needs. A frame that comes sooner waits for the last, and the loop with it.
constexpr uint32_t GROW_MS = 95;
constexpr uint32_t ERASE_MS = 200;
constexpr uint32_t WIPE_AFTER_MS = 200;  // most lifts ask for a frame of their own, which takes the lines off

// Loop task.
enum class Phase : uint8_t { None, Down, Lifted };
Phase phase = Phase::None;
Finger finger;
int seenY = 0;
uint32_t landedAt = 0;
uint32_t restsSince = 0;
uint32_t liftedAt = 0;
uint32_t frameAt = 0;
uint32_t frameMs = 0;  // that the last one takes
bool refused = false;  // the panel cannot draw them on this page

// Under the render lock.
bool painted = false;
Spans shown;
uint32_t page = 0;  // GfxRenderer::inkResetCount() when they were drawn
GfxRenderer::Orientation orientation = GfxRenderer::Portrait;

struct Edges {
  int left = 0;
  int right = 0;  // of the line there
  int width = 0;
  int top = 0;
  int bottom = 0;
};

Edges edgesOf(const GfxRenderer& r) {
  int top = 0, right = 0, bottom = 0, left = 0;
  r.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int width = designToLogical(r, DOT_SMALL);
  return {left, r.getScreenWidth() - right - width, width, top, r.getScreenHeight() - bottom};
}

bool onPage(const GfxRenderer& r) {
  return painted && page == r.inkResetCount() && orientation == r.getOrientation();
}

// Both in a gray frame. The lines are only ever drawn on paper.
void erase(const GfxRenderer& r, const Edges& at) {
  r.fillRect(at.left, shown.left.from, at.width, shown.left.to - shown.left.from, false);
  r.fillRect(at.right, shown.right.from, at.width, shown.right.to - shown.right.from, false);
}

bool isPaper(const GfxRenderer& r, const int x, const int width, const Span& span) {
  for (int y = span.from; y < span.to; ++y) {
    for (int i = 0; i < width; ++i) {
      if (r.grayAt(x + i, y) != 0) return false;
    }
  }
  return true;
}

// Shows `next` instead of what is there, or nothing. False when another screen holds the lock: again on the next pass.
bool draw(const GfxRenderer& r, const Spans* next) {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return false;
  const bool had = onPage(r);
  painted = false;
  if (!had && !next) return true;
  if (had && next && *next == shown) {
    painted = true;
    return true;
  }
  // A page without its gray levels at hand would lose them.
  if (!r.hasFrameBuffer() || !r.grayLevelsCurrent() || !r.beginGrayFrame()) {
    refused = true;
    return true;
  }
  const auto clip = r.getClipRect();
  r.setClipRect(0, 0, r.getScreenWidth(), r.getScreenHeight());
  const Edges at = edgesOf(r);
  const Spans before = had ? shown : *next;
  if (had) erase(r, at);
  if (next && isPaper(r, at.left, at.width, next->left) && isPaper(r, at.right, at.width, next->right)) {
    r.fillRect(at.left, next->left.from, at.width, next->left.to - next->left.from, true);
    r.fillRect(at.right, next->right.from, at.width, next->right.to - next->right.from, true);
    r.tintGray(at.left, next->left.from, at.width, next->left.to - next->left.from, Shade::STRONG);
    r.tintGray(at.right, next->right.from, at.width, next->right.to - next->right.from, Shade::STRONG);
    painted = true;
  } else if (next) {
    refused = true;
  }
  const Spans after = painted ? *next : before;
  const auto area = [&](const int x, const Span& a, const Span& b) {
    const int from = std::min(a.from, b.from);
    return Rect(x, from, at.width, std::max(a.to, b.to) - from);
  };
  const Rect left = area(at.left, before.left, after.left);
  const Rect right = area(at.right, before.right, after.right);
  if ((had || painted) && !r.displayPressPair(left.x, left.y, left.width, left.height, right.x,
                                                 right.y, right.width, right.height)) {
    if (painted) {
      shown = *next;
      erase(r, at);
      painted = false;
    }
    refused = true;
    if (had) activityManager.requestUpdate();  // the lines are still on the panel
  }
  if (painted) shown = *next;
  page = r.inkResetCount();
  orientation = r.getOrientation();
  r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
  r.endGrayFrame();
  frameMs = painted && !display.isInverted() && (!had || onlyGrows(before, after)) ? GROW_MS : ERASE_MS;
  frameAt = millis();
  return true;
}
}  // namespace

void follow(const GfxRenderer& renderer, const MappedInputManager& input, const Turns* const turns) {
  if (!turns) {
    phase = Phase::None;
    return;
  }
  const uint32_t now = millis();
  int x = 0;
  int y = 0;
  if (input.wasScreenTouchPressed(x, y)) {
    phase = Phase::Down;
    finger = Finger{x, y, 0, 0, 0};
    seenY = y;
    landedAt = restsSince = now;
    refused = false;
  }
  if (phase == Phase::None) return;

  const bool held = input.isScreenTouchHeld(x, y);
  if (phase == Phase::Lifted) {
    if (now - liftedAt < WIPE_AFTER_MS || now - frameAt < frameMs) return;
    if (draw(renderer, nullptr)) phase = Phase::None;
    return;
  }
  if (!held) {
    phase = Phase::Lifted;
    liftedAt = now;
    if (now != landedAt) return;  // else a tap that was over before this pass: it still gets its mark
  } else {
    finger.dx = x - finger.x;
    finger.dy = y - finger.y;
  }
  finger.heldMs = now - landedAt;
  if (refused || now - frameAt < frameMs) return;

  const auto D = [&](const int px) { return designToLogical(renderer, px); };
  if (std::abs(finger.y + finger.dy - seenY) >= D(SETTLED)) {
    seenY = finger.y + finger.dy;
    restsSince = now;
  }
  const Edges at = edgesOf(renderer);
  const Spans next = spansOf(finger, Sizes{D(TAP), D(DRAG), D(TURN), D(LEAST), D(SWIPE), at.top, at.bottom}, *turns);
  if (onPage(renderer)) {
    const int change = farthest(shown, next);
    const bool upOrDown = std::abs(finger.dy) > std::abs(finger.dx);
    if (upOrDown && change < (now - restsSince >= RESTS_MS ? D(SETTLED) : D(STEP))) return;
    if (change == 0) return;
  }
  draw(renderer, &next);
}

void restorePage(const GfxRenderer& renderer) {
  if (onPage(renderer) && renderer.hasFrameBuffer() && (renderer.isGrayFrame() || renderer.grayLevelsCurrent())) {
    // Outside a gray frame it would drop the gray levels of the whole page.
    const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
    const auto clip = renderer.getClipRect();
    renderer.setClipRect(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight());
    erase(renderer, edgesOf(renderer));
    renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);
    if (ownGrayFrame) renderer.endGrayFrame();
  }
  painted = false;
}
}  // namespace sidemark
