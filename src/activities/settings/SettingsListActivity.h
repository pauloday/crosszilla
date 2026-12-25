#pragma once

#include <array>
#include <string>

#include "SettingsSection.h"
#include "activities/UiListActivity.h"
#include "components/QuickSettings.h"
#include "components/UITheme.h"

// Tools: Plugins (while the plugin system is on), then one entry per SettingsSection and one for
// audio, each opening a SettingsActivity with that group's settings. The icon strip and the quick
// settings on top, and tiles as in the reader menu. Check for updates is in the middle of the room
// under them and the version at the bottom.
class SettingsListActivity final : public UiListActivity {
  // Section opened on the first loop pass (End = none), e.g. returning to
  // Network after the Wi-Fi rows' silent restart.
  SettingsSection pendingSection;

  enum class Row : uint8_t { Plugins, Section, Audio, Update };
  static constexpr size_t MAX_ROWS = SETTINGS_SECTION_COUNT + 3;

  std::array<freeink::ui::ListItem, MAX_ROWS> rowItems_{};
  std::array<Row, MAX_ROWS> rowKinds_{};
  std::array<SettingsSection, MAX_ROWS> rowSections_{};
  int rowCount_ = 0;
  std::string pluginCount_;  // rows only
  Theme::LibraryHeaderLayout headerHits_;
  QuickSettings quick_{renderer};

  void rebuildRows();
  void countPlugins();
  void openSection(SettingsSection section);
  int rowOf(SettingsSection section) const;

  int listCount() const override { return rowCount_; }
  UIIcon rowIcon(int index) const override;
  void buildScreen(UiScreen& screen) override;
  void drawTiles(UiScreen& screen);
  void drawUpdateButton(UiScreen& screen);
  int tileColumns() const;
  int tilesHeight() const;
  bool handleCustomInput() override;
  void activateIndex(int index) override;
  void onBackButton() override;
  void drawChrome() override;

 public:
  explicit SettingsListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                SettingsSection openSection = SettingsSection::End);
  void onEnter() override;
  // The quick settings are on this screen already.
  bool handleLightPanelGesture() override { return true; }
  navstrip::Place place() const override { return navstrip::Place::Settings; }
  void loop() override;
};
