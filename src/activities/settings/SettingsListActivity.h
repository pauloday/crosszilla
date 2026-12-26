#pragma once

#include "SettingsActivity.h"
#include "SettingsSection.h"
#include "components/QuickSettings.h"
#include "components/UITheme.h"

// Tools: the icon strip and the quick settings, a button for each SettingsSection, and under them every setting in one
// list. A button scrolls the list to its section.
class SettingsListActivity final : public SettingsActivity {
  static constexpr freeink::ui::ActionId ACTION_SECTION = ACTION_USER;

  // Section to scroll to in the next frame (End = none), e.g. returning to Network after the Wi-Fi rows' silent
  // restart. Render lock.
  SettingsSection jumpTo_;
  Theme::LibraryHeaderLayout headerHits_;
  QuickSettings quick_{renderer};

  void drawSections(UiScreen& screen, const freeink::ui::Rect& area);
  void openSection(int index);

  void buildScreen(UiScreen& screen) override;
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
};
