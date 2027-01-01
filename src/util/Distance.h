#pragma once

#include <cstddef>

// Distances and lengths of time as text. Miles and feet; this is the one place that knows it.
namespace distance {

constexpr double METRES_PER_MILE = 1609.344;
constexpr double METRES_PER_FOOT = 0.3048;

// "450 ft", "0.3 mi", "12 mi"
void format(char* out, size_t size, double metres);
// "24 min", "1 h 5 min"
void formatTime(char* out, size_t size, int seconds);
// Of a mountain, for its name on the map.
int feet(double metres);
// "2310 ft"
void formatHeight(char* out, size_t size, double metres);
// The longest round distance of at most `limit` metres, for the scale of a map.
double round(double limit);
// That as text, which format() would round again.
void formatExact(char* out, size_t size, double metres);

}  // namespace distance
