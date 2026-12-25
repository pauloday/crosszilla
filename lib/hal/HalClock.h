#pragma once

#include <Arduino.h>
#include <Rtc.h>

class HalClock;
extern HalClock halClock;  // Singleton

class HalClock {
  bool _available = false;
  mutable Rtc _sdkRtc;
  // The RTC keeps UTC; local time comes from newlib's localtime_r under the
  // POSIX TZ rule set via setTimezone(), so zones with DST are correct
  // year-round. Cached as a UTC epoch to keep the RTC bus quiet.
  mutable time_t _cachedUtc = 0;
  mutable bool _hasCachedTime = false;
  mutable unsigned long _lastPollMs = 0;
  mutable unsigned long _lastReadMs = 0;  // millis() of the last successful chip read

  static constexpr unsigned long CLOCK_POLL_MS = 10000;  // 10 seconds

  // The cached UTC epoch, refreshed from the chip at most every CLOCK_POLL_MS.
  bool cachedUtc(time_t& out) const;

 public:
  // Call after BoardConfig has selected the active device.
  void begin();

  // True if an RTC is present on this device
  bool isAvailable() const { return _available; }

  // Set the POSIX TZ rule (e.g. "CET-1CEST,M3.5.0,M10.5.0/3") applied to every
  // read. nullptr/empty falls back to UTC. Drops the read cache so the change
  // shows immediately.
  void setTimezone(const char* posixTz);

  // Current UTC epoch from the RTC, advanced by the time since
  // the last successful chip read. Returns false if RTC is not available or no read has
  // succeeded for a few polls, so a failing chip is not taken for a stopped clock.
  bool utcNow(time_t& out) const;

  // Current wall-clock time in the configured timezone.
  // Returns false if RTC is not available.
  bool localTime(struct tm& out) const;

  // Set the RTC. Returns false if there is none or the write failed.
  bool set(time_t utc);
};
