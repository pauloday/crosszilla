#pragma once

#include <cstddef>
#include <ctime>

namespace timezones {

// The POSIX TZ rule for an IANA zone name ("Europe/Berlin") whose offset from UTC is offsetSeconds at `now`.
// Only zones with daylight saving have a rule in the table. The others, and any whose rule here does not give
// that offset (a country changed its law since), get the offset itself.
void rule(const char* name, long offsetSeconds, time_t now, char* out, size_t size);

}  // namespace timezones
