#pragma once

#include <I18n.h>

#include <iterator>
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
#if CROSSFADE_AUDIO
    {StrId::STR_AUDIO_PLAY_OR_PAUSE, HomeButtonAction::PlayPause},
#endif
    {StrId::STR_BOOKMARK_OPTION, HomeButtonAction::Bookmark},
    {StrId::STR_FORCE_REFRESH, HomeButtonAction::Refresh},
};
inline std::vector<StrId> choiceLabels() {
  std::vector<StrId> labels;
  labels.reserve(std::size(CHOICES));
  for (const auto& choice : CHOICES) labels.push_back(choice.label);
  return labels;
}
// The place of a field's action in CHOICES; 0 (nothing) when it is not one of them.
inline uint8_t choiceIndex(const uint8_t CrossPointSettings::* const field) {
  for (size_t i = 0; i < std::size(CHOICES); ++i) {
    if (static_cast<uint8_t>(CHOICES[i].action) == SETTINGS.*field) return static_cast<uint8_t>(i);
  }
  return 0;
}
inline void choose(uint8_t CrossPointSettings::* const field, const uint8_t index) {
  if (index < std::size(CHOICES)) SETTINGS.*field = static_cast<uint8_t>(CHOICES[index].action);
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
