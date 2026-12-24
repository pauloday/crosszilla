#pragma once

#include <cstdint>

#include "MapPointMarks.h"
#include "MapPointTypes.h"
#include "MapZoom.h"

// Which places the map shows at a zoom level. A city has hundreds, so the further out, the fewer kinds. The levels
// of landmarks (castles, peaks, museums...) are in data/mapstyle.json.
namespace MapPlaceLevels {

struct Shown {
  uint32_t categories = 0;  // bit = MapSafetyCategory id
  uint8_t rankMax = 0;      // transport: 0 stations, 1 metro and tram stops, 2 bus stops
};

inline constexpr uint32_t categoryBit(const MapSafetyCategory category) { return 1u << static_cast<uint8_t>(category); }

inline Shown at(const int level) {
  const double mpp = MapZoom::at(level).mpp;
  // A category without a symbol is not drawn.
  uint32_t categories = MapPointMarks::symbolCategories();
  if (mpp > 20.0) return {};
  if (mpp > 2.0) {  // the ones a city is full of; they would crowd out the names
    categories &= ~(categoryBit(MapSafetyCategory::Lodging) | categoryBit(MapSafetyCategory::Pharmacy) |
                    categoryBit(MapSafetyCategory::Shop));
  }
  if (mpp > 6.0) {
    categories &= categoryBit(MapSafetyCategory::Hut) | categoryBit(MapSafetyCategory::Hospital) |
                  categoryBit(MapSafetyCategory::Transport);
  }
  return {categories, static_cast<uint8_t>(mpp <= 1.0 ? 2 : mpp <= 3.0 ? 1 : 0)};
}

}  // namespace MapPlaceLevels
