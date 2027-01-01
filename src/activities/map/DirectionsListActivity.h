#pragma once

#include <string>
#include <vector>

#include "activities/UiListActivity.h"
#include "components/OptionPopup.h"
#include "directions/SavedTrips.h"

// The directions on the card (directions::list() has their order). A tap opens them, a long press offers to delete them.
class DirectionsListActivity final : public UiListActivity {
 public:
  DirectionsListActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : UiListActivity("DirectionsList", renderer, mappedInput, /*wantsTouchLongPress=*/true) {}

  void onEnter() override;
  void render(RenderLock&&) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  navstrip::Place place() const override { return navstrip::Place::Map; }

 protected:
  int listCount() const override { return static_cast<int>(trips_.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  std::string rowKey(int index) const override { return trips_[index].file; }
  UIIcon rowIcon(int index) const override;
  uint8_t rowSubtitleLines() const override { return 1; }
  bool handleCustomInput() override;
  const char* headerTitle() const override;
  bool headerBattery() const override { return true; }

 private:
  void read();

  std::vector<directions::Saved> trips_;  // changed with the render lock held
  std::vector<std::string> details_;
  std::vector<freeink::ui::ListItem> items_;
  OptionPopup popup_;
};
