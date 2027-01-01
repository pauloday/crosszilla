#include "Distance.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace distance {

void format(char* const out, const size_t size, const double metres) {
  const double miles = metres / METRES_PER_MILE;
  const int tenths = static_cast<int>(std::lround(miles * 10));
  if (miles < 0.095) {
    // To ten feet, and to fifty when it is longer: nobody paces it out.
    const double feet = metres / METRES_PER_FOOT;
    const int step = feet < 100 ? 10 : 50;
    snprintf(out, size, "%d ft", std::max(1, static_cast<int>(std::lround(feet / step))) * step);
  } else if (tenths % 10 == 0 || tenths >= 100) {
    snprintf(out, size, "%d mi", static_cast<int>(std::lround(miles)));
  } else {
    snprintf(out, size, "%d.%d mi", tenths / 10, tenths % 10);
  }
}

void formatTime(char* const out, const size_t size, const int seconds) {
  const int minutes = std::max(1, (seconds + 30) / 60);
  if (minutes < 60) {
    snprintf(out, size, "%d min", minutes);
  } else if (minutes % 60 == 0) {
    snprintf(out, size, "%d h", minutes / 60);
  } else {
    snprintf(out, size, "%d h %d min", minutes / 60, minutes % 60);
  }
}

int feet(const double metres) { return static_cast<int>(std::lround(metres / METRES_PER_FOOT)); }

void formatHeight(char* const out, const size_t size, const double metres) {
  snprintf(out, size, "%d ft", feet(metres));
}

void formatExact(char* const out, const size_t size, const double metres) {
  if (metres < METRES_PER_MILE / 2) {
    formatHeight(out, size, metres);
  } else {
    format(out, size, metres);
  }
}

double round(const double limit) {
  // Feet up to a thousand, half a mile, then whole miles.
  double best = METRES_PER_FOOT;
  for (int decade = 1; decade <= 1000; decade *= 10) {
    for (const int factor : {1, 2, 5}) {
      const int count = decade * factor;
      if (count <= 1000 && count * METRES_PER_FOOT <= limit) best = std::max(best, count * METRES_PER_FOOT);
      if (count * METRES_PER_MILE <= limit) best = std::max(best, count * METRES_PER_MILE);
    }
  }
  const double half = METRES_PER_MILE / 2;
  return half <= limit ? std::max(best, half) : best;
}

}  // namespace distance
