#include "SettingsListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <utility>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;

namespace {
constexpr int SECTION_HEIGHT = 48;  // design px, of a row of section buttons
}  // namespace

SettingsListActivity::SettingsListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                           const SettingsSection openSection)
    : SettingsActivity("SettingsList", renderer, mappedInput, SettingsGroup::Root), jumpTo_(openSection) {}

void SettingsListActivity::onEnter() {
  SettingsActivity::onEnter();
  app.on(
      ACTION_SECTION,
      [](const fui::ActionEvent& event, void* user) { static_cast<SettingsListActivity*>(user)->openSection(event.value); },
      this);
}

void SettingsListActivity::openSection(const int index) {
  if (index < 0 || index >= static_cast<int>(SETTINGS_SECTION_COUNT)) return;
  app.clearTapFlash();
  {
    RenderLock lock(*this);
    jumpTo_ = static_cast<SettingsSection>(index);
    nav.selected = firstRow(jumpTo_);  // the page keys go on from there
  }
  requestUpdate();
}

void SettingsListActivity::buildScreen(UiScreen& screen) {
  const Rect safe = UITheme::getContentArea(renderer);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(QuickSettings::bottom(renderer)), 0,
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), 0});
  // Three across, all in one row on a landscape screen.
  const bool wide = renderer.getScreenWidth() > renderer.getScreenHeight();
  const fui::Rect sections =
      screen.takeTop(static_cast<int16_t>((wide ? 1 : 2) * designToLogical(renderer, SECTION_HEIGHT)));
  const SettingsSection jump = std::exchange(jumpTo_, SettingsSection::End);
  drawList(screen, jump == SettingsSection::End ? -1 : firstRow(jump));
  if (jump != SettingsSection::End) {
    jumped_ = jump;
    jumpedTop_ = nav.top;
  }
  drawSections(screen, sections, nav.top == jumpedTop_ ? jumped_ : sectionOfRow(nav.top));
}

void SettingsListActivity::drawSections(UiScreen& screen, const fui::Rect& area, const SettingsSection current) {
  const int count = static_cast<int>(SETTINGS_SECTION_COUNT);
  const int height = designToLogical(renderer, SECTION_HEIGHT);
  const int columns = count / (area.height / height);
  for (int i = 0; i < count; ++i) {
    const auto section = static_cast<SettingsSection>(i);
    const int column = i % columns;
    const int left = area.x + area.width * column / columns;
    const Rect cell{left, area.y + i / columns * height, area.x + area.width * (column + 1) / columns - left, height};
    screen.frame().hit(fui::Rect{static_cast<int16_t>(cell.x), static_cast<int16_t>(cell.y),
                                 static_cast<int16_t>(cell.width), static_cast<int16_t>(cell.height)},
                       ACTION_SECTION, static_cast<int16_t>(i), fui::InputTouch, fui::StateNormal);
    GUI.drawSectionButton(renderer, cell, sectionIcon(section), I18N.get(SETTINGS_SECTION_TITLES[i]),
                          section == current);
  }
  const int line = designToLogical(renderer, 1);
  themeDottedHLine(renderer, area.x, area.y + area.height - line, area.width, line);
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
