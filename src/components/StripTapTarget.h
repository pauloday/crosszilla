#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>

#include "components/NavStrip.h"
#include "components/themes/BaseTheme.h"

// Tap rects of the icon strip above a title row, which ActivityManager routes for every such screen (like
// HeaderBackTapTarget.h). The screens the strip leads to and the menus over content route their own.
// Written while drawing and read by the loop task: at worst one tap goes wrong on a row that is being redrawn.
namespace StripTapTarget {
inline Rect place[navstrip::COUNT];
inline uint32_t page = 0;  // GfxRenderer::inkResetCount() when the strip was drawn

inline void clear() {
  for (Rect& rect : place) rect = Rect();
}

inline void set(const Rect (&places)[navstrip::COUNT], const uint32_t newPage) {
  std::copy(std::begin(places), std::end(places), std::begin(place));
  page = newPage;
}

// After a render: a page cleared since the strip was drawn no longer shows it.
inline void dropStale(const uint32_t currentPage) {
  if (page != currentPage) clear();
}

inline bool hit(const int x, const int y, navstrip::Place& tapped) {
  for (int i = 0; i < navstrip::COUNT; ++i) {
    const Rect& r = place[i];
    if (r.width <= 0 || x < r.x || x >= r.x + r.width || y < r.y || y >= r.y + r.height) continue;
    tapped = static_cast<navstrip::Place>(i);
    return true;
  }
  return false;
}
}  // namespace StripTapTarget
