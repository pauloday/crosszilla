#pragma once

#include <I18n.h>

#include <functional>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "HomeButtonSettings.h"
#include "activities/UiListActivity.h"

// The options of one button, opened from Settings > Controls: Shortcut, Home and the two keys right of it
// (tap, double tap, long press), Volume (side button layout, orientation) or Power (short click, double click).
// Rows show the current value; a row with choices opens a full-screen radio
// list, an on/off row flips on tap, and a locked row (what the key does and cannot change) is a note.
class ButtonOptionsActivity final : public UiListActivity {
 public:
  enum class Kind : uint8_t { Shortcut, Home, FrontLeft, FrontRight, Volume, Power };
  ButtonOptionsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Kind kind);

 private:
  static constexpr int MAX_ROWS = 3;
  // Descriptions show in full; this is well past the longest one.
  static constexpr uint8_t DESCRIPTION_LINES = 6;

  struct RowDef {
    StrId title = StrId::STR_NONE_OPT;
    StrId description = StrId::STR_NONE_OPT;
    std::vector<StrId> choices;      // radio list labels; empty for an on/off row
    std::vector<StrId> valueLabels;  // shorter labels for the row value; empty = choices
    std::function<uint8_t()> get;
    std::function<void(uint8_t)> set;
    StrId lockedValue = StrId::STR_NONE_OPT;  // set: a locked note row showing this value
  };

  const Kind kind;
  RowDef defs_[MAX_ROWS];
  int rowCount_ = 0;
  freeink::ui::ListItem rows_[MAX_ROWS]{};

  void rebuildDefs();
  static RowDef fieldRow(StrId title, StrId description, uint8_t CrossPointSettings::* field,
                         std::vector<StrId> choices, std::vector<StrId> valueLabels = {});

  int listCount() const override { return rowCount_; }
  UIIcon rowTrailingIcon(int index) const override;
  bool rowMuted(int index) const override;
  bool rowValueMedium(int) const override { return true; }
  uint8_t rowSubtitleLines() const override { return DESCRIPTION_LINES; }
  const char* headerTitle() const override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  const char* valueText(const RowDef& def) const;
};
