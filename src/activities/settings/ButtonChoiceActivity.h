#pragma once

#include <I18n.h>

#include <functional>
#include <string>
#include <vector>

#include "activities/UiListActivity.h"

// A full-screen list of the choices for one setting: the current one has the dot, a tap applies
// the choice and returns. The list opens on the page with the current choice.
class ButtonChoiceActivity final : public UiListActivity {
 public:
  ButtonChoiceActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, StrId title, std::vector<StrId> labels,
                       int current, std::function<void(int)> onSelect);
  // Runtime labels (font names, percentages).
  ButtonChoiceActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, StrId title,
                       std::vector<std::string> labels, int current, std::function<void(int)> onSelect);
  void onEnter() override;
  // Optional right-hand value per row (e.g. a time zone's UTC offset).
  void setValues(std::vector<std::string> rowValues) { values = std::move(rowValues); }
  // Optional trailing mark per row (e.g. the built-in font's mark).
  void setTrailingIcons(std::vector<UIIcon> rowIcons) { trailingIcons = std::move(rowIcons); }
  // Optional: rows from `index` on cannot be chosen. They sit under `heading`, muted.
  void setUnavailableFrom(const int index, const StrId heading) {
    unavailableFrom = index;
    unavailableHeading = heading;
  }

 private:
  const StrId title;
  const std::vector<std::string> labels;
  std::vector<std::string> values;
  std::vector<UIIcon> trailingIcons;
  int unavailableFrom = -1;  // -1: every row can be chosen
  StrId unavailableHeading = StrId::STR_NONE_OPT;
  const int current;
  const std::function<void(int)> onSelect;
  std::vector<freeink::ui::ListItem> items_;

  int listCount() const override { return static_cast<int>(labels.size()); }
  bool rowChosen(const int index) const override { return index == current && !unavailable(index); }
  UIIcon rowTrailingIcon(int index) const override;
  bool rowMuted(int index) const override { return unavailable(index); }
  bool unavailable(int index) const { return unavailableFrom >= 0 && index >= unavailableFrom; }
  bool rowValueMedium(int) const override { return true; }
  const char* headerTitle() const override { return I18N.get(title); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
};
