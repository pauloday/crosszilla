#include "Timers.h"

#include <Arduino.h>
#include <HalClock.h>
#include <I18n.h>
#include <Logging.h>
#include <Preferences.h>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <mutex>

#include "AlarmSound.h"
#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "util/AutoClock.h"

namespace timers {
namespace {
constexpr const char* PREFS_NAMESPACE = "timers";
constexpr const char* PREFS_KEY = "state";
constexpr uint8_t VERSION = 1;

constexpr uint32_t RING_MS = 5 * 60 * 1000;  // then it is quiet, and the bar stays
constexpr uint32_t FLASH_MS = 60 * 1000;     // each flash is a frame for the whole panel
constexpr uint32_t FLASH_STEP_MS = 1500;
constexpr uint32_t VIBRATE_STEP_MS = 2000;
constexpr int32_t LATE_S = 60;  // one that ended this long ago, while the reader was off, makes no noise

// Times are millis(), so that setting the clock changes nothing for what runs.
struct Entry {
  uint16_t id;
  uint16_t minutes;
  uint32_t endsAt;
  Alarm alarm;
  bool up;
};

std::mutex mutex;  // over everything below
Entry entries[MAX];
int count = 0;
uint16_t nextId = 1;
bool stopwatchRuns = false;
uint32_t stopwatchFrom = 0;
uint32_t stopwatchBefore = 0;  // ms, up to the last pause
int minutesLast = DEFAULT_MINUTES;
Alarm alarmLast;

// Main task only.
bool rings = false;
uint16_t ringId = 0;
uint32_t ringFrom = 0;
uint32_t vibratedAt = 0;

struct SavedTimer {
  int64_t ends;
  uint16_t minutes;
  uint8_t alarm;
  uint8_t up;
};
struct Saved {
  uint8_t version;
  uint8_t count;
  uint8_t alarm;
  uint8_t stopwatchRuns;
  uint16_t minutes;
  uint32_t stopwatchBefore;
  int64_t stopwatchFrom;
  SavedTimer timer[MAX];
};

uint8_t packed(const Alarm& a) { return (a.sound ? 1 : 0) | (a.vibrate ? 2 : 0) | (a.flash ? 4 : 0); }
Alarm unpacked(const uint8_t bits) { return Alarm{(bits & 1) != 0, (bits & 2) != 0, (bits & 4) != 0}; }

int32_t until(const uint32_t at) { return static_cast<int32_t>(at - millis()); }
int32_t secondsUntil(const uint32_t at) {
  const int32_t ms = until(at);
  return ms > 0 ? (ms + 999) / 1000 : ms / 1000;
}

// The chip's time goes on while the reader is off. Without it the system's lasts over a restart.
int64_t now() {
  time_t utc;
  return halClock.utcNow(utc) ? utc : time(nullptr);
}

// Under the mutex.
void save() {
  Saved s = {};
  s.version = VERSION;
  s.count = static_cast<uint8_t>(count);
  s.alarm = packed(alarmLast);
  s.minutes = static_cast<uint16_t>(minutesLast);
  s.stopwatchRuns = stopwatchRuns;
  s.stopwatchBefore = stopwatchBefore;
  const int64_t at = now();
  if (stopwatchRuns) s.stopwatchFrom = at - (millis() - stopwatchFrom) / 1000;
  for (int i = 0; i < count; ++i) {
    s.timer[i] = {at + until(entries[i].endsAt) / 1000, entries[i].minutes, packed(entries[i].alarm), entries[i].up};
  }
  Preferences prefs;
  if (!prefs.begin(PREFS_NAMESPACE, /*readOnly=*/false)) return;
  if (prefs.putBytes(PREFS_KEY, &s, sizeof(s)) != sizeof(s)) LOG_ERR("TMR", "The timers could not be saved");
  prefs.end();
}

void sort() {
  std::sort(entries, entries + count,
            [](const Entry& a, const Entry& b) { return static_cast<int32_t>(a.endsAt - b.endsAt) < 0; });
}

Entry* find(const uint16_t id) {
  for (int i = 0; i < count; ++i) {
    if (entries[i].id == id) return &entries[i];
  }
  return nullptr;
}

// Those that are up are answered in the order in which they ended.
Entry* firstUp() {
  for (int i = 0; i < count; ++i) {
    if (entries[i].up) return &entries[i];
  }
  return nullptr;
}

void remove(Entry* const entry) {
  std::copy(entry + 1, entries + count, entry);
  --count;
}

void set(Entry& entry, const int minutes, const Alarm& alarm) {
  entry.minutes = static_cast<uint16_t>(std::clamp(minutes, 1, MAX_MINUTES));
  entry.endsAt = millis() + entry.minutes * 60000u;
  entry.alarm = alarm;
  entry.up = false;
}

Timer shown(const Entry& e) { return Timer{e.id, e.minutes, secondsUntil(e.endsAt), e.alarm}; }

void ring(const Entry& entry) {
  rings = true;
  ringId = entry.id;
  ringFrom = millis();
  vibratedAt = ringFrom - VIBRATE_STEP_MS;
  if (entry.alarm.sound) alarmsound::start();
}
}  // namespace

void begin() {
  Saved s = {};
  Preferences prefs;
  if (!prefs.begin(PREFS_NAMESPACE, /*readOnly=*/true)) return;
  const bool read = prefs.getBytesLength(PREFS_KEY) == sizeof(s) && prefs.getBytes(PREFS_KEY, &s, sizeof(s)) == sizeof(s);
  prefs.end();
  if (!read || s.version != VERSION || s.count > MAX) return;
  const std::lock_guard<std::mutex> lock(mutex);
  const int64_t at = now();
  minutesLast = std::clamp<int>(s.minutes, 1, MAX_MINUTES);
  alarmLast = unpacked(s.alarm);
  stopwatchRuns = s.stopwatchRuns != 0;
  stopwatchBefore = s.stopwatchBefore;
  if (stopwatchRuns) {
    // A clock that is behind what was saved cannot be right: it starts again from the last pause.
    const int64_t ran = std::clamp<int64_t>(at - s.stopwatchFrom, 0, INT32_MAX / 1000);
    stopwatchFrom = millis() - static_cast<uint32_t>(ran) * 1000;
  }
  for (int i = 0; i < s.count; ++i) {
    const SavedTimer& t = s.timer[i];
    const int64_t left = std::clamp<int64_t>(t.ends - at, -INT32_MAX / 1000, t.minutes * 60);
    entries[count++] = Entry{nextId++, t.minutes, millis() + static_cast<uint32_t>(static_cast<int32_t>(left) * 1000),
                             unpacked(t.alarm), t.up != 0 || left < -LATE_S};
  }
  sort();
}

Snapshot snapshot() {
  const std::lock_guard<std::mutex> lock(mutex);
  Snapshot s;
  for (int i = 0; i < count; ++i) {
    if (!entries[i].up) s.timer[s.count++] = shown(entries[i]);
  }
  if (const Entry* const e = firstUp()) {
    s.up = true;
    s.ended = shown(*e);
  }
  s.stopwatchRuns = stopwatchRuns;
  s.stopwatch = (stopwatchBefore + (stopwatchRuns ? millis() - stopwatchFrom : 0)) / 1000;
  return s;
}

bool start(const int minutes, const Alarm& alarm) {
  const std::lock_guard<std::mutex> lock(mutex);
  if (count == MAX) return false;
  Entry& entry = entries[count++];
  entry.id = nextId++;
  set(entry, minutes, alarm);
  sort();
  save();
  return true;
}

void change(const uint16_t id, const int minutes, const Alarm& alarm) {
  const std::lock_guard<std::mutex> lock(mutex);
  Entry* const entry = find(id);
  if (!entry || entry->up) return;
  set(*entry, minutes, alarm);
  sort();
  save();
}

void setAlarm(const uint16_t id, const Alarm& alarm) {
  const std::lock_guard<std::mutex> lock(mutex);
  Entry* const entry = find(id);
  if (!entry) return;
  entry->alarm = alarm;
  save();
}

void stop(const uint16_t id) {
  const std::lock_guard<std::mutex> lock(mutex);
  Entry* const entry = find(id);
  if (!entry) return;
  remove(entry);
  save();
}

void silence() {
  if (!rings) return;
  rings = false;
  alarmsound::stop();
}

void dismiss() {
  silence();
  const std::lock_guard<std::mutex> lock(mutex);
  Entry* const entry = firstUp();
  if (!entry) return;
  remove(entry);
  save();
}

void more(const int minutes) {
  silence();
  const std::lock_guard<std::mutex> lock(mutex);
  Entry* const entry = firstUp();
  if (!entry) return;
  set(*entry, minutes, entry->alarm);
  sort();
  save();
}

void toggleStopwatch() {
  const std::lock_guard<std::mutex> lock(mutex);
  if (stopwatchRuns) {
    stopwatchBefore += millis() - stopwatchFrom;
  } else {
    stopwatchFrom = millis();
  }
  stopwatchRuns = !stopwatchRuns;
  save();
}

void resetStopwatch() {
  const std::lock_guard<std::mutex> lock(mutex);
  stopwatchRuns = false;
  stopwatchBefore = 0;
  save();
}

int lastMinutes() { return minutesLast; }
Alarm lastAlarm() { return alarmLast; }

void setLast(const int minutes, const Alarm& alarm) {
  const std::lock_guard<std::mutex> lock(mutex);
  minutesLast = minutes;
  alarmLast = alarm;
  save();
}

void clockChanged() {
  const std::lock_guard<std::mutex> lock(mutex);
  if (count > 0 || stopwatchRuns) save();
}

void tick() {
  Entry ended = {};
  {
    const std::lock_guard<std::mutex> lock(mutex);
    bool changed = false;
    for (int i = 0; i < count; ++i) {
      if (entries[i].up || until(entries[i].endsAt) > 0) continue;
      entries[i].up = changed = true;
      ended = entries[i];
    }
    if (changed) save();
  }
  if (ended.up) ring(ended);

  if (!rings) return;
  const uint32_t since = millis() - ringFrom;
  if (since >= RING_MS) {
    silence();
    return;
  }
  bool vibrate = false;
  {
    const std::lock_guard<std::mutex> lock(mutex);
    const Entry* const entry = find(ringId);
    vibrate = entry && entry->alarm.vibrate;
  }
  if (vibrate && millis() - vibratedAt >= VIBRATE_STEP_MS) {
    vibratedAt = millis();
    HalHaptics::alarm(SETTINGS.hapticIntensity);
  }
}

bool keepsAwake() {
  if (rings) return true;
  const std::lock_guard<std::mutex> lock(mutex);
  for (int i = 0; i < count; ++i) {
    if (!entries[i].up) return true;
  }
  return false;
}

bool ringing() { return rings; }

bool flashed() {
  if (!rings) return false;
  const uint32_t since = millis() - ringFrom;
  if (since >= FLASH_MS || (since / FLASH_STEP_MS) % 2 != 0) return false;
  const std::lock_guard<std::mutex> lock(mutex);
  const Entry* const entry = find(ringId);
  return entry && entry->alarm.flash;
}

void formatSeconds(char* out, const int size, const uint32_t seconds) {
  const unsigned h = seconds / 3600;
  const unsigned m = seconds / 60 % 60;
  const unsigned s = seconds % 60;
  if (h > 0) {
    snprintf(out, size, "%u:%02u:%02u", h, m, s);
  } else {
    snprintf(out, size, "%u:%02u", m, s);
  }
}

void formatMinutes(char* out, const int size, const int minutes) {
  if (minutes < 60) {
    snprintf(out, size, tr(STR_AUDIO_MINUTES_FORMAT), minutes);
  } else {
    snprintf(out, size, tr(STR_TIMER_HOURS_FORMAT), minutes / 60, minutes % 60);
  }
}

bool formatClock(char* out, const int size, const int32_t seconds) {
  time_t utc;
  if (!autoclock::known() || !halClock.utcNow(utc)) return false;
  utc += seconds;
  struct tm t;
  localtime_r(&utc, &t);
  snprintf(out, size, "%d:%02d", (t.tm_hour + 11) % 12 + 1, t.tm_min);
  return true;
}

}  // namespace timers
