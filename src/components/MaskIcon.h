#pragma once

#include <cstdint>

#include "KaftShade.h"

class GfxRenderer;

// Draws a 1-bit mask (srcW x srcH, row-major, MSB first) scaled to w x h
// logical pixels at (x, y). `inkIsZero` says which bit value is ink. Boards
// with the 16-level gray UI smooth the edges (GfxRenderer::drawMask); others,
// like the desktop preview, get a plain 50% threshold. `level` >= 0 (0 paper ..
// 15 ink) draws the ink at that gray, as a checker where there are no grays.
void drawMaskIcon(const GfxRenderer& renderer, const uint8_t* bits, int srcW, int srcH, bool inkIsZero, int x, int y,
                  int w, int h, bool black = true, int level = -1);

// A multi-tone icon: `ink` is the primary layer, `gray` and `dark` the design's
// secondary grays (#92908d, #5c5b59). Any may be null; all are bit 0 = ink masks.
struct MaskArt {
  const uint8_t* ink;
  const uint8_t* gray;
  const uint8_t* dark = nullptr;
};

// Panel gray levels of the secondary layers: Figma icon/tertiary and
// icon/secondary. The same fraction of the way from the icon's colour to its
// plate, so they also work as paper ink on black.
constexpr int MASK_SECONDARY_LEVEL = KaftShade::TERTIARY;
constexpr int MASK_DARK_LEVEL = KaftShade::SECONDARY;

// Draws the gray layers, then the ink over them. `black` false is paper ink (on a
// dark plate).
void drawMaskArt(const GfxRenderer& renderer, const MaskArt& art, int srcSize, int x, int y, int size,
                 bool black = true);

// A large 1-bit mask (bit 0 = ink) stored as raw deflate; it takes a tenth of the flash or less.
struct PackedMask {
  const uint8_t* deflated;
  uint16_t deflatedSize;
  uint16_t width, height;
};

// drawMaskIcon for a PackedMask, unpacked to the heap for the call. Draws nothing when memory is out.
void drawPackedMask(const GfxRenderer& renderer, const PackedMask& mask, int x, int y, int w, int h, int level = -1);

// Kaft's sizes are fixed in logical units, the ones the 4 Plus uses at its
// uiScale of 1.5. Each board's uiScale is set from its pixel density, so the
// same logical size measures the same in millimetres on every panel.
constexpr float KAFT_REFERENCE_UI_SCALE = 1.5f;

// 4 Plus panel pixels (screen art is exported at that size) to logical units.
int physicalToLogical(const GfxRenderer& renderer, int px);
// Kaft design pixels to logical units. One design pixel is two 4 Plus panel
// pixels (the designs are drawn at half that panel's resolution).
int designToLogical(const GfxRenderer& renderer, int px);
