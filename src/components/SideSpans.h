#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

// Where the lines of SideMark.h are, without any drawing. All lengths are in one unit, whichever the caller has.
namespace sidemark {
struct Turns {
  bool left = false;  // a swipe to the left turns the page
  bool right = false;
};

struct Span {
  int from = 0;
  int to = 0;  // the first row after it
  bool operator==(const Span& other) const { return from == other.from && to == other.to; }
};

struct Spans {
  Span left;
  Span right;
  bool operator==(const Spans& other) const { return left == other.left && right == other.right; }
};

struct Sizes {
  int tap = 0;    // the length of a line
  int drag = 0;
  int turn = 0;
  int least = 0;  // a finger that moves less is a tap
  int swipe = 0;  // the least travel of a swipe
  int top = 0;    // of the screen
  int bottom = 0;
};

constexpr uint32_t SWIPE_MS = 700;  // InputManager::TOUCH_SWIPE_MAX_MS: a longer one does nothing when it ends

struct Finger {
  int x = 0;  // where it landed
  int y = 0;
  int dx = 0;  // how far it is from there
  int dy = 0;
  uint32_t heldMs = 0;
};

inline Spans spansOf(const Finger& finger, const Sizes& sizes, const Turns& turns) {
  const auto around = [&](const int length) {
    return Span{std::max(sizes.top, finger.y - length / 2), std::min(sizes.bottom, finger.y + length / 2)};
  };
  Spans spans{around(sizes.tap), around(sizes.tap)};
  const int across = std::abs(finger.dx);
  const int along = std::abs(finger.dy);
  if (std::max(across, along) < sizes.least) return spans;
  if (across >= along) {
    const bool left = finger.dx < 0;
    const bool turning = across >= sizes.swipe && finger.heldMs <= SWIPE_MS && (left ? turns.left : turns.right);
    (left ? spans.left : spans.right) = around(turning ? sizes.turn : sizes.drag);
    return spans;
  }
  const int end = std::clamp(finger.y + finger.dy, sizes.top, sizes.bottom);
  if (finger.dy < 0) {
    spans.left.from = std::min(spans.left.from, end);
  } else {
    spans.left.to = std::max(spans.left.to, end);
  }
  spans.right = spans.left;
  return spans;
}

// Nothing of `before` has to be erased for `after`.
inline bool onlyGrows(const Spans& before, const Spans& after) {
  const auto holds = [](const Span& a, const Span& b) { return a.from <= b.from && a.to >= b.to; };
  return holds(after.left, before.left) && holds(after.right, before.right);
}

inline int farthest(const Spans& a, const Spans& b) {
  return std::max({std::abs(a.left.from - b.left.from), std::abs(a.left.to - b.left.to),
                   std::abs(a.right.from - b.right.from), std::abs(a.right.to - b.right.to)});
}
}  // namespace sidemark
