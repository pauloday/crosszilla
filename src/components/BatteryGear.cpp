#include "BatteryGear.h"

#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <numbers>

#include "components/MaskIcon.h"
#include "components/icons/gearIcon.h"
#include "components/icons/statusBarIcons.h"

namespace {
// All in panel pixels, two to a design pixel.
constexpr int GEAR = 72;
constexpr float CHAR_HEIGHT = 16.5f;       // of a digit
constexpr float CHAR_HEIGHT_FULL = 13.5f;  // of the three digits of 100
constexpr float PERCENT_SCALE = 0.8f;
constexpr int BOLT = 17;
constexpr int BOLT_RAISE = 4;  // the number, to make room for the bolt
constexpr int BOLT_Y = 15;     // the bolt's centre, below the gear's

void drawRing(const GfxRenderer& r, const int x, const int y, const int percent) {
  if (percent <= 0) return;
  if (percent >= 100) {
    drawMaskIcon(r, gear_ring_mask, GEAR_SRC, GEAR_SRC, true, x, y, GEAR, GEAR);
    return;
  }
  const auto mask = makeUniqueNoThrow<uint8_t[]>(sizeof(gear_ring_mask));
  if (!mask) {
    LOG_ERR("UI", "OOM: battery gear");
    return;
  }
  memcpy(mask.get(), gear_ring_mask, sizeof(gear_ring_mask));
  constexpr float TURN = 2 * std::numbers::pi_v<float>;
  const float used = TURN * static_cast<float>(100 - percent) / 100;
  for (int row = 0; row < GEAR_SRC; ++row) {
    for (int col = 0; col < GEAR_SRC; ++col) {
      uint8_t& bits = mask[(row * GEAR_SRC + col) / 8];
      const uint8_t bit = 0x80 >> (col & 7);
      if (bits & bit) continue;  // no ink
      const float right = static_cast<float>(col) + 0.5f - GEAR_SRC / 2;
      const float up = GEAR_SRC / 2 - (static_cast<float>(row) + 0.5f);
      float angle = atan2f(right, up);  // clockwise from the top
      if (angle < 0) angle += TURN;
      if (angle < used) bits |= bit;
    }
  }
  drawMaskIcon(r, mask.get(), GEAR_SRC, GEAR_SRC, true, x, y, GEAR, GEAR);
}

// "88%", centred on the point.
void drawNumber(const GfxRenderer& r, const int centerX, const int centerY, const int percent) {
  char digits[4];
  snprintf(digits, sizeof(digits), "%d", percent);
  const float scale = (percent == 100 ? CHAR_HEIGHT_FULL : CHAR_HEIGHT) / GEAR_CHAR_HEIGHT;
  const float percentScale = scale * PERCENT_SCALE;
  float width = gear_chars[GEAR_PERCENT].width * percentScale;
  for (const char* c = digits; *c; ++c) width += gear_chars[*c - '0'].width * scale;
  float x = centerX - width / 2;
  const float bottom = centerY + GEAR_CHAR_HEIGHT * scale / 2;
  const auto draw = [&](const GearChar& glyph, const float s) {
    const int left = static_cast<int>(lroundf(x));
    const int height = static_cast<int>(lroundf(GEAR_CHAR_HEIGHT * s));
    x += glyph.width * s;
    drawMaskIcon(r, glyph.mask, glyph.width, GEAR_CHAR_HEIGHT, true, left, static_cast<int>(lroundf(bottom)) - height,
                 static_cast<int>(lroundf(x)) - left, height);
  };
  for (const char* c = digits; *c; ++c) draw(gear_chars[*c - '0'], scale);
  draw(gear_chars[GEAR_PERCENT], percentScale);
}
}  // namespace

void drawBatteryGear(const GfxRenderer& r, const int centerX, const int centerY) {
  const int percent = std::min<int>(powerManager.getBatteryPercentage(), 100);
  const bool charging = gpio.isUsbConnected() && percent < 100;
  int x = centerX, y = centerY, w = 0, h = 0;
  r.physicalRect(x, y, w, h);
  const GfxRenderer::PhysicalScope physical(r);
  drawRing(r, x - GEAR / 2, y - GEAR / 2, percent);
  drawNumber(r, x, charging ? y - BOLT_RAISE : y, percent);
  if (charging) drawMaskArt(r, icon_bolt, STATUS_ICON_SRC, x - BOLT / 2, y + BOLT_Y - BOLT / 2, BOLT);
}
