#include "SettingsListActivity.h"

#include <GfxRenderer.h>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;

SettingsListActivity::SettingsListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                           const SettingsSection openSection)
    : SettingsActivity("SettingsList", renderer, mappedInput, SettingsGroup::Root), openSection_(openSection) {}

void SettingsListActivity::onEnter() {
  SettingsActivity::onEnter();
  if (openSection_ != SettingsSection::End) moveSelectionTo(firstRow(openSection_));
}

void SettingsListActivity::buildScreen(UiScreen& screen) {
  const Rect safe = UITheme::getContentArea(renderer);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(QuickSettings::bottom(renderer)), 0,
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), 0});
  drawList(screen);
}

bool SettingsListActivity::handleCustomInput() {
  if (SettingsActivity::handleCustomInput()) return true;
  using Quick = QuickSettings::Result;
  const Quick quick = quick_.handleInput(mappedInput);
  if (quick == Quick::Redraw) requestUpdate();
  if (quick != Quick::None) return true;
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  Theme::LibraryHeaderLayout header;
  {
    RenderLock lock(*this);
    header = headerHits_;
  }
  navstrip::Place place;
  if (!header.placeAt(x, y, place)) return false;
  haptic_feedback::touchAction();
  app.clearTapFlash();
  if (place != navstrip::Place::Settings) activityManager.goToPlace(place);
  return true;
}

void SettingsListActivity::activateIndex(const int index) {
  quick_.save();
  SettingsActivity::activateIndex(index);
}

void SettingsListActivity::onBackButton() { onGoHome(); }

void SettingsListActivity::drawChrome() {
  const auto& metrics = UITheme::getMetrics();
  GUI.drawLibraryHeader(renderer,
                        Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/false, navstrip::Place::Settings, headerHits_, /*battery=*/true);
  quick_.draw();
}
