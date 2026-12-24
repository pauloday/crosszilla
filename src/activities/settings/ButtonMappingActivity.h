#pragma once

#include <string>

#include "HomeButtonSettings.h"
#include "activities/UiListActivity.h"

// Settings > Controls > Button mapping: the device drawing with a numbered badge on each
// button, then one row per button with its current action. A row opens that button's options.
class ButtonMappingActivity final : public UiListActivity {
 public:
  ButtonMappingActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);
  // Rows this board shows, one per button (the "N options" value in Controls).
  static int buttonCount();

 private:
  // Left and Right are the X4 Pro's two side keys: one setting, shown per key.
  enum class Button : uint8_t { Shortcut, Volume, Power, Home, Left, Right };
  static constexpr int MAX_ROWS = 4;

  freeink::ui::ListItem rows_[MAX_ROWS]{};
  std::string values_[MAX_ROWS];
  Button buttons_[MAX_ROWS]{};
  int rowCount_ = 0;

  void rebuildRows();
  static UIIcon badge(Button button);

  int listCount() const override { return rowCount_; }
  UIIcon rowIcon(int index) const override { return badge(buttons_[index]); }
  bool lastRowDivider() const override { return false; }
  const char* headerTitle() const override { return tr(STR_BUTTON_MAPPING); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
};
