#include "MapDragMark.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <Logging.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "activities/ActivityManager.h"
#include "components/MaskIcon.h"
#include "components/theme/Shade.h"
#include "components/theme/Theme.h"

namespace {
// Design px (see designToLogical).
constexpr int CIRCLE_RADIUS = 22;  // a finger covers about this much
constexpr int DOT = DOT_SMALL;
constexpr int DOT_STEP = 7;  // from the middle of a dot to the next
constexpr int EDGE = 2;       // white around each dot, against dark parts of the map
constexpr int ARROW_LENGTH = 18;
constexpr int ARROW_HALF_WIDTH = 6;
// The arrow in a circle, from its middle: its tip, the other end, and the back of its head.
constexpr int NEEDLE_TIP = 15;
constexpr int NEEDLE_TAIL = -12;
constexpr int NEEDLE_HEAD = 2;
constexpr int NEEDLE_HALF_WIDTH = 8;
constexpr int NEEDLE_SHAFT = 2;  // half of its width
constexpr int NEEDLE_FROM = 11;  // logical px: a finger this close to the middle has no direction yet
constexpr float NEEDLE_STEP = 0.14f;  // about 8 degrees: every turn costs a frame

// The darker of the two grays that a quick frame can draw (see Shade.h).
constexpr int GRAY = Shade::INK - Shade::INTERACTION_PRESS;

// The inside of a circle with an arrow: the map in black and white. The quick frames that turn the arrow could not put
// back its grays.
constexpr uint8_t NO_GRAYS[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 15, 15, 15, 15};

// About half a second on the glass: the frame that shows the moved map takes the rest.
constexpr uint32_t LANDED_MS = 1100;

// Draws in panel pixels, which keeps the dots even at every angle. The white of the whole mark comes before its gray,
// so that no dot cuts into the one beside it.
class Pen {
 public:
  explicit Pen(const GfxRenderer& renderer)
      : renderer_(renderer),
        scale_(renderer.uiScale()),
        design_(designToLogical(renderer, 100) * scale_ / 100),
        radius_(CIRCLE_RADIUS * design_),
        physical_(renderer) {}

  // `growth` enlarges the dots as well. None goes below `bottom`.
  void circle(const int x, const int y, const bool ink, const float growth = 1.0f, const int bottom = INT16_MAX) const {
    constexpr float TURN = 6.2831853f;
    const float middle = radius_ - DOT * design_ / 2;
    const int dots = round(TURN * middle / (DOT_STEP * design_));
    const float lowest = px(bottom) - (DOT / 2.0f * growth + EDGE) * design_;
    for (int i = 0; i < dots; ++i) {
      const float angle = TURN * i / dots;
      const float dotY = px(y) + growth * middle * std::sin(angle);
      if (dotY <= lowest) dot(px(x) + growth * middle * std::cos(angle), dotY, ink, growth);
    }
  }

  void clearGrays(const int x, const int y) const {
    const float r = radius_ - DOT * design_ / 2;
    const int reach = static_cast<int>(r);
    for (int dy = -reach; dy <= reach; ++dy) {
      const int half = static_cast<int>(std::sqrt(r * r - dy * dy));
      renderer_.remapGray(round(px(x)) - half, round(px(y)) + dy, 2 * half + 1, 1, NO_GRAYS);
    }
  }

  void needle(const int x, const int y, const float angle, const bool ink) const {
    const float ux = std::cos(angle);
    const float uy = std::sin(angle);
    const float grow = ink ? 0.0f : EDGE * design_;
    // `along` the arrow, and `side` to its right
    const auto atX = [&](const float along, const float side) { return px(x) + ux * along - uy * side; };
    const auto atY = [&](const float along, const float side) { return px(y) + uy * along + ux * side; };
    const auto part = [&](const float x1, const float s1, const float x2, const float s2, const float x3,
                          const float s3) {
      triangle({atX(x1, s1), atX(x2, s2), atX(x3, s3)}, {atY(x1, s1), atY(x2, s2), atY(x3, s3)}, ink);
    };
    const float tip = NEEDLE_TIP * design_ + grow;
    const float head = NEEDLE_HEAD * design_ - grow;
    const float tail = NEEDLE_TAIL * design_ - grow;
    const float wide = NEEDLE_HALF_WIDTH * design_ + grow;
    const float narrow = NEEDLE_SHAFT * design_ + grow;
    part(tip, 0, head, -wide, head, wide);
    part(head, -narrow, head, narrow, tail, narrow);
    part(head, -narrow, tail, -narrow, tail, narrow);
  }

  // The square around a circle, in panel pixels.
  Rect square(const int x, const int y) const {
    const int reach = static_cast<int>(std::ceil(radius_));
    const int left = std::max(0, round(px(x)) - reach);
    const int top = std::max(0, round(px(y)) - reach);
    const int right = std::min(renderer_.getScreenWidth(), round(px(x)) + reach + 1);
    const int bottom = std::min(renderer_.getScreenHeight(), round(px(y)) + reach + 1);
    return Rect(left, top, right - left, bottom - top);
  }

  // The dots run from circle to circle, and the head is in the one around the end.
  void arrow(const int startX, const int startY, const int endX, const int endY, const bool ink) const {
    const float x = px(endX);
    const float y = px(endY);
    const float dx = x - px(startX);
    const float dy = y - px(startY);
    const float length = std::hypot(dx, dy);
    if (length <= radius_) return;
    const float ux = dx / length;
    const float uy = dy / length;
    // A short arrow has a smaller head, so that it stays out of the circle.
    const float head = std::min(ARROW_LENGTH * design_, length - radius_);
    const float step = DOT_STEP * design_;
    for (float back = radius_ + step / 2; back <= length - radius_ - step / 2; back += step) {
      dot(x - ux * back, y - uy * back, ink);
    }
    const float grow = ink ? 0.0f : EDGE * design_;
    const float side = head * ARROW_HALF_WIDTH / ARROW_LENGTH + grow * 1.5f;
    const float backX = x - ux * (head + grow);
    const float backY = y - uy * (head + grow);
    triangle({x + ux * grow * 1.5f, backX - uy * side, backX + uy * side},
             {y + uy * grow * 1.5f, backY + ux * side, backY - ux * side}, ink);
  }

  void box(const int left, const int top, const int right, const int bottom, const bool ink) const {
    const auto side = [&](const float x1, const float y1, const float x2, const float y2) {
      const int dots = std::max(1, round(std::hypot(x2 - x1, y2 - y1) / (DOT_STEP * design_)));
      for (int i = 0; i < dots; ++i) dot(x1 + (x2 - x1) * i / dots, y1 + (y2 - y1) * i / dots, ink);
    };
    side(px(left), px(top), px(right), px(top));
    side(px(right), px(top), px(right), px(bottom));
    side(px(right), px(bottom), px(left), px(bottom));
    side(px(left), px(bottom), px(left), px(top));
  }

 private:
  static int round(const float v) { return static_cast<int>(std::lround(v)); }
  float px(const int logical) const { return logical * scale_; }

  void row(const int x, const int y, const int width, const bool ink) const {
    renderer_.fillRect(x, y, width, 1, ink);
    if (ink) renderer_.tintGray(x, y, width, 1, GRAY);
  }

  void dot(const float x, const float y, const bool ink, const float growth = 1.0f) const {
    const int size = round((DOT * growth + (ink ? 0 : 2 * EDGE)) * design_);
    const float r = size / 2.0f;
    const int left = round(x - r);
    const int top = round(y - r);
    for (int i = 0; i < size; ++i) {
      const float dy = i + 0.5f - r;
      const int indent = round(r - std::sqrt(r * r - dy * dy));
      row(left + indent, top + i, size - 2 * indent, ink);
    }
  }

  void triangle(const std::array<float, 3>& xs, const std::array<float, 3>& ys, const bool ink) const {
    const auto [top, bottom] = std::minmax_element(ys.begin(), ys.end());
    for (int y = static_cast<int>(std::ceil(*top)); y <= *bottom; ++y) {
      float left = INFINITY;
      float right = -INFINITY;
      for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        if (ys[i] == ys[j] || (y < ys[i]) == (y < ys[j])) continue;
        const float x = xs[i] + (y - ys[i]) * (xs[j] - xs[i]) / (ys[j] - ys[i]);
        left = std::min(left, x);
        right = std::max(right, x);
      }
      if (left <= right) row(round(left), y, round(right) - round(left) + 1, ink);
    }
  }

  const GfxRenderer& renderer_;
  // Read while logical sizes still apply, so before physical_.
  const float scale_;
  const float design_;  // panel pixels in a design px
  const float radius_;
  const GfxRenderer::PhysicalScope physical_;
};
}  // namespace

void MapDragMark::begin(const int startX, const int startY) {
  const std::lock_guard<std::mutex> lock(mutex_);
  phase_ = Phase::Following;
  if (++drag_ == 0) ++drag_;
  end_ = start_ = {static_cast<int16_t>(startX), static_cast<int16_t>(startY)};
  aim_[0] = aim_[1] = Aim{};
}

bool MapDragMark::follow(const int finger, const int x, const int y) {
  const std::lock_guard<std::mutex> lock(mutex_);
  const Point& middle = finger == 0 ? start_ : end_;
  const int dx = x - middle.x;
  const int dy = y - middle.y;
  Aim aim;
  aim.shown = dx * dx + dy * dy >= NEEDLE_FROM * NEEDLE_FROM;
  if (aim.shown) aim.angle = std::atan2(static_cast<float>(dy), static_cast<float>(dx));
  Aim& now = aim_[finger];
  if (aim.shown == now.shown &&
      std::fabs(std::remainder(aim.angle - now.angle, 6.2831853f)) < NEEDLE_STEP) {
    return false;
  }
  now = aim;
  return true;
}

bool MapDragMark::release(const GfxRenderer& renderer, const int x, const int y) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (phase_ != Phase::Following) return false;
  const int radius = designToLogical(renderer, CIRCLE_RADIUS);
  const int dx = x - start_.x;
  const int dy = y - start_.y;
  if (dx * dx + dy * dy <= radius * radius) return false;
  phase_ = Phase::Released;
  end_ = {static_cast<int16_t>(x), static_cast<int16_t>(y)};
  return true;
}

void MapDragMark::pinch(const int x1, const int y1, const int x2, const int y2) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (phase_ != Phase::Following) aim_[0] = Aim{};
  aim_[1] = Aim{};
  phase_ = Phase::Pinching;
  if (++drag_ == 0) ++drag_;
  start_ = {static_cast<int16_t>(x1), static_cast<int16_t>(y1)};
  end_ = {static_cast<int16_t>(x2), static_cast<int16_t>(y2)};
}

void MapDragMark::frame(const int left, const int top, const int right, const int bottom) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (phase_ != Phase::None) return;
  phase_ = Phase::Framed;
  if (++drag_ == 0) ++drag_;
  start_ = {static_cast<int16_t>(left), static_cast<int16_t>(top)};
  end_ = {static_cast<int16_t>(right), static_cast<int16_t>(bottom)};
  landedAt_ = millis();
}

void MapDragMark::keepPinch() {
  const std::lock_guard<std::mutex> lock(mutex_);
  pinchKept_ = phase_ == Phase::Pinching;
  pinched_[0] = start_;
  pinched_[1] = end_;
}

void MapDragMark::grow(const int fromX, const int fromY, const int toX, const int toY, const float scale,
                       const int bottom) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (!pinchKept_ || phase_ != Phase::None) return;
  phase_ = Phase::Grown;
  if (++drag_ == 0) ++drag_;
  const auto moved = [&](const Point& p) {
    return Point{static_cast<int16_t>(std::lround(toX + (p.x - fromX) * scale)),
                 static_cast<int16_t>(std::lround(toY + (p.y - fromY) * scale))};
  };
  start_ = moved(pinched_[0]);
  end_ = moved(pinched_[1]);
  growth_ = scale;
  bottom_ = bottom;
  landedAt_ = millis();
}

void MapDragMark::forgetPinch() {
  const std::lock_guard<std::mutex> lock(mutex_);
  pinchKept_ = false;
}

void MapDragMark::cancel() {
  const std::lock_guard<std::mutex> lock(mutex_);
  phase_ = Phase::None;
}

bool MapDragMark::following() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return phase_ == Phase::Following;
}

bool MapDragMark::pinching() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return phase_ == Phase::Pinching;
}

bool MapDragMark::wanted() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return phase_ != Phase::None;
}

uint32_t MapDragMark::releasedDrag() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return phase_ == Phase::Released ? drag_ : 0;
}

void MapDragMark::finish(const uint32_t drag) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (phase_ == Phase::Released && drag_ == drag) {
    phase_ = Phase::Landed;
    landedAt_ = millis();
  } else if (passing()) {
    phase_ = Phase::None;  // the map changed once more, for another reason
  }
}

bool MapDragMark::expired() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return passing() && millis() - landedAt_ >= LANDED_MS;
}

bool MapDragMark::draw(GfxRenderer& renderer) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (phase_ == Phase::None) return false;
  if (drawn_ && drawnDrag_ == drag_ && drawnPhase_ == phase_) return false;
  const bool clean = erase(renderer, true);
  kept_ = clean && renderer.storeBwBuffer();
  keptVisit_ = activityManager.visit();
  drawn_ = true;
  drawnDrag_ = drag_;
  drawnPhase_ = phase_;

  const Pen pen(renderer);
  const bool middles[2] = {phase_ == Phase::Following || phase_ == Phase::Released || phase_ == Phase::Pinching,
                           phase_ == Phase::Pinching};
  if (middles[0]) pen.clearGrays(start_.x, start_.y);
  if (middles[1]) pen.clearGrays(end_.x, end_.y);
  for (const bool ink : {false, true}) {
    if (phase_ == Phase::Framed) {
      pen.box(start_.x, start_.y, end_.x, end_.y, ink);
      continue;
    }
    if (phase_ == Phase::Grown) {
      for (const Point& p : {start_, end_}) pen.circle(p.x, p.y, ink, growth_, bottom_);
      continue;
    }
    if (phase_ != Phase::Landed) pen.circle(start_.x, start_.y, ink);
    if (phase_ != Phase::Following) pen.circle(end_.x, end_.y, ink);
    if (phase_ == Phase::Released) pen.arrow(start_.x, start_.y, end_.x, end_.y, ink);
  }
  if (phase_ == Phase::Following || phase_ == Phase::Pinching) {
    // Both before the first arrow: two circles may overlap.
    for (int i = 0; i < 2; ++i) {
      if (middles[i]) needles_[i].save(renderer, pen.square(i == 0 ? start_.x : end_.x, i == 0 ? start_.y : end_.y));
    }
    drawNeedles(pen);
  }
  return true;
}

bool MapDragMark::Needle::save(const GfxRenderer& renderer, const Rect& square) {
  rect = square;
  bytes = renderer.getRegionByteSize(rect.x, rect.y, rect.width, rect.height);
  under = bytes ? HalMemory::allocatePsram(bytes) : nullptr;
  if (!under) {
    LOG_ERR("MAP", "No memory for the arrow: %u bytes", static_cast<unsigned>(bytes));
  } else if (!renderer.copyRegionToBuffer(rect.x, rect.y, rect.width, rect.height, under.get(), bytes)) {
    under.reset();
  }
  return under != nullptr;
}

template <class P>
void MapDragMark::drawNeedles(const P& pen) {
  for (int i = 0; i < 2; ++i) {
    if (!needles_[i].under) continue;
    needles_[i].drawn = aim_[i];
    if (!aim_[i].shown) continue;
    const Point& middle = i == 0 ? start_ : end_;
    for (const bool ink : {false, true}) pen.needle(middle.x, middle.y, aim_[i].angle, ink);
  }
}

void MapDragMark::turn(GfxRenderer& renderer) {
  bool turned[2] = {};
  {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (!drawn_ || drawnDrag_ != drag_ || drawnPhase_ != phase_) return;
    for (int i = 0; i < 2; ++i) turned[i] = needles_[i].under && !(needles_[i].drawn == aim_[i]);
    if (!turned[0] && !turned[1]) return;
    const Pen pen(renderer);
    for (const Needle& needle : needles_) {
      if (!needle.under) continue;
      const Rect& r = needle.rect;
      renderer.copyBufferToRegion(r.x, r.y, r.width, r.height, needle.under.get(), needle.bytes);
    }
    drawNeedles(pen);
  }
  // Without the lock, as the loop task would wait for the panel.
  const GfxRenderer::PhysicalScope scope(renderer);
  for (int i = 0; i < 2; ++i) {
    const Rect& r = needles_[i].rect;
    if (turned[i] && !renderer.displayPress(r.x, r.y, r.width, r.height)) {
      renderer.displayBufferQuick();
      return;
    }
  }
}

bool MapDragMark::erase(GfxRenderer& renderer, const bool restore) {
  if (!drawn_) return true;
  drawn_ = false;
  for (Needle& needle : needles_) needle.under.reset();
  const bool kept = kept_;
  kept_ = false;
  if (!kept) return false;
  if (!restore || keptVisit_ != activityManager.visit()) {
    renderer.discardStoredBwBuffer();
    return false;
  }
  // No resync: the glass still shows the mark, and the next refresh has to erase it.
  renderer.restoreBwBuffer(/*resyncPanelBaseline=*/false);
  return true;
}
