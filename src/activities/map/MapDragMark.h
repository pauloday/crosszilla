#pragma once

#include <cstdint>
#include <mutex>

class GfxRenderer;

// What a drag of the map shows, as the map itself moves only when the finger lifts: a circle where the finger landed, and
// on release a straight arrow of dots from it to a second circle, around the finger. It
// stays until the moved map replaces it. On the moved map the circle stays around the end for a moment: the place that
// was in the first one is there now. The arrow does not follow the finger, because the quick frames that could keep up
// cannot put back the grays of the map under it. All of it is the map inverted, without lines around it.
// A pinch has the same circle under each finger. After zooming out, a dotted box shows for a moment what filled the
// screen before.
//
// The loop task moves the finger, the render task draws. Points are logical pixels.
class MapDragMark {
 public:
  // Loop task.
  void begin(int startX, int startY);
  // False when the finger is back in the circle, where there is no room for an arrow: cancel() follows.
  bool release(const GfxRenderer& renderer, int x, int y);
  void pinch(int x1, int y1, int x2, int y2);
  void cancel();
  bool following() const;  // the finger is down
  bool pinching() const;
  bool wanted() const;     // there is a mark to show
  bool expired() const;    // the circle on the moved map, or the box, has been there long enough: cancel() follows

  // Render task. The framebuffer holds the map, with nothing over it but this mark.
  uint32_t releasedDrag() const;  // the drag that has its arrow, or 0
  // False when the framebuffer has the mark already.
  bool draw(GfxRenderer& renderer);
  bool drawn() const { return drawn_; }
  // Before the framebuffer is used for something else. With `restore`, the map is back without the mark; false when it
  // has to be drawn again.
  bool erase(GfxRenderer& renderer, bool restore);
  // The map was drawn again. When it moved for this releasedDrag(), its arrow is done and the circle around its end is
  // next. A later drag stays.
  void finish(uint32_t drag);
  // After finish(), when the map was zoomed out: the box goes from corner to corner. Not over a newer mark.
  void frame(int left, int top, int right, int bottom);

 private:
  struct Point {
    int16_t x = 0;
    int16_t y = 0;
  };
  enum class Phase : uint8_t { None, Following, Released, Landed, Pinching, Framed };

  mutable std::mutex mutex_;  // the next five
  Phase phase_ = Phase::None;
  uint32_t drag_ = 0;
  Point start_;
  Point end_;
  uint32_t landedAt_ = 0;

  // Render task: what the framebuffer holds.
  bool drawn_ = false;
  bool kept_ = false;  // the map without the mark is stored beside the framebuffer
  uint32_t keptVisit_ = 0;
  uint32_t drawnDrag_ = 0;
  Phase drawnPhase_ = Phase::None;
};
