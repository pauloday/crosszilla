#include "ClockFace.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "components/MaskIcon.h"
#include "components/theme/Theme.h"

namespace clockface {
namespace {
constexpr int SCALE = 4;  // mask pixels to a design px, twice those of the panel: the halved mask gives the edges grays
constexpr int BOX = 48;   // design px; twice an icon, so that both have the same middle on the panel
constexpr int SRC = BOX * SCALE;
constexpr int ROW_BYTES = SRC / 8;
static_assert(SRC % 8 == 0);

// Design px from the middle.
constexpr float LINE_HALF = 1.0f;  // of the border and the hours on it: as thick as the lines of an icon
constexpr float DOT_HALF = DOT_SMALL / 2.0f;
constexpr float EDGE = SIZE / 2.0f;
constexpr float RADIUS = EDGE - LINE_HALF;  // of the middle of the border
constexpr float DOT_RADIUS = EDGE - DOT_HALF;
constexpr float HOUR_LENGTH = 7.2f;
constexpr float HOUR_HALF = 1.15f;
constexpr float MINUTE_LENGTH = 10.6f;
constexpr float MINUTE_HALF = 0.8f;
constexpr float MARK_END = 14.8f;  // of the line of an hour
// 12, 3, 6 and 9 are drops: a round back at the border and a point toward the middle.
constexpr float DROP_HALF = 2.4f;
constexpr float DROP_MIDDLE = EDGE - DROP_HALF;
constexpr float DROP_POINT = 12.2f;
constexpr float TIMER_HALF = DOT_MEDIUM / 2.0f;
constexpr float TIMER_ROOM = 6.3f;  // from the dot of the timer to one of an hour
constexpr int HOURS = 12;
static_assert(RADIUS + TIMER_HALF <= BOX / 2.0f);

struct Point {
  float x, y;
};
// Clockwise from the top, in parts of a turn.
Point direction(const float turn) {
  const float angle = 2 * static_cast<float>(M_PI) * turn;
  return {std::sin(angle), -std::cos(angle)};
}

bool onHand(const Point& p, const Point& to, const float length, const float half) {
  const float along = std::clamp(p.x * to.x + p.y * to.y, 0.0f, length);
  const float dx = p.x - along * to.x;
  const float dy = p.y - along * to.y;
  return dx * dx + dy * dy <= half * half;
}

bool within(const Point& p, const Point& middle, const float distance) {
  const float dx = p.x - middle.x;
  const float dy = p.y - middle.y;
  return dx * dx + dy * dy <= distance * distance;
}

Point onBorder(const float turn) {
  const Point to = direction(turn);
  return {to.x * RADIUS, to.y * RADIUS};
}

enum class Mark : uint8_t { None, Drop, Line, Dot };

// `out` is the distance from the middle along the direction of the hour, `side` that from this direction.
bool onMark(const Mark mark, const float out, const float side) {
  switch (mark) {
    case Mark::Drop: {
      if (within({out, side}, {DROP_MIDDLE, 0}, DROP_HALF)) return true;
      // Between the two lines from the point that touch the round back.
      constexpr float LENGTH = DROP_MIDDLE - DROP_POINT;
      const float slope = DROP_HALF / std::sqrt(LENGTH * LENGTH - DROP_HALF * DROP_HALF);
      return out >= DROP_POINT && out <= DROP_MIDDLE - DROP_HALF * DROP_HALF / LENGTH &&
             std::fabs(side) <= (out - DROP_POINT) * slope;
    }
    case Mark::Line:
      return within({out, side}, {std::clamp(out, MARK_END, RADIUS), 0}, LINE_HALF);
    case Mark::Dot:
      return within({out, side}, {DOT_RADIUS, 0}, DOT_HALF);
    case Mark::None:
      break;
  }
  return false;
}

uint8_t mask[ROW_BYTES * SRC];  // under the render lock
}  // namespace

void draw(const GfxRenderer& r, const int centerX, const int centerY, const Face& face) {
  const float full = std::clamp(face.percent, 0, 100) / 100.0f;
  const float minuteTurn = face.minute / 60.0f;
  const Point hour = direction((face.hour % 12 + minuteTurn) / 12);
  const Point minute = direction(minuteTurn);
  const bool timer = face.timerEnd >= 0;
  const Point end = onBorder(timer ? face.timerEnd / 60.0f : 0);

  // The border is solid from the bottom to the ends, which are round and at the height of the level.
  const float open = std::acos(2 * full - 1) / (2 * static_cast<float>(M_PI));  // from the top to an end, in turns
  const Point ends[] = {onBorder(open), onBorder(-open)};

  // A line at each hour on the solid part, a dot where it is empty, and nothing where an end is at the hour.
  Mark marks[HOURS];
  Point toHour[HOURS];
  for (int i = 0; i < HOURS; ++i) {
    toHour[i] = direction(static_cast<float>(i) / HOURS);
    if (i % 3 == 0) {
      marks[i] = Mark::Drop;
      continue;
    }
    const float turn = static_cast<float>(std::min(i, HOURS - i)) / HOURS;
    const float fromEnd = (turn - open) * 2 * static_cast<float>(M_PI) * RADIUS;
    const bool hidden = timer && within({toHour[i].x * RADIUS, toHour[i].y * RADIUS}, end, TIMER_ROOM);
    marks[i] = hidden            ? Mark::None
               : fromEnd > 1.5f  ? Mark::Line
               : fromEnd < -4.0f ? Mark::Dot
                                 : Mark::None;
  }

  memset(mask, 0xFF, sizeof(mask));
  for (int y = 0; y < SRC; ++y) {
    for (int x = 0; x < SRC; ++x) {
      const Point p = {(x + 0.5f) / SCALE - BOX / 2.0f, (y + 0.5f) / SCALE - BOX / 2.0f};
      bool ink = onHand(p, hour, HOUR_LENGTH, HOUR_HALF) || onHand(p, minute, MINUTE_LENGTH, MINUTE_HALF) ||
                 (timer && within(p, end, TIMER_HALF));
      const float square = p.x * p.x + p.y * p.y;
      if (!ink && square >= (DROP_POINT - 1) * (DROP_POINT - 1) && square <= EDGE * EDGE) {
        const float turn = std::atan2(p.x, -p.y) / (2 * static_cast<float>(M_PI));
        const bool border = square >= (EDGE - 2 * LINE_HALF) * (EDGE - 2 * LINE_HALF);
        ink = border && (std::fabs(turn) >= open || within(p, ends[0], LINE_HALF) || within(p, ends[1], LINE_HALF));
        if (!ink) {
          const int hourMark = (std::lround(turn * HOURS) + HOURS) % HOURS;
          const Point& to = toHour[hourMark];
          ink = onMark(marks[hourMark], p.x * to.x + p.y * to.y, p.x * to.y - p.y * to.x);
        }
      }
      if (ink) mask[y * ROW_BYTES + x / 8] &= static_cast<uint8_t>(~(0x80 >> (x & 7)));
    }
  }
  const int size = designToLogical(r, BOX);
  drawMaskIcon(r, mask, SRC, SRC, /*inkIsZero=*/true, centerX - size / 2, centerY - size / 2, size, size);
}

}  // namespace clockface
