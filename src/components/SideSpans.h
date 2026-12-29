#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdlib>

// What SideMark.h shows and where, without any drawing. All lengths are in one unit, whichever the caller has.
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

struct Side {
  Span line;          // empty without one
  bool dark = false;  // lifting now turns the page by this edge
  bool operator==(const Side& other) const { return line == other.line && dark == other.dark; }
};

struct Sides {
  Side left;
  Side right;
  bool operator==(const Sides& other) const { return left == other.left && right == other.right; }
};

struct Sizes {
  int turn = 0;   // the length of a line that turns the page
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

inline Sides sidesOf(const Finger& finger, const Sizes& sizes, const Turns& turns) {
  const int start = std::clamp(finger.y, sizes.top, sizes.bottom);
  Sides sides;
  sides.left.line = sides.right.line = Span{start, start};
  const int across = std::abs(finger.dx);
  const int along = std::abs(finger.dy);
  if (std::max(across, along) < sizes.least) return sides;
  if (across >= along) {
    const bool left = finger.dx < 0;
    Side& side = left ? sides.right : sides.left;  // the edge that turns, as of a sheet that is pulled over
    const int half = sizes.turn * std::min(across, sizes.swipe) / sizes.swipe / 2;
    side.line = Span{std::max(sizes.top, start - half), std::min(sizes.bottom, start + half)};
    side.dark = across >= sizes.swipe && finger.heldMs <= SWIPE_MS && (left ? turns.left : turns.right);
    return sides;
  }
  const int end = std::clamp(finger.y + finger.dy, sizes.top, sizes.bottom);
  sides.left.line = sides.right.line = Span{std::min(start, end), std::max(start, end)};
  return sides;
}

// Nothing of `before` has to get lighter for `after`.
inline bool onlyGrows(const Sides& before, const Sides& after) {
  const auto holds = [](const Side& a, const Side& b) {
    return a.line.from <= b.line.from && a.line.to >= b.line.to && (a.dark || !b.dark);
  };
  return holds(after.left, before.left) && holds(after.right, before.right);
}

// The most that an end of a line has to move.
inline int farthest(const Sides& a, const Sides& b) {
  return std::max({std::abs(a.left.line.from - b.left.line.from), std::abs(a.left.line.to - b.left.line.to),
                   std::abs(a.right.line.from - b.right.line.from), std::abs(a.right.line.to - b.right.line.to)});
}

// A line comes or goes, or a side changes its shade: not to be put off.
inline bool turnsInto(const Sides& a, const Sides& b) {
  const auto differ = [](const Side& c, const Side& d) {
    return c.dark != d.dark || (c.line.from == c.line.to) != (d.line.from == d.line.to);
  };
  return differ(a.left, b.left) || differ(a.right, b.right);
}
}  // namespace sidemark
