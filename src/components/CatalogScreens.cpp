#include "CatalogScreens.h"

#include <FreeInkUIIcon.h>
#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <I18n.h>

#include "HeaderBackTapTarget.h"
#include "UITheme.h"

namespace fui = freeink::ui;

fui::Insets catalogContentMargin() {
  const auto& metrics = UITheme::getMetrics();
  return {static_cast<int16_t>(metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing), 0, 0, 0};
}

void catalogScreenHeader(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const char* title,
                         const MaskArt* const icon, const fui::ActionId action) {
  const auto& metrics = UITheme::getMetrics();
  if (icon) {
    GUI.drawActionHeader(renderer, title, {icon});
  } else {
    GUI.drawActionHeader(renderer, title, {});
  }
  if (action != fui::NO_ACTION) {
    const Rect hit = headerActionRect(renderer);
    screen.frame().hit(
        fui::Rect{fui::clampI16(hit.x), fui::clampI16(hit.y), fui::clampI16(hit.width), fui::clampI16(hit.height)},
        action, 0, fui::InputTouch);
  }
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing), 0, 0, 0});
}
