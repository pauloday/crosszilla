#pragma once

#include <HalFrontlight.h>

#include <cstdint>

// Auto warmth: the frontlight warmth follows the local clock (Settings > Display > Auto warmth).
//
// Day: from the reset hour until the start hour, the day level. Evening: from the start hour the
// warmth rises in a straight line to the peak level at the peak hour. Night: the peak level until
// the reset hour. Hours may wrap past midnight.
//
// It keeps the brightness of the brighter light and sets the other by it. A manual change (a light's switch or slider)
// wins: the schedule leaves the lights alone until the next of those three points, then takes over again. It only runs
// once the clock has been set by a network sync, and never saves the lights to the settings file.
namespace autowarmth {

// Whether the board has a warm light and a clock to drive it.
bool available();

// The warmth the schedule wants now, or -1 when it is off or the time is unknown.
int target();

// What to start the light with at boot or wake: the saved lights, at the schedule's warmth if it runs.
HalFrontlight::Tones bootTones();

// The user changed one of the lights.
void pause();

// Call from the main loop; does work about once a minute.
void tick();

// Settings changed: forget any manual override and apply the schedule on the next tick.
void reset();

// The auto warmth settings changed (on/off, hours, levels): reset and apply at once; when it was
// switched off, return to the saved lights.
void onSettingsChanged();

// "6pm" or "18:00", following the clock format setting.
void formatHour(uint8_t hour, char* buf, int size);

}  // namespace autowarmth
