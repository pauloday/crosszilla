#pragma once

#include <cstdint>

// Auto warmth: the frontlight warmth follows the local clock (Settings > Display > Auto warmth).
//
// Day: from the reset hour until the start hour, the day level. Evening: from the start hour the
// warmth rises in a straight line to the peak level at the peak hour. Night: the peak level until
// the reset hour. Hours may wrap past midnight.
//
// A manual change (the frontlight panel) wins: the schedule leaves the warmth alone until the next
// of those three points, then takes over again. It only runs once the clock has been set by a
// network sync, and never saves the warmth to the settings file.
namespace autowarmth {

// Whether the board has a warm light and a clock to drive it.
bool available();

// The warmth the schedule wants now, or -1 when it is off or the time is unknown.
int target();

// Warmth to start the light with at boot or wake: the schedule's, else the saved one.
uint8_t bootWarmth(uint8_t saved);

// Call from the main loop; does work about once a minute.
void tick();

// Settings changed: forget any manual override and apply the schedule on the next tick.
void reset();

// The auto warmth settings changed (on/off, hours, levels): reset and apply at once; when it was
// switched off, return the light to the saved warmth.
void onSettingsChanged();

// "6pm" or "18:00", following the clock format setting.
void formatHour(uint8_t hour, char* buf, int size);

}  // namespace autowarmth
