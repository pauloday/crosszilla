#pragma once

#include "SettingsActivity.h"
#include "SettingsSection.h"
#include "components/QuickSettings.h"
#include "components/UITheme.h"

// Tools: the icon strip and the quick settings, a button for each SettingsSection, and under them every setting in one
// list. A button scrolls the list to its section; the dot is over the section that the list is in.
class SettingsListActivity final : public SettingsActivity {
  static constexpr freeink::ui::ActionId ACTION_SECTION = ACTION_USER;

  // Section to scroll to in the next frame (End = none), e.g. returning to Network after the Wi-Fi rows' silent
  // restart. Render lock.
  SettingsSection jumpTo_;
  // The section of the last jump and where the list stopped: the last sections are too short to reach the top.
  SettingsSection jumped_ = SettingsSection::End;
  int jumpedTop_ = -1;
  Theme::LibraryHeaderLayout headerHits_;
  QuickSettings quick_{renderer};

  void drawSections(UiScreen& screen, const freeink::ui::Rect& area, SettingsSection current);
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
