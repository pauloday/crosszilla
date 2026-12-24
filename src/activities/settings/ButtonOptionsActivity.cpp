#include "ButtonOptionsActivity.h"

#include <BoardConfig.h>

#include <Memory.h>

#include <memory>
#include <utility>

#include "ButtonChoiceActivity.h"
#include "SettingsList.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
// Side button layout, in the order of CrossPointSettings::SIDE_BUTTON_LAYOUT.
const std::vector<StrId> kSideLayout = {StrId::STR_SIDE_PREV_NEXT, StrId::STR_SIDE_NEXT_PREV, StrId::STR_DISABLED,
                                        StrId::STR_SIDE_NEXT_NEXT, StrId::STR_SIDE_PREV_PREV};
const std::vector<StrId> kSideLayoutShort = {StrId::STR_PREV_NEXT, StrId::STR_NEXT_PREV, StrId::STR_DISABLED,
                                             StrId::STR_NEXT_NEXT, StrId::STR_PREV_PREV};
const std::vector<StrId> kLongPress = {StrId::STR_LONG_PRESS_BEHAVIOR_OFF, StrId::STR_LONG_PRESS_BEHAVIOR_SKIP,
                                       StrId::STR_LONG_PRESS_BEHAVIOR_ORIENTATION};
}  // namespace

ButtonOptionsActivity::ButtonOptionsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const Kind kind)
    : UiListActivity("ButtonOptions", renderer, mappedInput), kind(kind) {
  rebuildDefs();
}

ButtonOptionsActivity::RowDef ButtonOptionsActivity::fieldRow(const StrId title, const StrId description,
                                                              uint8_t CrossPointSettings::* const field,
                                                              std::vector<StrId> choices,
                                                              std::vector<StrId> valueLabels) {
  RowDef def;
  def.title = title;
  def.description = description;
  def.choices = std::move(choices);
  def.valueLabels = std::move(valueLabels);
  def.get = [field] { return SETTINGS.*field; };
  def.set = [field](const uint8_t value) { SETTINGS.*field = value; };
  return def;
}

// Rebuilt on every screen build: the quick-return row only shows while a power action needs it.
void ButtonOptionsActivity::rebuildDefs() {
  rowCount_ = 0;
  switch (kind) {
    case Kind::Volume:
      defs_[rowCount_++] = fieldRow(StrId::STR_SIDE_BUTTONS, StrId::STR_SIDE_BUTTONS_DESC,
                                    &CrossPointSettings::sideButtonLayout, kSideLayout, kSideLayoutShort);
      defs_[rowCount_++] = fieldRow(StrId::STR_SIDE_BTN_FOLLOW_ORIENTATION, StrId::STR_ORIENT_SIDE_BUTTONS_DESC,
                                    &CrossPointSettings::sideButtonFollowOrientation, {});
      defs_[rowCount_++] = fieldRow(StrId::STR_PAGE_TURN_LONG_PRESS, StrId::STR_PAGE_TURN_LONG_PRESS_DESC,
                                    &CrossPointSettings::longPressButtonBehavior, kLongPress);
      break;
    case Kind::Shortcut:
    case Kind::Home: {
      const bool shortcut = kind == Kind::Shortcut;
      for (int i = 0; i < 3; ++i) {
        const auto field = shortcut ? shortcut_button::FIELDS[i] : home_button::FIELDS[i];
        RowDef def;
        def.title = home_button::GESTURE_LABELS[i];
        def.choices = home_button::choiceLabels();
        def.get = [field] { return home_button::choiceIndex(field); };
        def.set = [field](const uint8_t index) { home_button::choose(field, index); };
        defs_[rowCount_++] = std::move(def);
      }
      break;
    }
    case Kind::Power: {
      const auto addEnum = [this](const SettingInfo& info) {
        RowDef def;
        def.title = info.nameId;
        def.choices = info.enumValues;
        def.get = info.valueGetter;
        def.set = info.valueSetter;
        defs_[rowCount_++] = std::move(def);
      };
      addEnum(buildShortPowerButtonSetting());
      if (CrossPointSettings::hasPowerDoubleClick()) addEnum(buildDoublePowerButtonSetting());
      defs_[rowCount_].title = StrId::STR_POWER_HOLD;  // fixed: not a setting
      defs_[rowCount_++].lockedValue = StrId::STR_POWER_HOLD_VALUE;
      break;
    }
  }
}

const char* ButtonOptionsActivity::headerTitle() const {
  switch (kind) {
    case Kind::Shortcut:
      return tr(STR_SHORTCUT_BUTTON);
    case Kind::Home:
      return tr(STR_BTN_HOME);
    case Kind::Volume:
      // The X4 Pro's pair is its left and right keys, not volume keys.
      return BoardConfig::isX4Pro() ? tr(STR_SIDE_BUTTONS) : tr(STR_VOLUME_BUTTONS);
    case Kind::Power:
      return tr(STR_POWER_BUTTON);
  }
  return nullptr;
}

UIIcon ButtonOptionsActivity::rowTrailingIcon(const int index) const {
  return defs_[index].lockedValue != StrId::STR_NONE_OPT ? UIIcon::Lock : UIIcon::None;
}

bool ButtonOptionsActivity::rowMuted(const int index) const { return defs_[index].lockedValue != StrId::STR_NONE_OPT; }

const char* ButtonOptionsActivity::valueText(const RowDef& def) const {
  if (def.lockedValue != StrId::STR_NONE_OPT) return I18N.get(def.lockedValue);
  const uint8_t value = def.get();
  if (def.choices.empty()) return I18N.get(value ? StrId::STR_STATE_ON : StrId::STR_STATE_OFF);
  const auto& labels = def.valueLabels.empty() ? def.choices : def.valueLabels;
  return I18N.get(labels[value < labels.size() ? value : 0]);
}

void ButtonOptionsActivity::activateIndex(const int index) {
  if (index < 0 || index >= rowCount_) return;
  const auto& def = defs_[index];
  if (def.lockedValue != StrId::STR_NONE_OPT) return;
  mappedInput.resetHomeButtonInput();
  app.clearTapFlash();
  nav.selected = index;
  if (def.choices.empty()) {
    def.set(def.get() ? 0 : 1);
    SETTINGS.saveToFile();
    requestUpdate();
    return;
  }
  const auto set = def.set;
  const uint8_t value = def.get();
  auto activity = makeUniqueNoThrow<ButtonChoiceActivity>(
      renderer, mappedInput, def.title, def.choices, value < def.choices.size() ? value : 0, [set](const int selected) {
        set(static_cast<uint8_t>(selected));
        SETTINGS.saveToFile();
      });
  if (!activity) {
    LOG_ERR("SET", "OOM: Button choice");
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) { requestUpdate(); });
}

void ButtonOptionsActivity::buildScreen(UiScreen& screen) {
  rebuildDefs();
  const auto& metrics = UITheme::getInstance().getMetrics();
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                static_cast<int16_t>(listBottomInset()), 0});
  fui::ListProps props;
  const bool themed = prepareThemedRows(props);
  if (!themed) screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  for (int i = 0; i < rowCount_; ++i) {
    rows_[i] = fui::ListItem{};
    rows_[i].label = I18N.get(defs_[i].title);
    rows_[i].subtitle = defs_[i].description == StrId::STR_NONE_OPT ? nullptr : I18N.get(defs_[i].description);
    // An on/off row is a toggle, as in the Settings sections.
    if (defs_[i].choices.empty() && defs_[i].lockedValue == StrId::STR_NONE_OPT && defs_[i].get) {
      GUI.setCheckboxRow(rows_[i], defs_[i].get() != 0);
    } else {
      rows_[i].value = valueText(defs_[i]);
    }
    rows_[i].actionValue = static_cast<int16_t>(i);
    rows_[i].enabled = defs_[i].lockedValue == StrId::STR_NONE_OPT;
  }
  props.items = rows_;
  props.count = static_cast<uint16_t>(rowCount_);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.valueInset = 8;
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = rowSubtitleLines();
  syncListViewport(screen, props);
  drawRows(screen, props, themed);
}
