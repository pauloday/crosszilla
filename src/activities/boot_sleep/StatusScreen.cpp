#include "StatusScreen.h"

#include <GfxRenderer.h>

#include <cmath>

#include "components/MaskIcon.h"
#include "fontIds.h"

namespace {
void drawArt(const GfxRenderer& renderer, const StatusArt& art, const int x, const int y) {
  drawMaskIcon(renderer, art.bits, art.w, art.h, true, x, y, physicalToLogical(renderer, art.w),
               physicalToLogical(renderer, art.h));
}
}  // namespace

void drawStatusScreen(GfxRenderer& renderer, const StatusArt& icon, const StatusArt& title, const char* subtitle,
                      const int areaHeight) {
  const int pageWidth = renderer.getScreenWidth();
  const int area = areaHeight > 0 ? areaHeight : renderer.getScreenHeight();

  // Design layout: 96 icon, 16 gap, title block 77 (title 52, subtitle at +60).
  constexpr int kIcon = 96;
  constexpr int kGap = 16;
  constexpr int kBlock = 77;
  constexpr int kSubtitleY = 60;
  const int top = (area - designToLogical(renderer, kIcon + kGap + kBlock)) / 2;

  drawArt(renderer, icon, (pageWidth - physicalToLogical(renderer, icon.w)) / 2, top);
  const int titleY = top + designToLogical(renderer, kIcon + kGap);
  drawArt(renderer, title, (pageWidth - physicalToLogical(renderer, title.w)) / 2, titleY);
  renderer.drawCenteredText(UI_10_FONT_ID, titleY + designToLogical(renderer, kSubtitleY), subtitle, true,
                            EpdFontFamily::BOLD);
}
