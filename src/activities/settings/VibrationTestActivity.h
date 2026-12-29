#pragma once

#include "activities/UiListActivity.h"

// Test build only: one row for each length of a single vibration at full drive. A tap on a row plays that length and
// nothing else: every other vibration is off while this screen is open.
class VibrationTestActivity final : public UiListActivity {
 public:
  VibrationTestActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : UiListActivity("VibrationTest", renderer, mappedInput) {}

  static constexpr uint8_t LENGTHS_MS[] = {1, 5, 8, 10, 12, 15, 20, 25};
  static constexpr int ITEM_COUNT = sizeof(LENGTHS_MS);

  void onEnter() override;
  void onExit() override;

 private:
  int listCount() const override { return ITEM_COUNT; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override { return "Vibration test"; }

  char labels_[ITEM_COUNT][8]{};
  freeink::ui::ListItem rowItems_[ITEM_COUNT]{};
};
