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
constexpr int SRC = SIZE * SCALE;
constexpr int ROW_BYTES = SRC / 8;

// Design px from the middle.
constexpr float RADIUS = SIZE / 2.0f;
constexpr float HOUR_LENGTH = 7.2f;
constexpr float HOUR_HALF = 1.5f;
constexpr float MINUTE_LENGTH = 12.0f;
constexpr float MINUTE_HALF = 1.1f;
constexpr float WEDGE = 14.5f;
constexpr int DOTS = 20;  // as in the dotted rings of the lights
constexpr float DOT_HALF = DOT_SMALL / 2.0f;
constexpr float DOT_GAP = 3.0f;  // from the level to the middle of a dot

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

uint8_t mask[ROW_BYTES * SRC];  // under the render lock
}  // namespace

void draw(const GfxRenderer& r, const int centerX, const int centerY, const Face& face) {
  const float level = RADIUS - SIZE * std::clamp(face.percent, 0, 100) / 100.0f;
  const float minuteTurn = face.minute / 60.0f;
  const float wedgeTurn = std::min(face.timerLeft, 60) / 60.0f;
  const Point hour = direction((face.hour % 12 + minuteTurn) / 12);
  const Point minute = direction(minuteTurn);
  Point dots[DOTS];
  int dotCount = 0;
  for (int i = 0; i < DOTS; ++i) {
    const Point to = direction(static_cast<float>(i) / DOTS);
    const Point dot = {to.x * (RADIUS - DOT_HALF), to.y * (RADIUS - DOT_HALF)};
    if (dot.y < level - DOT_GAP) dots[dotCount++] = dot;
  }

  memset(mask, 0xFF, sizeof(mask));
  for (int y = 0; y < SRC; ++y) {
    for (int x = 0; x < SRC; ++x) {
      const Point p = {(x + 0.5f) / SCALE - RADIUS, (y + 0.5f) / SCALE - RADIUS};
      const float square = p.x * p.x + p.y * p.y;
      if (square > RADIUS * RADIUS) continue;
      bool ink = p.y >= level;
      for (int i = 0; i < dotCount && !ink; ++i) {
        const float dx = p.x - dots[i].x;
        const float dy = p.y - dots[i].y;
        ink = dx * dx + dy * dy <= DOT_HALF * DOT_HALF;
      }
      // Each part turns the color of what is under it.
      if (wedgeTurn > 0) {
        if (square <= WEDGE * WEDGE) {
          float turn = std::atan2(p.x, -p.y) / (2 * static_cast<float>(M_PI)) - minuteTurn;
          turn -= std::floor(turn);
          if (turn <= wedgeTurn) ink = !ink;
        }
        if (onHand(p, hour, HOUR_LENGTH, HOUR_HALF)) ink = !ink;
      } else if (onHand(p, hour, HOUR_LENGTH, HOUR_HALF) || onHand(p, minute, MINUTE_LENGTH, MINUTE_HALF)) {
        ink = !ink;
      }
      if (ink) mask[y * ROW_BYTES + x / 8] &= static_cast<uint8_t>(~(0x80 >> (x & 7)));
    }
  }
  const int size = designToLogical(r, SIZE);
  drawMaskIcon(r, mask, SRC, SRC, /*inkIsZero=*/true, centerX - size / 2, centerY - size / 2, size, size);
}

}  // namespace clockface
