#pragma once

#include <HalMemory.h>

#include <cstdint>
#include <mutex>

#include "components/theme/Theme.h"

class GfxRenderer;

// What a drag of the map shows, as the map itself moves only when the finger lifts: a circle where the finger landed, and
// on release a straight arrow from it to a second circle, around the finger. It stays until the moved map replaces it. On the moved map the circle stays around the end for a moment: the place that
// was in the first one is there now. That arrow does not follow the finger, because the quick frames that could keep up
// cannot put back the grays of the map under it. All of it is gray dots.
// Until then an arrow head goes around the outside of the first circle, on the side of the finger. The map has no grays
// in the ring that it goes through.
// A pinch has the same circle and arrow for each finger. After zooming out, a dotted box shows for a moment what filled the
// screen before. After a pinch that zoomed in, its circles are there for a moment, enlarged and moved with the map.
//
// The loop task moves the finger, the render task draws. Points are logical pixels.
class MapDragMark {
 public:
  // Loop task.
  void begin(int startX, int startY);
  // False when the finger is back in the circle, where there is no room for an arrow: cancel() follows.
  bool release(const GfxRenderer& renderer, int x, int y);
  // After begin() the first circle may stay, with its arrow.
  void pinch(int x1, int y1, int x2, int y2);
  // Where the finger of the first (0) or second (1) circle is. True when its arrow has to turn: ask for a frame.
  bool follow(int finger, int x, int y);
  void cancel();
  // Before the cancel() of a pinch that zooms in: grow() needs its circles.
  void keepPinch();
  bool following() const;  // the finger is down
  bool pinching() const;
  bool wanted() const;     // there is a mark to show
  bool expired() const;    // what passing() names has been there long enough: cancel() follows

  // Render task. The framebuffer holds the map, with nothing over it but this mark.
  uint32_t releasedDrag() const;  // the drag that has its arrow, or 0
  // False when the framebuffer has the mark already.
  bool draw(GfxRenderer& renderer);
  bool drawn() const { return drawn_; }
  // Turns the arrow heads around the circles that are drawn already, and shows them.
  void turn(GfxRenderer& renderer);
  // Before the framebuffer is used for something else. With `restore`, the map is back without the mark; false when it
  // has to be drawn again.
  bool erase(GfxRenderer& renderer, bool restore);
  // The map was drawn again. When it moved for this releasedDrag(), its arrow is done and the circle around its end is
  // next. A later drag stays.
  void finish(uint32_t drag);
  // After finish(), when the map was zoomed out: the box goes from corner to corner. Not over a newer mark.
  void frame(int left, int top, int right, int bottom);
  // The same for keepPinch(), when the map was zoomed in: its circles where the map under them is now, and as much
  // larger. The point `from` of the old map is at `to`. The screen of the map ends at `bottom`.
  void grow(int fromX, int fromY, int toX, int toY, float scale, int bottom);
  void forgetPinch();

 private:
  struct Point {
    int16_t x = 0;
    int16_t y = 0;
  };
  struct Aim {
    bool shown = false;
    float angle = 0;  // clockwise from the right
    bool operator==(const Aim& other) const { return shown == other.shown && angle == other.angle; }
  };
  // The arrow head outside a circle, and what it covers.
  struct Needle {
    HalMemory::PsramBuffer under;
    size_t bytes = 0;
    Rect rect;  // panel pixels
    Aim drawn;
    bool save(const GfxRenderer& renderer, const Rect& square);
  };
  template <class P>
  void drawNeedles(const P& pen);

  enum class Phase : uint8_t { None, Following, Released, Landed, Pinching, Framed, Grown };
  // On the new map for a moment: the circle after a drag, the box after zooming out, the circles after zooming in.
  bool passing() const { return phase_ == Phase::Landed || phase_ == Phase::Framed || phase_ == Phase::Grown; }

  mutable std::mutex mutex_;  // everything down to landedAt_
  Phase phase_ = Phase::None;
  uint32_t drag_ = 0;
  Point start_;
  Point end_;
  Aim aim_[2];  // of the circles at start_ and end_
  bool pinchKept_ = false;
  Point pinched_[2];
  float growth_ = 1.0f;
  int bottom_ = 0;
  uint32_t landedAt_ = 0;

  // Render task: what the framebuffer holds.
  bool drawn_ = false;
  bool kept_ = false;  // the map without the mark is stored beside the framebuffer
  uint32_t keptVisit_ = 0;
  uint32_t drawnDrag_ = 0;
  Phase drawnPhase_ = Phase::None;
  Needle needles_[2];
};
