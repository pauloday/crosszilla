#include "MapSearch.h"

#include <HalStorage.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "MapRegions.h"
#include "MapTileGrid.h"
#include "MapView.h"
#include "activities/wiki/PwaReader.h"
#include "activities/wiki/WikiFold.h"

namespace {
constexpr size_t MATCHES_MAX = 200;  // in one file
constexpr double TILE_SIZE = MapTileGrid::kWorldSizeM / (1u << MapPlaceSource::TILE_Z);

// The numbers that the files or folders in `folder` are named after.
std::vector<uint32_t> numbersIn(const std::string& folder, const bool folders) {
  std::vector<uint32_t> out;
  auto dir = Storage.open(folder.c_str());
  if (!dir || !dir.isDirectory()) return out;
  char name[32];
  for (auto file = dir.openNextFile(); file; file = dir.openNextFile()) {
    const bool isFolder = file.isDirectory();
    file.getName(name, sizeof(name));
    file.close();
    char* end = nullptr;
    const unsigned long number = strtoul(name, &end, 10);
    if (isFolder != folders || end == name || number >= 1u << MapPlaceSource::TILE_Z) continue;
    if (std::string(end) != (folders ? "" : ".poi")) continue;
    out.push_back(static_cast<uint32_t>(number));
  }
  return out;
}
}  // namespace

std::unique_ptr<MapSearch> MapSearch::begin(const std::string& wanted) {
  auto search = makeUniqueNoThrow<MapSearch>();
  if (search) search->wanted_ = wanted;
  return search;
}

void MapSearch::listFiles() {
  listed_ = true;
  int step = 0;
  if (!mapview::load(mercX_, mercY_, step)) {
    const auto regions = MapRegions::load();
    if (!regions.empty()) MapProjection::lonLatToMerc(regions[0].lat, regions[0].lon, mercX_, mercY_);
  }
  const std::string root = std::string(MapRegions::ROOT) + "/points/" + std::to_string(MapPlaceSource::TILE_Z);
  for (const uint32_t col : numbersIn(root, true)) {
    const double dx = MapTileGrid::tileColOriginX(MapPlaceSource::TILE_Z, col) + TILE_SIZE / 2 - mercX_;
    for (const uint32_t row : numbersIn(root + "/" + std::to_string(col), false)) {
      const double dy = MapTileGrid::tileRowOriginY(MapPlaceSource::TILE_Z, row) - TILE_SIZE / 2 - mercY_;
      files_.push_back({col, row, std::hypot(dx, dy)});
    }
  }
  std::sort(files_.begin(), files_.end(), [](const File& a, const File& b) { return a.distance > b.distance; });
}

bool MapSearch::step(std::vector<MapPlaceSource::Place>& found) {
  if (!listed_) {
    listFiles();
    return !files_.empty();
  }
  if (open_) {
    if (places_.nextNames([this](const MapPlaceSource::Id& id, const char* name) {
          if (matches_.size() < MATCHES_MAX && wiki::startsWord(wiki::foldKey(name), wanted_)) matches_.push_back(id);
        })) {
      return true;
    }
    open_ = false;
    const size_t first = found.size();
    for (const auto& id : matches_) {
      MapPlaceSource::Place place;
      if (places_.read(MapRegions::ROOT, id, place)) found.push_back(std::move(place));
    }
    matches_.clear();
    std::sort(found.begin() + static_cast<long>(first), found.end(), [this](const auto& a, const auto& b) {
      return std::hypot(a.mercX - mercX_, a.mercY - mercY_) < std::hypot(b.mercX - mercX_, b.mercY - mercY_);
    });
    return !files_.empty();
  }
  if (files_.empty()) return false;
  const File next = files_.back();
  files_.pop_back();
  open_ = places_.beginNames(MapRegions::ROOT, next.col, next.row);
  return open_ || !files_.empty();
}
