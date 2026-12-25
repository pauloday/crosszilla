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
                         const fui::ActionId searchAction) {
  const auto& metrics = UITheme::getMetrics();
  const bool search = searchAction != fui::NO_ACTION;
  Rect searchHit;
  GUI.drawSearchHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, title,
                       search, searchHit);
  if (search && searchHit.width > 0) {
    screen.frame().hit(fui::Rect{fui::clampI16(searchHit.x), fui::clampI16(searchHit.y), fui::clampI16(searchHit.width),
                                 fui::clampI16(searchHit.height)},
                       searchAction, 0, fui::InputTouch);
  }
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing), 0, 0, 0});
}
