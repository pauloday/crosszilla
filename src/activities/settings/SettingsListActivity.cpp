#include "SettingsListActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "SettingsActivity.h"
#include "activities/ActivityManager.h"
#include "activities/audio/AudioSettingsActivity.h"
#include "activities/plugins/PluginCatalogActivity.h"
#include "components/FocusVisibility.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"
#include "util/PluginLocations.h"

namespace fui = freeink::ui;

namespace {
constexpr int16_t ICON_SIZE = 32;
// Fallback list icons (themes without designed rows), indexed by SettingsSection.
constexpr const freeink::Icon* SECTION_ICONS[SETTINGS_SECTION_COUNT] = {
    &icon_settings_32, &icon_smartphone_32, &icon_pointer_32, &icon_library_32, &icon_wifi_32,
};
// Designed row icons, indexed by SettingsSection.
constexpr UIIcon SECTION_UI_ICONS[SETTINGS_SECTION_COUNT] = {
    UIIcon::SettingsSystem, UIIcon::SettingsDisplay, UIIcon::SettingsControls, UIIcon::SettingsLibrary,
    UIIcon::SettingsWifi,
};
// Design px.
constexpr int VERSION_BAND = 52;  // the version row at the bottom
constexpr int TILE_HEIGHT = 72;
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
void SettingsListActivity::countPlugins() {
  if (GUI.hasRowList()) return;
  pluginCount_ = std::to_string(PluginLocations::scanPlugins().size());
}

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
  static_assert(MAX_ROWS == SETTINGS_SECTION_COUNT + 2, "Plugins, Audio and one row per section");
  rowCount_ = 0;
  const auto add = [this](const Row kind, const char* label, const freeink::Icon& icon) -> fui::ListItem& {
    const int i = rowCount_++;
    auto& item = rowItems_[i];
    item = {};
    item.label = label;
    item.icon = fui::bitmapFromIcon(icon);
    item.actionValue = static_cast<int16_t>(i);
    rowKinds_[i] = kind;
    rowSections_[i] = SettingsSection::End;
    return item;
  };
  // Kaft has no Home menu, so this row is the only way into Plugins.
  if (SETTINGS.pluginsEnabled) {
    auto& plugins = add(Row::Plugins, tr(STR_PLUGINS), icon_blocks_32);
    plugins.value = pluginCount_.c_str();
  }
  for (size_t s = 0; s < SETTINGS_SECTION_COUNT; ++s) {
    add(Row::Section, I18N.get(SETTINGS_SECTION_TITLES[s]), *SECTION_ICONS[s]);
    rowSections_[rowCount_ - 1] = static_cast<SettingsSection>(s);
  }
#if CROSSFADE_AUDIO
  add(Row::Audio, tr(STR_AUDIO), icon_settings_32);
#endif
}

void SettingsListActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  if (GUI.hasRowList()) {
    // Tiles start under the quick settings; the version row sits at the bottom, above the bezel inset only.
    const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, false, false);
    screen.setContentMarginFromScreen(
        fui::Insets{static_cast<int16_t>(QuickSettings::bottom(renderer)), 0,
                    static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), 0});
    const fui::Rect band = screen.takeBottom(static_cast<int16_t>(designToLogical(renderer, VERSION_BAND)));
    char version[64];
    snprintf(version, sizeof(version), "%s %s", tr(STR_VERSION), CROSSPOINT_VERSION);
    const int lineH = renderer.getLineHeight(UI_10_FONT_ID);
    renderer.drawCenteredText(UI_10_FONT_ID, band.y + (band.height - lineH) / 2, version);
    drawTiles(screen);
    return;
  }
  // Content below the GUI.drawHeader band, above the button hints.
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                static_cast<int16_t>(listBottomInset()), 0});
  screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  // Rows are as tall as a label plus a small second line, giving the icons air.
  const auto& theme = screen.theme();
  const int16_t textHeight = static_cast<int16_t>(screen.target().lineHeight(theme.bodyText.font) +
                                                  screen.target().lineHeight(theme.smallText.font));
  const int16_t paddingY = mappedInput.hasTouch() ? theme.listTouchRowPaddingY : theme.listRowPaddingY;
  fui::ListProps props;
  props.rowHeight = static_cast<int16_t>(std::max<int16_t>(textHeight, ICON_SIZE) + 2 * paddingY);
  props.items = rowItems_.data();
  props.count = static_cast<uint16_t>(rowCount_);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  syncListViewport(screen, props);
  screen.list(props);
}

// A grid from edge to edge: three cells across, one row on a landscape screen. All of them fit, so nothing scrolls.
void SettingsListActivity::drawTiles(UiScreen& screen) {
  const int width = renderer.getScreenWidth();
  const int columns = width > renderer.getScreenHeight() ? rowCount_ : 3;
  const int height = designToLogical(renderer, TILE_HEIGHT);
  const int top = screen.body().y;
  auto& frame = screen.frame();
  for (int i = 0; i < rowCount_; ++i) {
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
  if (!GUI.hasRowList()) return false;
  using Quick = QuickSettings::Result;
  const Quick quick = quick_.handleInput(mappedInput);
  if (quick == Quick::Redraw) requestUpdate();
  if (QuickSettings::opensScreen(quick)) {
    QuickSettings::openScreen(*this, quick, renderer, mappedInput, [this] { requestUpdate(); });
  }
  if (quick != Quick::None) return true;
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    BaseTheme::LibraryHeaderLayout header;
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
#if CROSSFADE_AUDIO
      if (auto activity = makeUniqueNoThrow<AudioSettingsActivity>(renderer, mappedInput)) {
        startActivityForResult(std::move(activity), [this](const ActivityResult&) { requestUpdate(); });
      } else {
        LOG_ERR("SETTINGS", "OOM: AudioSettingsActivity");
      }
#endif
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
    // A theme change inside the section must restyle this screen too.
    resetUi();
    requestUpdate();
  });
}

void SettingsListActivity::onBackButton() { onGoHome(); }

void SettingsListActivity::drawChrome() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  if (GUI.hasLibraryHeader()) {
    GUI.drawLibraryHeader(renderer,
                          Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)},
                          nullptr, /*divider=*/false, navstrip::Place::Settings, headerHits_);
    quick_.draw();
    return;
  }
  // Without the designed rows the version rides in the header's trailing label, as before.
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                 tr(STR_SETTINGS_TITLE), GUI.hasRowList() ? nullptr : CROSSPOINT_VERSION, headerBackButton());
}
