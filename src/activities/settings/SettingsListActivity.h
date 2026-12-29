#pragma once

#include "SettingsActivity.h"
#include "SettingsSection.h"
#include "components/QuickSettings.h"
#include "components/UITheme.h"

// Tools: the icon strip and the quick settings, and under them the settings, each SettingsSection on pages of its own.
// The page line has the icons of the sections.
class SettingsListActivity final : public SettingsActivity {
  // The section to open first (End = none), e.g. returning to Network after the Wi-Fi rows' silent restart.
  const SettingsSection openSection_;
  Theme::LibraryHeaderLayout headerHits_;
  QuickSettings quick_{renderer};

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
