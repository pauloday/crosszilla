#include "MapRegions.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>

std::vector<MapRegion> MapRegions::load() {
  std::vector<MapRegion> regions;
  auto dir = Storage.open(AREAS_DIR);
  if (!dir || !dir.isDirectory()) return regions;
  char name[128];
  for (auto file = dir.openNextFile(); file && regions.size() < MAX_REGIONS; file = dir.openNextFile()) {
    const bool folder = file.isDirectory();
    file.getName(name, sizeof(name));
    file.close();
    const std::string fileName = name;
    // macOS leaves ._name.txt beside every file it copies.
    if (folder || fileName[0] == '.' || !fileName.ends_with(AREA_EXTENSION)) continue;
    std::string text;
    MapRegion region;
    if (Storage.readFileToString("MAP", std::string(AREAS_DIR) + "/" + fileName, 1024, text) && parse(text, region)) {
      regions.push_back(std::move(region));
    } else {
      LOG_ERR("MAP", "Skipping map area %s", name);
    }
  }
  std::sort(regions.begin(), regions.end(), [](const MapRegion& a, const MapRegion& b) { return a.name < b.name; });
  return regions;
}
