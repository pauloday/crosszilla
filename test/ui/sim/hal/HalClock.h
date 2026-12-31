#pragma once
#include <Arduino.h>
#include <sys/time.h>

#include <cstdlib>
#include <ctime>

// The clock chip. Its time is that of time(), which Sim.cpp sets.
class HalClock {
 public:
  void begin() {}
  bool isAvailable() const { return true; }
  bool utcNow(time_t& out) const {
    out = time(nullptr);
    return true;
  }
  bool set(const time_t utc) {
    const timeval tv{utc, 0};
    return settimeofday(&tv, nullptr) == 0;
  }
  void setTimezone(const char* posixTz) {
    setenv("TZ", posixTz && *posixTz ? posixTz : "UTC0", 1);
    tzset();
  }
  bool localTime(struct tm& out) const {
    const time_t now = time(nullptr);
    return localtime_r(&now, &out) != nullptr;
  }
};

inline HalClock halClock;
