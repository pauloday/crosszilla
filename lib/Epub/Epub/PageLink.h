#pragma once

#include <algorithm>
#include <cstdint>

#include "FootnoteEntry.h"

// One laid-out internal EPUB link. Coordinates are relative to the page origin;
// the reader adds its oriented margins when hit-testing the displayed page.
struct PageLink {
  char href[FOOTNOTE_HREF_LEN];
  int16_t x = 0;
  int16_t y = 0;
  int16_t width = 0;
  int16_t height = 0;

  // Zero the whole buffer: Page::serialize writes all of href, not just the string.
  PageLink() : href{} {}

  // The touch area reaches slop past the link, and further where the link is smaller than minSize.
  bool contains(const int pageX, const int pageY, const int slop, const int minSize) const {
    const int slopX = std::max(slop, (minSize - width + 1) / 2);
    const int slopY = std::max(slop, (minSize - height + 1) / 2);
    return pageX >= x - slopX && pageX < x + width + slopX && pageY >= y - slopY && pageY < y + height + slopY;
  }

  // Squared distance from the point to the link itself, 0 on it.
  int distanceSquared(const int pageX, const int pageY) const {
    const int dx = std::max({x - pageX, 0, pageX - (x + width - 1)});
    const int dy = std::max({y - pageY, 0, pageY - (y + height - 1)});
    return dx * dx + dy * dy;
  }
};
