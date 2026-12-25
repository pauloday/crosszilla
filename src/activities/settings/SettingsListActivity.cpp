#include "SettingsListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "OtaUpdateActivity.h"
#include "SettingsActivity.h"
#include "UiFontIds.h"
#include "activities/ActivityManager.h"
#include "activities/audio/AudioSettingsActivity.h"
#include "activities/plugins/PluginCatalogActivity.h"
#include "components/FocusVisibility.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "components/theme/ReaderMenu.h"
#include "fontIds.h"
#include "util/PluginLocations.h"

namespace fui = freeink::ui;

namespace {
// Row icons, indexed by SettingsSection.
constexpr UIIcon SECTION_UI_ICONS[SETTINGS_SECTION_COUNT] = {
    UIIcon::SettingsSystem, UIIcon::SettingsDisplay, UIIcon::SettingsControls, UIIcon::SettingsLibrary,
    UIIcon::SettingsWifi,
};
// Design px.
constexpr int VERSION_BAND = 52;  // the version row at the bottom
constexpr int TILE_HEIGHT = 72;
constexpr int UPDATE_HEIGHT = 40;  // the Check for updates button, with UPDATE_PAD at its sides
constexpr int UPDATE_PAD = 16;
}  // namespace

SettingsListActivity::SettingsListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                           const SettingsSection openSection)
    : UiListActivity("SettingsList", renderer, mappedInput), pendingSection(openSection) {}

void SettingsListActivity::onEnter() {
  UiListActivity::onEnter();
  countPlugins();
  rebuildRows();
}

// One plugin directory scan; on entering and after System (where plugins are switched on or off).
void SettingsListActivity::countPlugins() { return; }

void SettingsListActivity::loop() {
  if (pendingSection != SettingsSection::End) {
    const SettingsSection section = pendingSection;
    pendingSection = SettingsSection::End;
    openSection(section);
    return;
  }
  UiListActivity::loop();
}

UIIcon SettingsListActivity::rowIcon(const int index) const {
  if (index < 0 || index >= rowCount_) return UIIcon::None;
  switch (rowKinds_[index]) {
    case Row::Plugins:
      return UIIcon::SettingsPlugins;
    case Row::Audio:
      return UIIcon::Speaker;
    case Row::Update:
      return UIIcon::None;
    case Row::Section:
      return SECTION_UI_ICONS[static_cast<size_t>(rowSections_[index])];
  }
  return UIIcon::None;
}

int SettingsListActivity::rowOf(const SettingsSection section) const {
  for (int i = 0; i < rowCount_; ++i) {
    if (rowKinds_[i] == Row::Section && rowSections_[i] == section) return i;
  }
  return 0;
}

// Rebuilds rows; call when entering and after a child returns (the UI
// language or the plugin switch may have changed).
void SettingsListActivity::rebuildRows() {
  static_assert(MAX_ROWS == SETTINGS_SECTION_COUNT + 3, "Plugins, Audio, updates and one row per section");
  rowCount_ = 0;
  const auto add = [this](const Row kind, const char* label) -> fui::ListItem& {
    const int i = rowCount_++;
    auto& item = rowItems_[i];
    item = {};
    item.label = label;
    item.actionValue = static_cast<int16_t>(i);
    rowKinds_[i] = kind;
    rowSections_[i] = SettingsSection::End;
    return item;
  };
  // There is no Home menu, so this row is the only way into Plugins.
  if (SETTINGS.pluginsEnabled) {
    auto& plugins = add(Row::Plugins, tr(STR_PLUGINS));
    plugins.value = pluginCount_.c_str();
  }
  for (size_t s = 0; s < SETTINGS_SECTION_COUNT; ++s) {
    add(Row::Section, I18N.get(SETTINGS_SECTION_TITLES[s]));
    rowSections_[rowCount_ - 1] = static_cast<SettingsSection>(s);
  }
  add(Row::Audio, tr(STR_AUDIO));
  add(Row::Update, tr(STR_CHECK_UPDATES));  // last: drawTiles() leaves it to drawUpdateButton()
}

void SettingsListActivity::buildScreen(UiScreen& screen) {
  // Tiles start under the quick settings; the version row sits at the bottom, above the bezel inset only.
  const Rect safe = UITheme::getContentArea(renderer);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(QuickSettings::bottom(renderer)), 0,
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), 0});
  const fui::Rect band = screen.takeBottom(static_cast<int16_t>(designToLogical(renderer, VERSION_BAND)));
  char version[64];
  snprintf(version, sizeof(version), "%s %s", tr(STR_VERSION), CROSSPOINT_VERSION);
  const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
  renderer.drawCenteredText(UI_10_FONT_ID, band.y + (band.height - lineH) / 2, version);
  drawTiles(screen);
  drawUpdateButton(screen);
}

// Underlined, in the middle of the room between the tiles and the version.
void SettingsListActivity::drawUpdateButton(UiScreen& screen) {
  const int index = rowCount_ - 1;
  const int pad = designToLogical(renderer, UPDATE_PAD);
  const int height = designToLogical(renderer, UPDATE_HEIGHT);
  const fui::Rect body = screen.body();
  const int top = body.y + tilesHeight();
  const fui::Rect button{static_cast<int16_t>(body.x + pad),
                         static_cast<int16_t>(top + (body.bottom() - top - height) / 2),
                         static_cast<int16_t>(body.width - 2 * pad), static_cast<int16_t>(height)};
  auto& frame = screen.frame();
  const bool selected = nav.selected == index;
  fui::State state = selected ? fui::StateSelected : fui::StateNormal;
  frame.hit(button, ACTION_ROW, static_cast<int16_t>(index), fui::InputTouch, state);
  state = frame.stateFor(ACTION_ROW, static_cast<int16_t>(index), state);
  const bool highlight = fui::hasState(state, fui::StateActive) || fui::hasState(state, fui::StateFocused) ||
                         (selected && !focusvis::hidden());
  const Rect rect{button.x, button.y, button.width, button.height};
  // Plain text like the labels of the tiles, without a plate.
  const int lineH = renderer.getLineHeight(UI_TILE_FONT_ID);
  const int width = renderer.getTextWidth(UI_TILE_FONT_ID, rowItems_[index].label, EpdFontFamily::BOLD);
  renderer.drawText(UI_TILE_FONT_ID, rect.x + (rect.width - width) / 2, rect.y + (rect.height - lineH) / 2,
                    rowItems_[index].label, true, EpdFontFamily::BOLD);
  themeUnderline(renderer, rect, width);
  if (highlight) readerFocus(renderer, rect);
}

// Three tiles across, all in one row on a landscape screen.
int SettingsListActivity::tileColumns() const {
  return renderer.getScreenWidth() > renderer.getScreenHeight() ? rowCount_ - 1 : 3;
}

int SettingsListActivity::tilesHeight() const {
  const int columns = tileColumns();
  return (rowCount_ - 1 + columns - 1) / columns * designToLogical(renderer, TILE_HEIGHT);
}

// A grid from edge to edge. All of them fit, so nothing scrolls.
void SettingsListActivity::drawTiles(UiScreen& screen) {
  const int width = renderer.getScreenWidth();
  const int tiles = rowCount_ - 1;
  const int columns = tileColumns();
  const int height = designToLogical(renderer, TILE_HEIGHT);
  const int top = screen.body().y;
  auto& frame = screen.frame();
  for (int i = 0; i < tiles; ++i) {
    const auto& item = rowItems_[i];
    const int column = i % columns;
    const int left = width * column / columns;
    const fui::Rect tile{static_cast<int16_t>(left), static_cast<int16_t>(top + i / columns * height),
                         static_cast<int16_t>(width * (column + 1) / columns - left), static_cast<int16_t>(height)};
    const bool selected = nav.selected == i;
    fui::State state = selected ? fui::StateSelected : fui::StateNormal;
    frame.hit(tile, ACTION_ROW, item.actionValue, fui::InputTouch, state);  // physical buttons stay in loop()
    state = frame.stateFor(ACTION_ROW, item.actionValue, state);
    const bool highlight = fui::hasState(state, fui::StateFocused) || fui::hasState(state, fui::StateActive) ||
                           (selected && !focusvis::hidden());
    GUI.drawMenuTile(renderer, Rect{tile.x, tile.y, tile.width, tile.height}, rowIcon(i), item.label, highlight);
  }
}

// The quick settings and the icon strip. Tiles do not scroll: a swipe up or down ends here, without a new frame.
bool SettingsListActivity::handleCustomInput() {
  using Quick = QuickSettings::Result;
  const Quick quick = quick_.handleInput(mappedInput);
  if (quick == Quick::Redraw) requestUpdate();
  if (quick != Quick::None) return true;
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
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
  const auto swipe = mappedInput.wasSwipe();
  if (swipe != MappedInputManager::SwipeDir::Up && swipe != MappedInputManager::SwipeDir::Down) return false;
  UiAppHost::routeTouch(mappedInput, false);
  return true;
}

void SettingsListActivity::activateIndex(const int index) {
  if (index < 0 || index >= rowCount_) return;
  // The next screen replaces this one; a lingering flash would gray an
  // unrelated element on return.
  app.clearTapFlash();
  quick_.save();
  nav.selected = index;
  switch (rowKinds_[index]) {
    case Row::Plugins:
      // A child of Settings too: Back on the plugin list returns here, not home.
      if (auto activity = makeUniqueNoThrow<PluginCatalogActivity>(renderer, mappedInput, /*rootMode=*/false)) {
        startActivityForResult(std::move(activity), [this](const ActivityResult&) {
          countPlugins();  // A plugin may have been uninstalled.
          rebuildRows();
          requestUpdate();
        });
      } else {
        LOG_ERR("SETTINGS", "OOM: PluginCatalogActivity");
      }
      return;
    case Row::Audio:
      if (auto activity = makeUniqueNoThrow<AudioSettingsActivity>(renderer, mappedInput)) {
        startActivityForResult(std::move(activity), [this](const ActivityResult&) { requestUpdate(); });
      } else {
        LOG_ERR("SETTINGS", "OOM: AudioSettingsActivity");
      }
      return;
    case Row::Update:
      if (auto activity = makeUniqueNoThrow<OtaUpdateActivity>(renderer, mappedInput)) {
        startActivityForResult(std::move(activity), [this](const ActivityResult&) { requestUpdate(); });
      } else {
        LOG_ERR("SETTINGS", "OOM: OtaUpdateActivity");
      }
      return;
    case Row::Section:
      openSection(rowSections_[index]);
      return;
  }
}

void SettingsListActivity::openSection(const SettingsSection section) {
  nav.selected = rowOf(section);
  auto activity = makeUniqueNoThrow<SettingsActivity>(renderer, mappedInput, section);
  if (!activity) {
    LOG_ERR("SETTINGS", "OOM: SettingsActivity");
    return;
  }
  startActivityForResult(std::move(activity), [this, section](const ActivityResult&) {
    if (section == SettingsSection::General) countPlugins();
    rebuildRows();
    nav.selected = rowOf(section);  // The Plugins row may have come or gone.
    resetUi();
    requestUpdate();
  });
}

void SettingsListActivity::onBackButton() { onGoHome(); }

void SettingsListActivity::drawChrome() {
  const auto& metrics = UITheme::getMetrics();
  GUI.drawLibraryHeader(renderer,
                        Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/false, navstrip::Place::Settings, headerHits_, /*battery=*/true);
  quick_.draw();
}
