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
constexpr int TURN = 90;
constexpr int LEAST = 14;  // InputManager::TOUCH_TAP_SLOP_PX
constexpr int SWIPE = 45;  // InputManager::TOUCH_SWIPE_MIN_PX
constexpr int STEP = 20;   // the end of a line follows a moving finger in steps: each is a frame, which wears on the page
constexpr int SETTLED = 3;

constexpr uint32_t DRAG_MS = 300;   // a shorter one below SWIPE is a tap that drifted
constexpr uint32_t RESTS_MS = 150;  // a finger that stays this long gets the end of the line right next to it
// A little more than the panel needs. A frame that comes sooner waits for the last, and the loop with it.
constexpr uint32_t GROW_MS = 95;
constexpr uint32_t ERASE_MS = 200;
constexpr uint32_t WIPE_AFTER_MS = 200;  // most lifts ask for a frame of their own, which takes them off

// Loop task.
enum class Phase : uint8_t { None, Down, Lifted };
Phase phase = Phase::None;
Finger finger;
int seenY = 0;
uint32_t landedAt = 0;
int along_ = 0;  // of a finger lifted in this pass
int across_ = 0;
uint32_t restsSince = 0;
uint32_t liftedAt = 0;
uint32_t frameAt = 0;
uint32_t frameMs = 0;  // that the last one takes
bool refused = false;  // the panel cannot draw them on this page

// Under the render lock.
bool painted = false;
Sides shown;
int dotY = 0;
constexpr int DOT_ROWS = 48;
// The pixels of each dot, a bit for each column from the edge of the screen. Text in front of it is not among them.
uint32_t dots[2][DOT_ROWS] = {};
uint32_t page = 0;  // GfxRenderer::inkResetCount() when they were drawn
GfxRenderer::Orientation orientation = GfxRenderer::Portrait;

struct Edges {
  int left = 0;
  int right = 0;  // the first column after the page
  int line = 0;   // width
  int dot = 0;    // of the half that shows; it is twice as high
  int top = 0;
  int bottom = 0;
};

Edges edgesOf(const GfxRenderer& r) {
  int top = 0, right = 0, bottom = 0, left = 0;
  r.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  return {left,
          r.getScreenWidth() - right,
          designToLogical(r, DOT_SMALL),
          std::min(designToLogical(r, DOT_LARGE) / 2, DOT_ROWS / 2),
          top,
          r.getScreenHeight() - bottom};
}

bool onPage(const GfxRenderer& r) {
  return painted && page == r.inkResetCount() && orientation == r.getOrientation();
}

// `width` columns from the edge, on side 0 (left) or 1.
Rect along(const Edges& at, const int side, const int width, const Span& span) {
  return Rect(side == 0 ? at.left : at.right - width, span.from, width, span.to - span.from);
}

Span dotSpan(const Edges& at) { return {std::max(at.top, dotY - at.dot), std::min(at.bottom, dotY + at.dot)}; }

void fill(const GfxRenderer& r, const Rect& rect, const int level) {
  if (rect.height <= 0) return;
  r.fillRect(rect.x, rect.y, rect.width, rect.height, level > 0);
  if (level > 0) r.tintGray(rect.x, rect.y, rect.width, rect.height, level);
}

// The rest is in a gray frame.
void fillDot(const GfxRenderer& r, const Edges& at, const int side, const int level) {
  const Span rows = dotSpan(at);
  for (int y = rows.from; y < rows.to; ++y) {
    const uint32_t row = dots[side][y - dotY + at.dot];
    for (int from = 0; from < at.dot; ++from) {
      if (!(row >> from & 1)) continue;
      int to = from;
      while (to < at.dot && (row >> to & 1)) ++to;
      fill(r, Rect(side == 0 ? at.left + from : at.right - to, y, to - from, 1), level);
      from = to;
    }
  }
}

// Finds the paper that the dots cover.
void placeDots(const GfxRenderer& r, const Edges& at) {
  const Span rows = dotSpan(at);
  for (int side = 0; side < 2; ++side) {
    for (int y = rows.from; y < rows.to; ++y) {
      uint32_t& row = dots[side][y - dotY + at.dot];
      row = 0;
      const int dy = 2 * (y - dotY) + 1;  // in half pixels, from the middle
      for (int i = 0; i < at.dot; ++i) {
        const int dx = 2 * i + 1;
        if (dx * dx + dy * dy > 4 * at.dot * at.dot) break;
        if (r.grayAt(side == 0 ? at.left + i : at.right - 1 - i, y) == 0) row |= 1u << i;
      }
    }
  }
}

void fillSides(const GfxRenderer& r, const Edges& at, const Sides& sides, const bool ink) {
  for (int side = 0; side < 2; ++side) {
    const Side& one = side == 0 ? sides.left : sides.right;
    const int level = !ink ? 0 : one.dark ? Shade::STRONG : Shade::INTERACTION_PRESS;
    fillDot(r, at, side, level);
    fill(r, along(at, side, at.line, one.line), level);
  }
}

bool isPaper(const GfxRenderer& r, const Rect& rect) {
  for (int y = rect.y; y < rect.y + rect.height; ++y) {
    for (int x = rect.x; x < rect.x + rect.width; ++x) {
      if (r.grayAt(x, y) != 0) return false;
    }
  }
  return true;
}

// Shows `next` instead of what is there, or nothing. False when another screen holds the lock: again on the next pass.
bool draw(const GfxRenderer& r, const Sides* next) {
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
  const Sides before = had ? shown : *next;
  const int dotBefore = dotY;
  if (had) fillSides(r, at, shown, false);
  if (next) {
    dotY = finger.y;
    painted = true;
    for (int side = 0; side < 2; ++side) {
      const Span& line = side == 0 ? next->left.line : next->right.line;
      if (!isPaper(r, along(at, side, at.line, line)) || !isPaper(r, along(at, side, at.line, dotSpan(at)))) {
        painted = false;
      }
    }
    refused = !painted;
  }
  const Sides after = painted ? *next : before;
  if (painted) {
    placeDots(r, at);
    fillSides(r, at, after, true);
  }
  // The dots, where they change, and the lines before and after.
  const auto area = [&](const int side) {
    const Side& a = side == 0 ? before.left : before.right;
    const Side& b = side == 0 ? after.left : after.right;
    Span rows{std::min(a.line.from, b.line.from), std::max(a.line.to, b.line.to)};
    const bool dot = !had || !painted || dotBefore != dotY || a.dark != b.dark || rows.from == rows.to;
    if (dot) {
      const int from = painted ? std::min(dotBefore, dotY) : dotBefore;
      const int to = painted ? std::max(dotBefore, dotY) : dotBefore;
      rows.from = std::max(at.top, std::min(rows.from, (had ? from : dotY) - at.dot));
      rows.to = std::min(at.bottom, std::max(rows.to, (had ? to : dotY) + at.dot));
    }
    return along(at, side, dot ? at.dot : at.line, rows);
  };
  const Rect left = area(0);
  const Rect right = area(1);
  if ((had || painted) && !r.displayPressPair(left.x, left.y, left.width, left.height, right.x, right.y, right.width,
                                              right.height)) {
    if (painted) {
      fillSides(r, at, *next, false);
      painted = false;
    }
    refused = true;
    if (had) activityManager.requestUpdate();  // they are still on the panel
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

int liftedAlong() { return along_; }
int liftedAcross() { return across_; }

void follow(const GfxRenderer& renderer, const MappedInputManager& input, const Turns* const turns) {
  along_ = across_ = 0;
  if (!turns) {
    phase = Phase::None;
    return;
  }
  const uint32_t now = millis();
  int x = 0;
  int y = 0;
  if (input.wasScreenTouchPressed(x, y)) {
    phase = Phase::Down;
    finger = Finger{x, y, 0, 0};
    seenY = y;
    landedAt = restsSince = now;
    refused = false;
  }
  if (phase == Phase::None) return;
  int others[4];
  if (phase == Phase::Down && input.isTouchPairHeld(others[0], others[1], others[2], others[3])) {
    phase = Phase::Lifted;  // two fingers do something else
    liftedAt = now;
    return;
  }

  const auto D = [&](const int px) { return designToLogical(renderer, px); };
  const bool held = input.isScreenTouchHeld(x, y);
  if (phase == Phase::Lifted) {
    if (now - liftedAt < WIPE_AFTER_MS || now - frameAt < frameMs) return;
    if (draw(renderer, nullptr)) phase = Phase::None;
    return;
  }
  if (!held) {
    phase = Phase::Lifted;
    liftedAt = now;
    if (input.wasScreenTouchReleased() && input.lastScreenTouch(x, y)) {
      const int dx = x - finger.x;
      const int dy = y - finger.y;
      if (std::abs(dy) > std::abs(dx)) {
        int tapX = 0;
        int tapY = 0;
        if (std::abs(dy) >= D(LEAST) && (now - landedAt >= DRAG_MS || !input.wasScreenTapped(tapX, tapY))) {
          along_ = dy;
          input.cancelTap();
        }
      } else if (std::abs(dx) >= D(SWIPE)) {
        across_ = dx;
      }
    }
    if (now != landedAt) return;  // else a tap that was over before this pass: it still gets its mark
  } else {
    finger.dx = x - finger.x;
    finger.dy = y - finger.y;
  }
  if (refused || now - frameAt < frameMs) return;

  if (std::abs(finger.y + finger.dy - seenY) >= D(SETTLED)) {
    seenY = finger.y + finger.dy;
    restsSince = now;
  }
  const Edges at = edgesOf(renderer);
  const Sides next = sidesOf(finger, Sizes{D(TURN), D(LEAST), D(SWIPE), at.top, at.bottom}, *turns);
  if (onPage(renderer) && !turnsInto(shown, next)) {
    const int change = farthest(shown, next);
    if (change == 0 || change < (now - restsSince >= RESTS_MS ? D(SETTLED) : D(STEP))) return;
  }
  draw(renderer, &next);
}

void restorePage(const GfxRenderer& renderer) {
  if (onPage(renderer) && renderer.hasFrameBuffer() && (renderer.isGrayFrame() || renderer.grayLevelsCurrent())) {
    // Outside a gray frame it would drop the gray levels of the whole page.
    const bool ownGrayFrame = !renderer.isGrayFrame() && renderer.beginGrayFrame();
    const auto clip = renderer.getClipRect();
    renderer.setClipRect(0, 0, renderer.getScreenWidth(), renderer.getScreenHeight());
    fillSides(renderer, edgesOf(renderer), shown, false);
    renderer.setClipRect(clip[0], clip[1], clip[2], clip[3]);
    if (ownGrayFrame) renderer.endGrayFrame();
  }
  painted = false;
}
}  // namespace sidemark
