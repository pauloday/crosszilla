#pragma once
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "ButtonChoiceActivity.h"
#include "activities/UiListActivity.h"

// Clock configuration under System settings: timezone, 12/24-hour format,
// home-header display, and manual NTP sync. Only reachable when
// halClock.isAvailable() — SettingsActivity gates the entry.
class ClockSettingsActivity final : public UiListActivity {
 public:
  explicit ClockSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  static constexpr int ITEM_COUNT = 5;

  void onEnter() override;

 private:
  int listCount() const override { return ITEM_COUNT; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* headerTitle() const override;
  bool rowValueMedium(int) const override { return true; }
  void openChoice(StrId title, std::vector<std::string> labels, int current, std::function<void(int)> apply);
  void startChoice();

  std::unique_ptr<ButtonChoiceActivity> choice_;

  // Row values are flash/translation strings assigned directly into rowItems_;
  // the one formatted value (the sync row's live time) lives here so its
  // pointer stays valid across the frame. Fits "HH:MM PM" + NUL.
  char syncTime_[9] = {0};
  freeink::ui::ListItem rowItems_[ITEM_COUNT]{};
};
