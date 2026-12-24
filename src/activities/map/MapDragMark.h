#pragma once

#include <array>
#include <cstdint>
#include <mutex>

class GfxRenderer;

// What a drag of the map shows, as the map itself moves only when the finger lifts: a circle where the finger landed
// and a line from its edge along the finger's path. On release the line becomes a straight arrow from the circle to
// the finger, with the circle around its end as well. It stays until the moved map replaces it. On the moved map the
// circle stays around the end for a moment: the place that was in it at the start is there now.
//
// The loop task moves the finger, the render task draws. Points are logical pixels.
class MapDragMark {
 public:
  // Loop task.
  void begin(int startX, int startY);
  // True when the line grew.
  bool extend(int x, int y);
  // False when the finger is back in the circle, where there is no room for an arrow: cancel() follows.
  bool release(const GfxRenderer& renderer, int x, int y);
  void cancel();
  bool following() const;  // the finger is down
  bool wanted() const;     // there is a mark to show
  bool expired() const;    // the circle on the moved map has been there long enough: cancel() follows

  // Render task. The framebuffer holds the map, with nothing over it but this mark.
  uint32_t releasedDrag() const;  // the drag that has its arrow, or 0
  // Adds what is new to the framebuffer. False when nothing is.
  bool draw(GfxRenderer& renderer);
  bool drawn() const { return drawn_; }
  // Before the framebuffer is used for something else. With `restore`, the map is back without the mark; false when it
  // has to be drawn again.
  bool erase(GfxRenderer& renderer, bool restore);
  // The map was drawn again. When it moved for this releasedDrag(), its arrow is done and the circle around its end is
  // next. A later drag stays.
  void finish(uint32_t drag);

 private:
  struct Point {
    int16_t x = 0;
    int16_t y = 0;
  };
  // About ten times across the screen. After that the line stops, and the arrow is still right.
  static constexpr int MAX_POINTS = 1024;
  enum class Phase : uint8_t { None, Following, Released, Landed };

  mutable std::mutex mutex_;  // the next six
  Phase phase_ = Phase::None;
  uint32_t drag_ = 0;
  Point end_;
  uint32_t landedAt_ = 0;
  int count_ = 0;
  std::array<Point, MAX_POINTS> path_{};  // the first point is the middle of the circle

  // Render task: what the framebuffer holds.
  bool drawn_ = false;
  bool kept_ = false;  // the map without the mark is stored beside the framebuffer
  uint32_t keptVisit_ = 0;
  uint32_t drawnDrag_ = 0;
  Phase drawnPhase_ = Phase::None;
  int drawnCount_ = 0;
};
