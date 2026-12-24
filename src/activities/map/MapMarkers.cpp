#include "MapMarkers.h"

#include <HalStorage.h>
#include <Logging.h>

#include <cmath>
#include <cstdio>

namespace {
constexpr char FILE_PATH[] = "/.crosspoint/map_markers.txt";
constexpr char NEW_PATH[] = "/.crosspoint/map_markers.new";
constexpr size_t MAX_FILE = 64 * 1024;
}  // namespace

std::vector<MapMarker> MapMarkers::load() {
  std::vector<MapMarker> markers;
  // The new file alone: power went between the two steps of save().
  const char* path = Storage.exists(FILE_PATH) ? FILE_PATH : NEW_PATH;
  std::string text;
  if (!Storage.exists(path) || !Storage.readFileToString("MAP", path, MAX_FILE, text)) return markers;
  size_t at = 0;
  while (at < text.size()) {
    size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    const std::string line = text.substr(at, end - at);
    at = end + 1;
    MapMarker marker;
    int name = 0;
    if (std::sscanf(line.c_str(), "%lf %lf %n", &marker.lat, &marker.lon, &name) != 2 || name <= 0) continue;
    if (!std::isfinite(marker.lat) || !std::isfinite(marker.lon)) continue;
    if (std::fabs(marker.lat) > 85.1 || std::fabs(marker.lon) > 180.0) continue;
    marker.name = line.substr(name);
    if (!marker.name.empty()) markers.push_back(std::move(marker));
  }
  return markers;
}

bool MapMarkers::save(const std::vector<MapMarker>& markers) {
  std::string text;
  for (const auto& marker : markers) {
    char place[40];
    snprintf(place, sizeof(place), "%.6f %.6f ", marker.lat, marker.lon);
    text += place + marker.name + "\n";
  }
  // Written beside the old file first, so that a power cut never leaves neither.
  bool saved = Storage.writeFile(NEW_PATH, text.c_str());
  if (saved) {
    if (Storage.exists(FILE_PATH)) Storage.remove(FILE_PATH);
    saved = Storage.rename(NEW_PATH, FILE_PATH);
  }
  if (!saved) LOG_ERR("MAP", "Could not save the markers");
  return saved;
}
