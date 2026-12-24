#include "MapDragMark.h"

#include <Arduino.h>
#include <GfxRenderer.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>

#include "activities/ActivityManager.h"
#include "components/MaskIcon.h"

namespace {
// Design px (see designToLogical).
constexpr int CIRCLE_RADIUS = 22;  // a finger covers about this much
constexpr int LINE = 4;
constexpr int EDGE = 2;  // white on both sides, against dark parts of the map
constexpr int ARROW_LENGTH = 16;
constexpr int ARROW_HALF_WIDTH = 9;

// Most of a second on the glass: the frame that shows the moved map takes the rest.
constexpr uint32_t LANDED_MS = 1400;

constexpr int STEP = 3;  // logical px between the points of the path

// Draws in panel pixels, which keeps the line even at every angle.
class Pen {
 public:
  Pen(const GfxRenderer& renderer, const int startX, const int startY)
      : renderer_(renderer),
        scale_(renderer.uiScale()),
        design_(designToLogical(renderer, 100) * scale_ / 100),
        radius_(CIRCLE_RADIUS * design_),
        line_(LINE * design_),
        edge_(EDGE * design_),
        startX_(px(startX)),
        startY_(px(startY)),
        physical_(renderer) {}

  void circle(const int x0, const int y0) const {
    const float inner = radius_ - line_;
    const int reach = static_cast<int>(std::ceil(radius_ + edge_));
    const int cx = std::lround(px(x0));
    const int cy = std::lround(px(y0));
    for (int y = -reach; y <= reach; ++y) {
      for (int x = -reach; x <= reach; ++x) {
        const float d = std::sqrt(static_cast<float>(x * x + y * y));
        if (d < inner - edge_ || d > radius_ + edge_) continue;
        renderer_.drawPixel(cx + x, cy + y, d >= inner && d <= radius_);
      }
    }
  }

  // A stretch of the path, without the part in the circle.
  void segment(const int x1, const int y1, const int x2, const int y2, const bool ink) const {
    stroke(px(x1), px(y1), px(x2), px(y2), ink);
  }

  void arrow(const int endX, const int endY) const {
    const float x = px(endX);
    const float y = px(endY);
    const float dx = x - startX_;
    const float dy = y - startY_;
    const float length = std::hypot(dx, dy);
    if (length <= radius_) return;
    const float ux = dx / length;
    const float uy = dy / length;
    // A short arrow has a smaller head, so that it stays out of the circle.
    const float head = std::min(ARROW_LENGTH * design_, length - radius_);
    const float half = head * ARROW_HALF_WIDTH / ARROW_LENGTH;
    const float baseX = x - ux * head;
    const float baseY = y - uy * head;
    for (const bool ink : {false, true}) {
      const float grow = ink ? 0.0f : edge_;
      stroke(startX_, startY_, baseX, baseY, ink);
      const float tipX = x + ux * grow * 1.5f;
      const float tipY = y + uy * grow * 1.5f;
      const float backX = baseX - ux * grow;
      const float backY = baseY - uy * grow;
      const float side = half + grow * 1.5f;
      const int xs[] = {round(tipX), round(backX - uy * side), round(backX + uy * side)};
      const int ys[] = {round(tipY), round(backY + ux * side), round(backY - ux * side)};
      renderer_.fillPolygon(xs, ys, 3, ink);
    }
  }

 private:
  static int round(const float v) { return static_cast<int>(std::lround(v)); }
  float px(const int logical) const { return logical * scale_; }

  // Round dots close together. Their middles stay out of the circle, so the line starts at its edge.
  void stroke(const float x1, const float y1, const float x2, const float y2, const bool ink) const {
    const float r = line_ / 2 + (ink ? 0.0f : edge_);
    const int reach = static_cast<int>(std::ceil(r));
    const float length = std::hypot(x2 - x1, y2 - y1);
    const int dots = std::max(1, static_cast<int>(std::ceil(length / 2)));
    for (int i = 0; i <= dots; ++i) {
      const float x = x1 + (x2 - x1) * i / dots;
      const float y = y1 + (y2 - y1) * i / dots;
      const float fromStart = std::hypot(x - startX_, y - startY_);
      if (fromStart < radius_ + (ink ? 0.0f : r)) continue;
      const int cx = round(x);
      const int cy = round(y);
      for (int row = -reach; row <= reach; ++row) {
        const float left = r * r - row * row;
        if (left < 0) continue;
        const int half = static_cast<int>(std::sqrt(left));
        renderer_.fillRect(cx - half, cy + row, 2 * half + 1, 1, ink);
      }
    }
  }

  const GfxRenderer& renderer_;
  // Read while logical sizes still apply, so before physical_.
  const float scale_;
  const float design_;  // panel pixels in a design px
  const float radius_;
  const float line_;
  const float edge_;
  const float startX_;
  const float startY_;
  const GfxRenderer::PhysicalScope physical_;
};
}  // namespace

void MapDragMark::begin(const int startX, const int startY) {
  const std::lock_guard<std::mutex> lock(mutex_);
  phase_ = Phase::Following;
  if (++drag_ == 0) ++drag_;
  end_ = path_[0] = {static_cast<int16_t>(startX), static_cast<int16_t>(startY)};
  count_ = 1;
}

bool MapDragMark::extend(const int x, const int y) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (phase_ != Phase::Following || count_ >= MAX_POINTS) return false;
  const Point& last = path_[count_ - 1];
  if (std::abs(x - last.x) < STEP && std::abs(y - last.y) < STEP) return false;
  path_[count_++] = {static_cast<int16_t>(x), static_cast<int16_t>(y)};
  return true;
}

bool MapDragMark::release(const GfxRenderer& renderer, const int x, const int y) {
  const std::lock_guard<std::mutex> lock(mutex_);
  if (phase_ != Phase::Following) return false;
  const int radius = designToLogical(renderer, CIRCLE_RADIUS);
  const int dx = x - path_[0].x;
  const int dy = y - path_[0].y;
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
  const bool sameMark = drawn_ && drawnDrag_ == drag_ && drawnPhase_ == phase_;
  if (sameMark && (phase_ != Phase::Following || drawnCount_ == count_)) return false;
  if (!sameMark) {
    // The arrow replaces the line, and a new drag what is left of the last one.
    const bool clean = erase(renderer, true);
    kept_ = clean && renderer.storeBwBuffer();
    keptVisit_ = activityManager.visit();
    drawn_ = true;
    drawnDrag_ = drag_;
    drawnPhase_ = phase_;
    drawnCount_ = 0;
  }

  const Pen pen(renderer, path_[0].x, path_[0].y);
  if (phase_ != Phase::Following) pen.circle(end_.x, end_.y);
  if (phase_ == Phase::Landed) return true;
  if (drawnCount_ == 0) pen.circle(path_[0].x, path_[0].y);
  if (phase_ == Phase::Released) {
    pen.arrow(end_.x, end_.y);
    return true;
  }
  const int first = std::max(1, drawnCount_);
  for (const bool ink : {false, true}) {
    // The white of a new stretch covers the end of the one before it, so that is inked again.
    for (int i = ink ? std::max(1, first - 3) : first; i < count_; ++i) {
      pen.segment(path_[i - 1].x, path_[i - 1].y, path_[i].x, path_[i].y, ink);
    }
  }
  drawnCount_ = count_;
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
