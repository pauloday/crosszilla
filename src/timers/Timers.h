#pragma once

#include <cstdint>

// The timers and the stopwatch. They go on over every screen, over a restart and while the reader is off: what is saved
// is the time they end or began. While a timer runs or rings the reader stays on, because nothing can wake it from the
// full sleep; its screen can sleep (activities/audio/AudioSleep.h).
//
// Every function is for the main task, except snapshot(), which the render task may call too.
namespace timers {

constexpr int MAX = 12;
constexpr int MAX_MINUTES = 24 * 60;
constexpr int DEFAULT_MINUTES = 25;

// What a timer does when it ends.
struct Alarm {
  bool sound = true;
  bool vibrate = true;
  bool flash = false;
};

struct Timer {
  uint16_t id = 0;
  uint16_t minutes = 0;  // what it was set to
  int32_t left = 0;      // seconds until it ends, below 0 since it ended
  Alarm alarm;
};

struct Snapshot {
  Timer timer[MAX];  // the next to end first
  int count = 0;
  bool up = false;  // `ended` is up and waits for an answer
  Timer ended;
  bool stopwatchRuns = false;
  uint32_t stopwatch = 0;  // seconds; 0 and not running: nothing to show
  bool stopwatchUsed() const { return stopwatchRuns || stopwatch > 0; }
};

// Once at boot, after the clock.
void begin();
Snapshot snapshot();

// False when there is no room for another one.
bool start(int minutes, const Alarm& alarm);
void change(uint16_t id, int minutes, const Alarm& alarm);  // from now on
void setAlarm(uint16_t id, const Alarm& alarm);
void stop(uint16_t id);

// The timer that is up: ends its sound, vibration and flashing; and takes it away, for Stop or more time.
void silence();
void dismiss();
void more(int minutes);

void toggleStopwatch();
void resetStopwatch();

// What the settings on the clock screen were last. Kept with the timers.
int lastMinutes();
Alarm lastAlarm();
void setLast(int minutes, const Alarm& alarm);

// The clock was set: what is saved goes by it.
void clockChanged();

// Every pass of the main loop.
void tick();
// A timer runs, or one that is up makes a noise.
bool keepsAwake();
// One that is up still makes a noise.
bool ringing();
// The screen has its colors the other way round for a moment. Changes while a timer with flashing rings.
bool flashed();

// "3:42", "12:05", "1:03:42"
void formatSeconds(char* out, int size, uint32_t seconds);
// "25 min", "1 h 28"
void formatMinutes(char* out, int size, int minutes);
// "4:35", the local time in `seconds` from now. False while no time is set.
bool formatClock(char* out, int size, int32_t seconds);

}  // namespace timers
