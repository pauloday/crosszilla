#include "AutoWarmth.h"

#include <Arduino.h>
#include <HalClock.h>
#include <HalFrontlight.h>
#include <Logging.h>

#include <I18n.h>

#include <cstdio>
#include <ctime>

#include "CrossPointSettings.h"

namespace autowarmth {
namespace {
constexpr unsigned long TICK_MS = 60UL * 1000UL;
constexpr int DAY_MINUTES = 24 * 60;

enum Phase : int8_t { NONE = -1, DAY = 0, EVENING = 1, NIGHT = 2 };

unsigned long lastTick = 0;
bool ticked = false;
int lastApplied = -1;         // warmth the schedule last set, -1 = none yet
Phase overridden = NONE;      // phase in which the user took over, NONE = no override

// Minutes from `from` forward to `to`, wrapping past midnight.
int forward(const int from, const int to) { return ((to - from) % DAY_MINUTES + DAY_MINUTES) % DAY_MINUTES; }

bool nowMinutes(int& minutes) {
  if (!SETTINGS.clockHasBeenSynced) return false;
  struct tm t {};
  if (!halClock.localTime(t)) return false;
  minutes = t.tm_hour * 60 + t.tm_min;
  return true;
}

Phase phaseAt(const int now) {
  const int start = SETTINGS.autoWarmthStartHour * 60;
  const int peak = SETTINGS.autoWarmthPeakHour * 60;
  const int reset = SETTINGS.autoWarmthResetHour * 60;
  // Walk forward from the reset point: day until start, evening until peak, night until reset.
  const int sinceReset = forward(reset, now);
  const int toStart = forward(reset, start);
  const int toPeak = toStart + forward(start, peak);
  if (sinceReset < toStart) return DAY;
  if (sinceReset < toPeak) return EVENING;
  return NIGHT;
}

int levelAt(const int now, const Phase phase) {
  const int day = SETTINGS.autoWarmthDayLevel;
  const int peakLevel = SETTINGS.autoWarmthPeakLevel;
  if (phase == DAY) return day;
  if (phase == NIGHT) return peakLevel;
  const int start = SETTINGS.autoWarmthStartHour * 60;
  const int span = forward(start, SETTINGS.autoWarmthPeakHour * 60);
  if (span <= 0) return peakLevel;
  return day + (peakLevel - day) * forward(start, now) / span;
}
}  // namespace

bool available() {
#if FREEINK_CAP_WARMLIGHT
  return halClock.isAvailable();
#else
  return false;
#endif
}

int target() {
  int now = 0;
  if (!available() || !SETTINGS.autoWarmthEnabled || !nowMinutes(now)) return -1;
  const int level = levelAt(now, phaseAt(now));
  return level < 0 ? 0 : (level > 100 ? 100 : level);
}

uint8_t bootWarmth(const uint8_t saved) {
  const int t = target();
  if (t < 0) return saved;
  lastApplied = t;
  return static_cast<uint8_t>(t);
}

void reset() {
  overridden = NONE;
  lastApplied = -1;
  ticked = false;
}

void onSettingsChanged() {
  reset();
#if FREEINK_CAP_WARMLIGHT
  if (!SETTINGS.autoWarmthEnabled && Frontlight.present()) Frontlight.setWarmth(SETTINGS.frontlightWarmth);
#endif
  tick();  // apply now, so the next frame shows the new warmth
}

void tick() {
#if FREEINK_CAP_WARMLIGHT
  if (ticked && millis() - lastTick < TICK_MS) return;
  ticked = true;
  lastTick = millis();
  if (!Frontlight.present()) return;
  int now = 0;
  if (!SETTINGS.autoWarmthEnabled || !available() || !nowMinutes(now)) {
    reset();
    ticked = true;
    return;
  }
  const Phase phase = phaseAt(now);
  const int live = Frontlight.warmth();
  // The warmth moved away from what the schedule set: the user changed it. Leave it until the phase changes.
  if (overridden == NONE && lastApplied >= 0 && live != lastApplied) {
    overridden = phase;
    LOG_DBG("AWM", "manual warmth %d, schedule paused until the next phase", live);
  }
  if (overridden != NONE) {
    if (phase == overridden) return;
    overridden = NONE;
  }
  int level = levelAt(now, phase);
  level = level < 0 ? 0 : (level > 100 ? 100 : level);
  if (level != live) Frontlight.setWarmth(static_cast<uint8_t>(level));
  lastApplied = level;
#endif
}

void formatHour(const uint8_t hour, char* buf, const int size) {
  if (SETTINGS.clockFormat == 1) {
    const int h12 = hour % 12 == 0 ? 12 : hour % 12;
    snprintf(buf, size, hour < 12 ? tr(STR_HOUR_AM) : tr(STR_HOUR_PM), h12);
  } else {
    snprintf(buf, size, "%02d:00", hour);
  }
}

}  // namespace autowarmth
