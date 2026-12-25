#pragma once

#include <cstdint>


// Sleep while sound plays: the screen sleeps and the sound goes on. main.cpp asks wanted() at the top of
// enterDeepSleep() and calls enter() in place of the full sleep; while it lasts, loop() runs instead of the main
// loop's own input, sleep and navigation handling.
//
// The now-playing screen is shown and drawn again only when what it shows changes. The light is off and touch is
// ignored. Up / Down change the volume, twice quickly skips; Power wakes. It ends in the full sleep when the sleep
// timer runs out, or when nothing has played for audio::rules::kScreenSleepQuietMs.
//
// The same while a timer runs (timers/Timers.h), which nothing could wake from the full sleep: without sound under the
// usual sleep screen, and it ends when the timer is up.
namespace audiosleep {

// Sound is playing now, or a timer runs: a sleep request becomes a screen sleep.
bool wanted();
void enter(bool fromTimeout);
bool active();
// Whether the screen sleep that just ended had begun from the auto-sleep timeout.
bool fromTimeout();

enum class Pass : uint8_t {
  Off,       // not asleep: the main loop goes on as usual
  Asleep,    // handled: the main loop returns for this pass
  Woke,      // Power woke the screen: the main loop restarts its auto-sleep counts and returns
  FullSleep  // the screen sleep is over: the caller starts the full sleep now
};
// Every main-loop pass, after the background services' tick.
Pass loop();

}  // namespace audiosleep
