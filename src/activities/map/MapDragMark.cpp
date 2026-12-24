#include "MapDragMark.h"

#include <Arduino.h>
#include <GfxRenderer.h>

#include <algorithm>
#include <array>
#include <cmath>

#include "activities/ActivityManager.h"
#include "components/MaskIcon.h"

namespace {
// Design px (see designToLogical).
constexpr int CIRCLE_RADIUS = 22;  // a finger covers about this much
constexpr int DOT = 9;        // smaller ones get lost among the streets
constexpr int DOT_STEP = 15;  // from the middle of a dot to the next
constexpr int ARROW_LENGTH = 24;
constexpr int ARROW_HALF_WIDTH = 11;

// Dark becomes white and light becomes black: a quick frame can draw no other levels, and the opposite of a middle gray
// would not stand out from it.
constexpr uint8_t INVERTED[16] = {15, 15, 15, 15, 15, 15, 15, 15, 0, 0, 0, 0, 0, 0, 0, 0};

// About half a second on the glass: the frame that shows the moved map takes the rest.
constexpr uint32_t LANDED_MS = 1100;

// Inverts the map, in panel pixels, which keeps the dots even at every angle. What is inverted twice is as it was, so
// the parts must not overlap; two circles close together may.
class Pen {
 public:
  explicit Pen(const GfxRenderer& renderer)
      : renderer_(renderer),
        scale_(renderer.uiScale()),
        design_(designToLogical(renderer, 100) * scale_ / 100),
        radius_(CIRCLE_RADIUS * design_),
        physical_(renderer) {}

  void circle(const int x, const int y) const { disc(px(x), px(y), radius_); }

  // From the edge of one circle to the edge of the other.
  void arrow(const int startX, const int startY, const int endX, const int endY) const {
    const float x = px(endX);
    const float y = px(endY);
    const float dx = x - px(startX);
    const float dy = y - px(startY);
    const float length = std::hypot(dx, dy);
    const float room = length - 2 * radius_;
    if (room <= 0) return;
    const float ux = dx / length;
    const float uy = dy / length;
    const float head = std::min(ARROW_LENGTH * design_, room);
    const float step = DOT_STEP * design_;
    for (float back = radius_ + head + step / 2; back <= length - radius_ - step / 2; back += step) {
      disc(x - ux * back, y - uy * back, DOT * design_ / 2);
    }
    const float side = head * ARROW_HALF_WIDTH / ARROW_LENGTH;
    const float tipX = x - ux * radius_;
    const float tipY = y - uy * radius_;
    const float backX = tipX - ux * head;
    const float backY = tipY - uy * head;
    triangle({tipX, backX - uy * side, backX + uy * side}, {tipY, backY + ux * side, backY - ux * side});
  }

  void box(const int left, const int top, const int right, const int bottom) const {
    const float r = DOT * design_ / 2;
    const auto side = [&](const float x1, const float y1, const float x2, const float y2) {
      const int steps = std::max(1, round(std::hypot(x2 - x1, y2 - y1) / (DOT_STEP * design_)));
      for (int i = 0; i < steps; ++i) disc(x1 + (x2 - x1) * i / steps, y1 + (y2 - y1) * i / steps, r);
    };
    side(px(left), px(top), px(right), px(top));
    side(px(right), px(top), px(right), px(bottom));
    side(px(right), px(bottom), px(left), px(bottom));
    side(px(left), px(bottom), px(left), px(top));
  }

 private:
  static int round(const float v) { return static_cast<int>(std::lround(v)); }
  float px(const int logical) const { return logical * scale_; }

  void row(const int x, const int y, const int width) const { renderer_.remapGray(x, y, width, 1, INVERTED); }

  void disc(const float x, const float y, const float r) const {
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
        if (ys[i] == ys[j] || (y < ys[i]) == (y < ys[j])) continue;
        const float x = xs[i] + (y - ys[i]) * (xs[j] - xs[i]) / (ys[j] - ys[i]);
        left = std::min(left, x);
        right = std::max(right, x);
      }
      if (left <= right) row(round(left), y, round(right) - round(left) + 1);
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
  } else if (phase_ == Phase::Landed || phase_ == Phase::Framed) {
    phase_ = Phase::None;  // the map changed once more, for another reason
  }
}

bool MapDragMark::expired() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return (phase_ == Phase::Landed || phase_ == Phase::Framed) && millis() - landedAt_ >= LANDED_MS;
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
  if (phase_ == Phase::Framed) {
    pen.box(start_.x, start_.y, end_.x, end_.y);
    return true;
  }
  if (phase_ != Phase::Landed) pen.circle(start_.x, start_.y);
  if (phase_ != Phase::Following) pen.circle(end_.x, end_.y);
  if (phase_ == Phase::Released) pen.arrow(start_.x, start_.y, end_.x, end_.y);
  return true;
}

bool MapDragMark::erase(GfxRenderer& renderer, const bool restore) {
  if (!drawn_) return true;
  drawn_ = false;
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
