#pragma once

#include <I18n.h>

#include <iterator>
#include <span>
#include <vector>

#include "CrossPointSettings.h"

namespace home_button {
// The actions a key can be given, in the order shown.
struct Choice {
  StrId label;
  HomeButtonAction action;
};
inline constexpr Choice CHOICES[] = {
    {StrId::STR_IGNORE, HomeButtonAction::Ignore},
    {StrId::STR_BOOK_OR_PAGE, HomeButtonAction::BookOrPage},
    {StrId::STR_HOME_SHORTCUT, HomeButtonAction::Home},
    {StrId::STR_FRONTLIGHT, HomeButtonAction::ToggleFrontlight},
    {StrId::STR_AUDIO_PLAY_OR_PAUSE, HomeButtonAction::PlayPause},
    {StrId::STR_BOOKMARK_OPTION, HomeButtonAction::Bookmark},
    {StrId::STR_FORCE_REFRESH, HomeButtonAction::Refresh},
};
inline std::vector<StrId> choiceLabels(const std::span<const Choice> choices = CHOICES) {
  std::vector<StrId> labels;
  labels.reserve(choices.size());
  for (const auto& choice : choices) labels.push_back(choice.label);
  return labels;
}
// The place of a field's action in `choices`; 0 (nothing) when it is not one of them.
inline uint8_t choiceIndex(const uint8_t CrossPointSettings::* const field,
                           const std::span<const Choice> choices = CHOICES) {
  for (size_t i = 0; i < choices.size(); ++i) {
    if (static_cast<uint8_t>(choices[i].action) == SETTINGS.*field) return static_cast<uint8_t>(i);
  }
  return 0;
}
inline void choose(uint8_t CrossPointSettings::* const field, const uint8_t index,
                   const std::span<const Choice> choices = CHOICES) {
  if (index < choices.size()) SETTINGS.*field = static_cast<uint8_t>(choices[index].action);
}
inline constexpr StrId GESTURE_LABELS[] = {StrId::STR_HOME_BUTTON_TAP, StrId::STR_HOME_BUTTON_DOUBLE_TAP,
                                           StrId::STR_HOME_BUTTON_LONG_PRESS};
inline constexpr uint8_t CrossPointSettings::* FIELDS[] = {&CrossPointSettings::homeButtonTapAction,
                                                           &CrossPointSettings::homeButtonDoubleTapAction,
                                                           &CrossPointSettings::homeButtonLongPressAction};
inline constexpr const char* KEYS[] = {"homeButtonTapAction", "homeButtonDoubleTapAction", "homeButtonLongPressAction"};
}  // namespace home_button

// The Metalio E-Ink4-Plus side shortcut key takes the same actions.
namespace shortcut_button {
inline constexpr StrId GESTURE_LABELS[] = {StrId::STR_SHORTCUT_BUTTON_TAP, StrId::STR_SHORTCUT_BUTTON_DOUBLE_TAP,
                                           StrId::STR_SHORTCUT_BUTTON_LONG_PRESS};
inline constexpr uint8_t CrossPointSettings::* FIELDS[] = {&CrossPointSettings::shortcutButtonTapAction,
                                                           &CrossPointSettings::shortcutButtonDoubleTapAction,
                                                           &CrossPointSettings::shortcutButtonLongPressAction};
inline constexpr const char* KEYS[] = {"shortcutButtonTapAction", "shortcutButtonDoubleTapAction",
                                       "shortcutButtonLongPressAction"};
}  // namespace shortcut_button

// The two keys right of Home under the glass, left one first. They can turn pages both ways too.
namespace front_button {
inline constexpr home_button::Choice CHOICES[] = {
    {StrId::STR_IGNORE, HomeButtonAction::Ignore},
    {StrId::STR_PREV_PAGE, HomeButtonAction::PreviousPage},
    {StrId::STR_NEXT_PAGE, HomeButtonAction::NextPage},
    {StrId::STR_BOOK_OR_PAGE, HomeButtonAction::BookOrPage},
    {StrId::STR_HOME_SHORTCUT, HomeButtonAction::Home},
    {StrId::STR_FRONTLIGHT, HomeButtonAction::ToggleFrontlight},
    {StrId::STR_AUDIO_PLAY_OR_PAUSE, HomeButtonAction::PlayPause},
    {StrId::STR_BOOKMARK_OPTION, HomeButtonAction::Bookmark},
    {StrId::STR_FORCE_REFRESH, HomeButtonAction::Refresh},
};
inline constexpr uint8_t CrossPointSettings::* FIELDS[2][3] = {
    {&CrossPointSettings::frontLeftTapAction, &CrossPointSettings::frontLeftDoubleTapAction,
     &CrossPointSettings::frontLeftLongPressAction},
    {&CrossPointSettings::frontRightTapAction, &CrossPointSettings::frontRightDoubleTapAction,
     &CrossPointSettings::frontRightLongPressAction}};
inline constexpr const char* KEYS[2][3] = {
    {"frontLeftTapAction", "frontLeftDoubleTapAction", "frontLeftLongPressAction"},
    {"frontRightTapAction", "frontRightDoubleTapAction", "frontRightLongPressAction"}};
}  // namespace front_button
