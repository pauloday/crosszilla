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
constexpr int DOT = 5;
constexpr int DOT_STEP = 10;  // from the middle of a dot to the next
constexpr int ARROW_LENGTH = 18;
constexpr int ARROW_HALF_WIDTH = 6;

// Dark becomes white and light becomes black: a quick frame can draw no other levels, and the opposite of a middle gray
// would not stand out from it.
constexpr uint8_t INVERTED[16] = {15, 15, 15, 15, 15, 15, 15, 15, 0, 0, 0, 0, 0, 0, 0, 0};

// About half a second on the glass: the frame that shows the moved map takes the rest.
constexpr uint32_t LANDED_MS = 1100;

// Inverts the map, in panel pixels, which keeps the dots even at every angle. What is inverted twice is as it was, so
// the arrow's head shows in the circle around the end.
class Pen {
 public:
  explicit Pen(const GfxRenderer& renderer)
      : renderer_(renderer),
        scale_(renderer.uiScale()),
        design_(designToLogical(renderer, 100) * scale_ / 100),
        radius_(CIRCLE_RADIUS * design_),
        physical_(renderer) {}

  void circle(const int x, const int y) const { disc(px(x), px(y), radius_); }

  // The dots run from circle to circle, and the head is in the one around the end.
  void arrow(const int startX, const int startY, const int endX, const int endY) const {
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
      disc(x - ux * back, y - uy * back, DOT * design_ / 2);
    }
    const float side = head * ARROW_HALF_WIDTH / ARROW_LENGTH;
    const float backX = x - ux * head;
    const float backY = y - uy * head;
    triangle({x, backX - uy * side, backX + uy * side}, {y, backY + ux * side, backY - ux * side});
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

void MapDragMark::cancel() {
  const std::lock_guard<std::mutex> lock(mutex_);
  phase_ = Phase::None;
}

bool MapDragMark::following() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return phase_ == Phase::Following;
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
  } else if (phase_ == Phase::Landed) {
    phase_ = Phase::None;  // the map changed once more, for another reason
  }
}

bool MapDragMark::expired() const {
  const std::lock_guard<std::mutex> lock(mutex_);
  return phase_ == Phase::Landed && millis() - landedAt_ >= LANDED_MS;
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
