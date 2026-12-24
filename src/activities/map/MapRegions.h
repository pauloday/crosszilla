#pragma once

#include <string>
#include <vector>

// The maps on the card. tools/maps/build_map_tiles.py writes one small text file per
// area, /maps/areas/<name>.area, with name=, lat= and lon= lines; the tiles of
// every area share /maps/base.
struct MapRegion {
  std::string name;
  double lat = 0.0;
  double lon = 0.0;
};

namespace MapRegions {
inline constexpr char ROOT[] = "/maps";
inline constexpr char AREAS_DIR[] = "/maps/areas";
// Not .txt: the Library lists those as books.
inline constexpr char AREA_EXTENSION[] = ".area";
inline constexpr size_t MAX_REGIONS = 24;

// Parses one area file. False when a coordinate is missing, malformed or off the map.
bool parse(const std::string& text, MapRegion& out);
// Every area on the card, sorted by name.
std::vector<MapRegion> load();
}  // namespace MapRegions
