#include "ButtonMappingActivity.h"

#include <BoardConfig.h>
#include <Logging.h>
#include <Memory.h>

#include "SettingsList.h"

#include <memory>
#include <utility>

#include "CrossPointSettings.h"
#include "ButtonOptionsActivity.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

namespace {
// Appends `label` to a comma-separated list of actions: the first word capitalised, the rest in lower case
// (only a leading capital that is followed by a lower-case letter, so "KOReader sync" stays as it is).
void addAction(std::string& list, const char* label) {
  std::string text = label;
  if (!list.empty()) {
    if (text.size() > 1 && text[0] >= 'A' && text[0] <= 'Z' && text[1] >= 'a' && text[1] <= 'z') text[0] += 'a' - 'A';
    list += ", ";
  }
  list += text;
}

// Every gesture of a Home-style key that has an action, in order tap, double tap, long press.
std::string gestureActions(uint8_t CrossPointSettings::* const* fields) {
  std::string list;
  for (int i = 0; i < 3; ++i) {
    const auto& choice = home_button::CHOICES[home_button::choiceIndex(fields[i])];
    if (choice.action != HomeButtonAction::Ignore) addAction(list, I18N.get(choice.label));
  }
  return list.empty() ? std::string(I18N.get(StrId::STR_NONE_OPT)) : list;
}

// Power: short click then double click; holding to turn off is fixed and left out.
std::string powerActions() {
  std::string list;
  const auto add = [&list](const uint8_t stored, const std::vector<ShortPowerButtonOption>& options) {
    if (stored == CrossPointSettings::IGNORE) return;
    for (const auto& option : options) {
      if (option.value == stored) addAction(list, I18N.get(option.label));
    }
  };
  add(SETTINGS.shortPwrBtn, powerButtonOptions());
  if (CrossPointSettings::hasPowerDoubleClick()) add(SETTINGS.doublePwrBtn, powerButtonOptions());
  return list.empty() ? std::string(I18N.get(StrId::STR_NONE_OPT)) : list;
}

// The side keys' layout only changes page turning in the reader; menus always use up/down.
StrId volumeValue() {
  switch (SETTINGS.sideButtonLayout) {
    case CrossPointSettings::NEXT_PREV:
      return StrId::STR_VOLUME_NEXT_PREV;
    case CrossPointSettings::SIDE_BUTTONS_DISABLED:
      return StrId::STR_VOLUME_MENUS_ONLY;
    case CrossPointSettings::NEXT_NEXT:
      return StrId::STR_VOLUME_NEXT_NEXT;
    case CrossPointSettings::PREV_PREV:
      return StrId::STR_VOLUME_PREV_PREV;
    default:
      return StrId::STR_VOLUME_PREV_NEXT;
  }
}

// One side key of a pair (X4 Pro: the left key is up, the right key down): its page turn in the
// reader for the current layout, then its direction in menus.
StrId sideKeyValue(const bool upper) {
  bool next;
  switch (SETTINGS.sideButtonLayout) {
    case CrossPointSettings::SIDE_BUTTONS_DISABLED:
      return upper ? StrId::STR_SIDE_KEY_UP : StrId::STR_SIDE_KEY_DOWN;
    case CrossPointSettings::NEXT_PREV:
      next = upper;
      break;
    case CrossPointSettings::NEXT_NEXT:
      next = true;
      break;
    case CrossPointSettings::PREV_PREV:
      next = false;
      break;
    default:
      next = !upper;
      break;
  }
  if (upper) return next ? StrId::STR_SIDE_KEY_NEXT_UP : StrId::STR_SIDE_KEY_PREV_UP;
  return next ? StrId::STR_SIDE_KEY_NEXT_DOWN : StrId::STR_SIDE_KEY_PREV_DOWN;
}
}  // namespace

ButtonMappingActivity::ButtonMappingActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("ButtonMapping", renderer, mappedInput) {
  // The numbers follow the device drawing. 4 Plus: 1 shortcut, 2 volume, 3 power, 4 home.
  // X4 Pro: 1 power, 2 left, 3 right, 4 home.
  if (BoardConfig::isX4Pro()) {
    buttons_[rowCount_++] = Button::Power;
    buttons_[rowCount_++] = Button::Left;
    buttons_[rowCount_++] = Button::Right;
  } else {
    if (BoardConfig::isMetalioEInk4Plus()) buttons_[rowCount_++] = Button::Shortcut;
    buttons_[rowCount_++] = Button::Volume;
    buttons_[rowCount_++] = Button::Power;
  }
  if (BoardConfig::hasHomeKey()) buttons_[rowCount_++] = Button::Home;
}

int ButtonMappingActivity::buttonCount() {
  const int keys = BoardConfig::isX4Pro() ? 3 : (BoardConfig::isMetalioEInk4Plus() ? 1 : 0) + 2;
  return keys + (BoardConfig::hasHomeKey() ? 1 : 0);
}

UIIcon ButtonMappingActivity::badge(const Button button) {
  switch (button) {
    case Button::Shortcut:
      return UIIcon::Badge1;
    case Button::Volume:
    case Button::Left:
      return UIIcon::Badge2;
    case Button::Power:
      return BoardConfig::isX4Pro() ? UIIcon::Badge1 : UIIcon::Badge3;
    case Button::Right:
      return UIIcon::Badge3;
    case Button::Home:
      return UIIcon::Badge4;
  }
  return UIIcon::None;
}

// Values follow the settings, so rows are rebuilt on every build (render task, under the lock).
void ButtonMappingActivity::rebuildRows() {
  for (int i = 0; i < rowCount_; ++i) {
    auto& item = rows_[i];
    item = fui::ListItem{};
    item.actionValue = static_cast<int16_t>(i);
    switch (buttons_[i]) {
      case Button::Shortcut:
        item.label = tr(STR_BTN_SHORTCUT);
        values_[i] = gestureActions(shortcut_button::FIELDS);
        break;
      case Button::Volume:
        item.label = tr(STR_BTN_VOLUME);
        values_[i] = I18N.get(volumeValue());
        break;
      case Button::Power:
        item.label = tr(STR_BTN_POWER);
        values_[i] = powerActions();
        break;
      case Button::Home:
        item.label = tr(STR_BTN_HOME);
        values_[i] = gestureActions(home_button::FIELDS);
        break;
      case Button::Left:
        item.label = tr(STR_BTN_LEFT);
        values_[i] = I18N.get(sideKeyValue(true));
        break;
      case Button::Right:
        item.label = tr(STR_BTN_RIGHT);
        values_[i] = I18N.get(sideKeyValue(false));
        break;
    }
    item.value = values_[i].c_str();
  }
}

void ButtonMappingActivity::activateIndex(const int index) {
  if (index < 0 || index >= rowCount_) return;
  app.clearTapFlash();
  nav.selected = index;
  std::unique_ptr<Activity> activity;
  switch (buttons_[index]) {
    case Button::Shortcut:
      activity = makeUniqueNoThrow<ButtonOptionsActivity>(renderer, mappedInput, ButtonOptionsActivity::Kind::Shortcut);
      break;
    case Button::Home:
      activity = makeUniqueNoThrow<ButtonOptionsActivity>(renderer, mappedInput, ButtonOptionsActivity::Kind::Home);
      break;
    case Button::Volume:
    case Button::Left:
    case Button::Right:
      activity = makeUniqueNoThrow<ButtonOptionsActivity>(renderer, mappedInput, ButtonOptionsActivity::Kind::Volume);
      break;
    case Button::Power:
      activity = makeUniqueNoThrow<ButtonOptionsActivity>(renderer, mappedInput, ButtonOptionsActivity::Kind::Power);
      break;
  }
  if (!activity) {
    LOG_ERR("SET", "OOM: Button mapping child");
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) { requestUpdate(); });
}

void ButtonMappingActivity::buildScreen(UiScreen& screen) {
  rebuildRows();
  const auto& metrics = UITheme::getInstance().getMetrics();
  // The rows end flush at the bottom, above only the bezel inset (the design has no hint bar).
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, false, false);
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                  static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), 0});
  // The rows sit at the bottom as in the design; the drawing and its divider take the space above them.
  if (GUI.hasRowList() && (BoardConfig::isMetalioEInk4Plus() || BoardConfig::isX4Pro())) {
    // The last row has no line under it, so it is one divider shorter.
    const int rows = rowCount_ * GUI.rowListMinHeight(renderer) - designToLogical(renderer, 1);
    const int art = screen.body().height - rows;
    if (art > 0) {
      const fui::Rect band = screen.takeTop(static_cast<int16_t>(art));
      GUI.drawButtonDevice(renderer, Rect{band.x, band.y, band.width, band.height});
    }
  }
  fui::ListProps props;
  const bool themed = prepareThemedRows(props);
  props.items = rows_;
  props.count = static_cast<uint16_t>(rowCount_);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.valueInset = 8;
  props.labelText = screen.theme().smallText;
  props.labelText.maxLines = 2;
  syncListViewport(screen, props);
  drawRows(screen, props, themed);
}
