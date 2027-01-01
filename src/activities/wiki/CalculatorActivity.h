#pragma once

#include <string>

#include "activities/Activity.h"
#include "components/theme/Theme.h"
#include "util/Calculator.h"

// The calculator of the wiki's home screen: the last two sums, the one that is typed with what it comes to, and the
// keys, a grid from edge to edge.
class CalculatorActivity final : public Activity {
 public:
  // With a `sum`, as Calculator::sumIn() gives it, that one is on it with its result.
  CalculatorActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const std::string& sum = {})
      : Activity("Calculator", renderer, mappedInput) {
    calculator_.restore(sum, true);
  }

  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;

 private:
  static constexpr int BEFORE = 2;

  Rect key(int column, int row) const;
  void press(char key);
  void drawSums();
  void drawKeys();

  Calculator calculator_;
  std::string before_[BEFORE];  // "19.5 × 4 = 78", the newest last
  // Frames while someone types are quick ones; a whole one follows when it stops.
  bool quick_ = false;
  bool settle_ = false;
  uint32_t pressedAt_ = 0;
  Theme::LibraryHeaderLayout header_;
};
