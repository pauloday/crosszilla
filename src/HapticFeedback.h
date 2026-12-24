#pragma once

#include <HalHaptics.h>

#include "CrossPointSettings.h"

// Call only after the application accepts an interactive touch action.
// Sampling a contact or classifying a gesture must remain silent.
namespace haptic_feedback {
inline void touchAction(bool longPress = false) {
  const bool enabled = SETTINGS.vibration != CrossPointSettings::VIBRATION_OFF;
  if (longPress) {
    HalHaptics::longPress(enabled, SETTINGS.hapticIntensity);
  } else {
    HalHaptics::feedback(enabled, true, SETTINGS.hapticIntensity);
  }
}

// For a key of the on-screen keyboard, which has its own setting. Returns before the pulse ends.
inline void keyPress(bool longPress = false) {
  if (!SETTINGS.vibrateOnType) return;
  if (longPress) {
    HalHaptics::longPress(true, SETTINGS.hapticIntensity);
  } else {
    HalHaptics::feedback(true, true, SETTINGS.hapticIntensity);
  }
}
}  // namespace haptic_feedback
