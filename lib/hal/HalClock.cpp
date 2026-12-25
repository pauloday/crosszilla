#include "HalClock.h"

#include <Logging.h>
#include <time.h>

HalClock halClock;  // Singleton instance

void HalClock::begin() {
  _available = _sdkRtc.begin();
  LOG_INF("CLK", _available ? "SDK RTC found" : "RTC not found");
}

namespace {
// UTC calendar date -> Unix epoch, no timezone involvement (newlib has no
// timegm). Days-from-civil per Howard Hinnant's algorithm.
time_t epochFromUtc(const Rtc::DateTime& dt) {
  int y = dt.year;
  const int m = dt.month;
  y -= m <= 2;
  const int era = (y >= 0 ? y : y - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(y - era * 400);
  const unsigned doy = (153u * static_cast<unsigned>(m + (m > 2 ? -3 : 9)) + 2u) / 5u + dt.day - 1u;
  const unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
  const long days = static_cast<long>(era) * 146097L + static_cast<long>(doe) - 719468L;
  return static_cast<time_t>(days) * 86400 + dt.hour * 3600L + dt.minute * 60L + dt.second;
}
}  // namespace

void HalClock::setTimezone(const char* posixTz) {
  setenv("TZ", posixTz && posixTz[0] != '\0' ? posixTz : "UTC0", 1);
  tzset();
  _lastPollMs = 0;  // re-derive local time under the new rule immediately
}

bool HalClock::cachedUtc(time_t& out) const {
  if (!_available) return false;

  const unsigned long now = millis();
  if (_lastPollMs == 0 || (now - _lastPollMs) >= CLOCK_POLL_MS) {
    Rtc::DateTime dt;
    if (_sdkRtc.now(dt)) {
      _cachedUtc = epochFromUtc(dt);
      _hasCachedTime = true;
      _lastReadMs = now;
    } else if (!_hasCachedTime) {
      return false;
    }
    _lastPollMs = now != 0 ? now : 1;  // 0 doubles as the invalidation sentinel
  }
  out = _cachedUtc;
  return true;
}

bool HalClock::utcNow(time_t& out) const {
  time_t cached;
  if (!cachedUtc(cached)) return false;
  const unsigned long age = millis() - _lastReadMs;
  if (age >= 3 * CLOCK_POLL_MS) return false;
  out = cached + static_cast<time_t>(age / 1000);
  return true;
}

bool HalClock::localTime(struct tm& out) const {
  time_t utc;
  if (!cachedUtc(utc)) return false;
  localtime_r(&utc, &out);
  return true;
}

bool HalClock::set(const time_t utc) {
  if (!_available) return false;

  struct tm t;
  gmtime_r(&utc, &t);
  Rtc::DateTime dt;
  dt.year = static_cast<uint16_t>(t.tm_year + 1900);
  dt.month = static_cast<uint8_t>(t.tm_mon + 1);
  dt.day = static_cast<uint8_t>(t.tm_mday);
  dt.hour = static_cast<uint8_t>(t.tm_hour);
  dt.minute = static_cast<uint8_t>(t.tm_min);
  dt.second = static_cast<uint8_t>(t.tm_sec);
  dt.weekday = static_cast<uint8_t>(t.tm_wday);
  // One retry: on the Metalio Plus the shared I2C bus has NACKed this write
  // while WiFi was busy.
  bool ok = _sdkRtc.set(dt);
  if (!ok) {
    delay(10);
    ok = _sdkRtc.set(dt);
  }
  if (!ok) {
    LOG_ERR("CLK", "Writing the RTC failed");
    return false;
  }
  _cachedUtc = utc;
  _hasCachedTime = true;
  _lastReadMs = millis();  // the chip now holds this reading
  _lastPollMs = 0;
  LOG_INF("CLK", "RTC set to %04u-%02u-%02u %02u:%02u:%02u UTC", dt.year, dt.month, dt.day, dt.hour, dt.minute,
          dt.second);
  return true;
}
