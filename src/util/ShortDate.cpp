#include "ShortDate.h"

#include <HalClock.h>
#include <I18n.h>

#include <cstdio>
#include <ctime>

namespace shortdate {

namespace {
struct When {
  struct tm at = {};
  struct tm now = {};
  int daysAgo = -1;  // 0 and 1 only
};

When place(const int64_t utc) {
  When when;
  const auto then = static_cast<time_t>(utc);
  localtime_r(&then, &when.at);
  time_t now = 0;
  if (!halClock.utcNow(now)) {
    when.now = when.at;
    return when;
  }
  localtime_r(&now, &when.now);
  // From noon, so that a change of the clock does not matter.
  struct tm before = when.now;
  before.tm_mday -= 1;
  before.tm_hour = 12;
  before.tm_isdst = -1;
  mktime(&before);
  const auto same = [&when](const struct tm& day) {
    return day.tm_year == when.at.tm_year && day.tm_yday == when.at.tm_yday;
  };
  if (same(when.now)) when.daysAgo = 0;
  if (same(before)) when.daysAgo = 1;
  return when;
}

std::string clock(const struct tm& at) {
  char text[8];
  snprintf(text, sizeof(text), "%02d:%02d", at.tm_hour % 24, at.tm_min % 60);
  return text;
}

std::string dayOf(const When& when) {
  // The names of the months in one string, with a blank between.
  const char* month = tr(STR_MONTHS_SHORT);
  for (int i = 0; i < when.at.tm_mon && *month; ++month) {
    if (*month == ' ') ++i;
  }
  std::string out = std::to_string(when.at.tm_mday) + " ";
  while (*month && *month != ' ') out += *month++;
  if (when.at.tm_year != when.now.tm_year) out += " " + std::to_string(when.at.tm_year + 1900);
  return out;
}

std::string dayName(const When& when) {
  if (when.daysAgo == 0) return tr(STR_TODAY);
  if (when.daysAgo == 1) return tr(STR_YESTERDAY);
  return dayOf(when);
}
}  // namespace

std::string of(const int64_t utc) {
  if (utc <= 0) return {};
  const When when = place(utc);
  return when.daysAgo == 0 ? clock(when.at) : dayName(when);
}

std::string day(const int64_t utc) { return utc <= 0 ? std::string() : dayOf(place(utc)); }

std::string withTime(const int64_t utc) {
  if (utc <= 0) return {};
  const When when = place(utc);
  return dayName(when) + ", " + clock(when.at);
}

std::string heading(const int64_t utc) { return utc <= 0 ? std::string() : dayName(place(utc)); }

}  // namespace shortdate
