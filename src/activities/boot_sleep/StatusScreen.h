#pragma once

#include <cstdint>

#include "components/MaskIcon.h"

class GfxRenderer;

// One 1-bit art mask (0 = ink) and its size in physical pixels.
struct StatusArt {
  const uint8_t* bits;
  int w;
  int h;
};

// Centred icon, bitmap title and one subtitle line, as in the boot, sleep and
// crash designs. `areaHeight` is the logical height the block is centred in
// (0 = the whole screen). Masks are the ones in images/ScreenArt.h, made at
// the board's UI scale. Draws black ink; the caller clears the screen first.
void drawStatusScreen(GfxRenderer& renderer, const StatusArt& icon, const StatusArt& title, const char* subtitle,
                      int areaHeight = 0);

