#pragma once

#include <string>
#include <vector>

// A place the reader marked on the map.
struct MapMarker {
  std::string name;
  double lat = 0.0;
  double lon = 0.0;
};

// The markers, kept on the card in /.crosspoint/map_markers.txt: one line each, latitude, longitude and name.
namespace MapMarkers {
inline constexpr size_t MAX_NAME = 40;

std::vector<MapMarker> load();
bool save(const std::vector<MapMarker>& markers);
}  // namespace MapMarkers
