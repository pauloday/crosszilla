#include "MaskIcon.h"

#include <GfxRenderer.h>
#include <InflateStream.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>

void drawMaskIcon(const GfxRenderer& renderer, const uint8_t* bits, const int srcW, const int srcH,
                  const bool inkIsZero, const int x, const int y, const int w, const int h, const bool black,
                  const int level) {
  renderer.drawMask(bits, srcW, srcH, inkIsZero, x, y, w, h, black, level);
}

void drawMaskArt(const GfxRenderer& renderer, const MaskArt& art, const int srcSize, const int x, const int y,
                 const int size, const bool black) {
  if (art.gray) drawMaskIcon(renderer, art.gray, srcSize, srcSize, true, x, y, size, size, black, MASK_SECONDARY_LEVEL);
  if (art.dark) drawMaskIcon(renderer, art.dark, srcSize, srcSize, true, x, y, size, size, black, MASK_DARK_LEVEL);
  if (art.ink) drawMaskIcon(renderer, art.ink, srcSize, srcSize, true, x, y, size, size, black);
}

void drawPackedMask(const GfxRenderer& renderer, const PackedMask& mask, const int x, const int y, const int w,
                    const int h, const int level) {
  const size_t size = static_cast<size_t>((mask.width + 7) / 8) * mask.height;
  const auto bits = makeUniqueNoThrow<uint8_t[]>(size);
  InflateStream inflate;
  if (!bits || !inflate.init(false)) {
    LOG_ERR("UI", "OOM: %u byte mask", static_cast<unsigned>(size));
    return;
  }
  inflate.setSource(mask.deflated, mask.deflatedSize);
  if (!inflate.read(bits.get(), size)) {
    LOG_ERR("UI", "Unpacking a mask failed");
    return;
  }
  drawMaskIcon(renderer, bits.get(), mask.width, mask.height, true, x, y, w, h, true, level);
}

int physicalToLogical(const GfxRenderer&, const int px) {
  return static_cast<int>(lroundf(static_cast<float>(px) / REFERENCE_UI_SCALE));
}

int designToLogical(const GfxRenderer& renderer, const int px) { return physicalToLogical(renderer, px * 2); }
