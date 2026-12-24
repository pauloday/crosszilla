#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "MapViewport.h"

// The map screen's zoom levels, closest first. ExplorInk's ladder goes from 1 to 45 m per pixel; the levels
// marked * are added here and borrow the look and the tiles of the ladder's nearest rung.
namespace MapZoom {

struct Level {
  double mpp;       // ground metres per logical pixel
  uint8_t rung;     // MapViewport::kZoomLadder index: style, class filter and tile zoom
  float lineScale;  // extra width for streets, which would look like threads this close
};

// 0.25 is the limit: any closer and the far corner of a z13 tile leaves the engine's 16-bit screen
// coordinates (4892 m / 0.25 x the 1.5 UI scale = 29,350 pixels). Tiles are also stored in whole metres.
inline constexpr Level LEVELS[] = {
    {0.25, 0, 2.5f},  // *
    {0.5, 0, 1.6f},   // *
    {1.0, 0, 1.0f},
    {1.75, 0, 1.0f},  // *
    {3.0, 1, 1.0f},
    {6.0, 2, 1.0f},
    {12.0, 3, 1.0f},
    {20.0, 4, 1.0f},
    {32.0, 5, 1.0f},
    {45.0, 6, 1.0f},
    {67.5, 6, 1.0f},  // *
};
inline constexpr int COUNT = sizeof(LEVELS) / sizeof(LEVELS[0]);
inline constexpr int START = 4;

inline const Level& at(const int level) { return LEVELS[std::clamp(level, 0, COUNT - 1)]; }

// Mercator metres per logical pixel at a latitude.
inline double mercPerPx(const int level, const double lat) {
  return at(level).mpp / std::cos(lat * 3.14159265358979323846 / 180.0);
}

}  // namespace MapZoom
