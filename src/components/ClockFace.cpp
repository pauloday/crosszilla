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
constexpr int BOX = 44;   // design px; the dot of a timer goes over the border
constexpr int SRC = BOX * SCALE;
constexpr int ROW_BYTES = SRC / 8;
static_assert(SRC % 8 == 0);

// Design px from the middle.
constexpr float LINE_HALF = DOT_SMALL / 2.0f;
constexpr float RADIUS = SIZE / 2.0f - LINE_HALF;  // of the middle of the border
constexpr float HOUR_LENGTH = 7.2f;
constexpr float HOUR_HALF = 1.5f;
constexpr float MINUTE_LENGTH = 12.0f;
constexpr float MINUTE_HALF = 1.1f;
constexpr float TIMER_HALF = DOT_MEDIUM / 2.0f;
constexpr float TIMER_ROOM = 6.3f;  // from the dot of the timer to one of the border
constexpr int DOTS = 20;            // of a whole border, as in the dotted rings of the lights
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

uint8_t mask[ROW_BYTES * SRC];  // under the render lock
}  // namespace

void draw(const GfxRenderer& r, const int centerX, const int centerY, const Face& face) {
  const float full = std::clamp(face.percent, 0, 100) / 100.0f;
  const float level = RADIUS - 2 * RADIUS * full;
  const float minuteTurn = face.minute / 60.0f;
  const Point hour = direction((face.hour % 12 + minuteTurn) / 12);
  const Point minute = direction(minuteTurn);
  const bool timer = face.timerEnd >= 0;
  const Point end = onBorder(timer ? face.timerEnd / 60.0f : 0);

  // The dots, evenly between the ends of the solid part, which are round.
  Point dots[DOTS + 2];
  int dotCount = 0;
  if (full < 1) {
    const float open = std::acos(2 * full - 1) / static_cast<float>(M_PI);  // the part of the border that is dotted
    dots[dotCount++] = onBorder(open / 2);
    dots[dotCount++] = onBorder(-open / 2);
    const int count = std::clamp(static_cast<int>(std::lround(open * DOTS)) - 1, 1, DOTS);
    for (int i = 1; i <= count; ++i) {
      const Point dot = onBorder(open * (static_cast<float>(i) / (count + 1) - 0.5f));
      if (!timer || !within(dot, end, TIMER_ROOM)) dots[dotCount++] = dot;
    }
  }

  memset(mask, 0xFF, sizeof(mask));
  for (int y = 0; y < SRC; ++y) {
    for (int x = 0; x < SRC; ++x) {
      const Point p = {(x + 0.5f) / SCALE - BOX / 2.0f, (y + 0.5f) / SCALE - BOX / 2.0f};
      bool ink = onHand(p, hour, HOUR_LENGTH, HOUR_HALF) || onHand(p, minute, MINUTE_LENGTH, MINUTE_HALF) ||
                 (timer && within(p, end, TIMER_HALF));
      const float square = p.x * p.x + p.y * p.y;
      if (!ink && square >= (RADIUS - LINE_HALF) * (RADIUS - LINE_HALF) &&
          square <= (RADIUS + LINE_HALF) * (RADIUS + LINE_HALF)) {
        ink = p.y >= level;
        for (int i = 0; i < dotCount && !ink; ++i) ink = within(p, dots[i], LINE_HALF);
      }
      if (ink) mask[y * ROW_BYTES + x / 8] &= static_cast<uint8_t>(~(0x80 >> (x & 7)));
    }
  }
  const int size = designToLogical(r, BOX);
  drawMaskIcon(r, mask, SRC, SRC, /*inkIsZero=*/true, centerX - size / 2, centerY - size / 2, size, size);
}

}  // namespace clockface
