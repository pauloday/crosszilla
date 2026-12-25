#include "ButtonMapping.h"

#include <span>
#include <vector>

#include "CrossPointSettings.h"
#include "HomeButtonSettings.h"
#include "SettingsList.h"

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
std::string gestureActions(uint8_t CrossPointSettings::* const* fields,
                           const std::span<const home_button::Choice> choices = home_button::CHOICES) {
  std::string list;
  for (int i = 0; i < 3; ++i) {
    const auto& choice = choices[home_button::choiceIndex(fields[i], choices)];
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
  add(SETTINGS.doublePwrBtn, powerButtonOptions());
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
}  // namespace

namespace button_mapping {

StrId label(const Button button) {
  switch (button) {
    case Button::Shortcut:
      return StrId::STR_BTN_SHORTCUT;
    case Button::Volume:
      return StrId::STR_BTN_VOLUME;
    case Button::Power:
      return StrId::STR_BTN_POWER;
    case Button::Home:
      return StrId::STR_BTN_HOME;
    case Button::FrontLeft:
      return StrId::STR_BTN_LEFT;
    case Button::FrontRight:
      return StrId::STR_BTN_RIGHT;
  }
  return StrId::STR_NONE_OPT;
}

UIIcon number(const Button button) {
  switch (button) {
    case Button::Shortcut:
      return UIIcon::Number1;
    case Button::Volume:
      return UIIcon::Number2;
    case Button::Power:
      return UIIcon::Number3;
    case Button::Home:
      return UIIcon::Number4;
    case Button::FrontLeft:
      return UIIcon::Number5;
    case Button::FrontRight:
      return UIIcon::Number6;
  }
  return UIIcon::None;
}

std::string value(const Button button) {
  switch (button) {
    case Button::Shortcut:
      return gestureActions(shortcut_button::FIELDS);
    case Button::Volume:
      return I18N.get(volumeValue());
    case Button::Power:
      return powerActions();
    case Button::Home:
      return gestureActions(home_button::FIELDS);
    case Button::FrontLeft:
      return gestureActions(front_button::FIELDS[0], front_button::CHOICES);
    case Button::FrontRight:
      return gestureActions(front_button::FIELDS[1], front_button::CHOICES);
  }
  return {};
}

}  // namespace button_mapping
