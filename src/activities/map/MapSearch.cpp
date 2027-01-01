#include "MapSearch.h"

#include <HalStorage.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>

#include "MapRegions.h"
#include "MapTileGrid.h"
#include "MapView.h"
#include "activities/wiki/PwaReader.h"
#include "activities/wiki/WikiFold.h"

namespace {
constexpr size_t MATCHES_MAX = 200;  // in one file
// The widest map tiles have the names of cities, towns and villages, so they are the fewest files to read.
constexpr uint8_t TOWN_Z = 11;
constexpr uint8_t TOWN_RANK_MAX = 2;

// The numbers that the files with this extension, or the folders without one, in `folder` are named after.
std::vector<uint32_t> numbersIn(const std::string& folder, const uint8_t z, const char* extension) {
  std::vector<uint32_t> out;
  auto dir = Storage.open(folder.c_str());
  if (!dir || !dir.isDirectory()) return out;
  const bool folders = extension[0] == '\0';
  char name[32];
  for (auto file = dir.openNextFile(); file; file = dir.openNextFile()) {
    const bool isFolder = file.isDirectory();
    file.getName(name, sizeof(name));
    file.close();
    char* end = nullptr;
    const unsigned long number = strtoul(name, &end, 10);
    if (isFolder != folders || end == name || number >= 1u << z || strcmp(end, extension) != 0) continue;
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

std::vector<MapSearch::File> MapSearch::filesIn(const char* folder, const uint8_t z, const char* extension) const {
  std::vector<File> files;
  const double half = MapTileGrid::kWorldSizeM / (1u << z) / 2;
  const std::string root = std::string(MapRegions::ROOT) + "/" + folder + "/" + std::to_string(z);
  for (const uint32_t col : numbersIn(root, z, "")) {
    const double dx = MapTileGrid::tileColOriginX(z, col) + half - mercX_;
    for (const uint32_t row : numbersIn(root + "/" + std::to_string(col), z, extension)) {
      const double dy = MapTileGrid::tileRowOriginY(z, row) - half - mercY_;
      files.push_back({col, row, std::hypot(dx, dy)});
    }
  }
  std::sort(files.begin(), files.end(), [](const File& a, const File& b) { return a.distance > b.distance; });
  return files;
}

void MapSearch::listFiles() {
  listed_ = true;
  int step = 0;
  if (!mapview::load(mercX_, mercY_, step)) {
    const auto regions = MapRegions::load();
    if (!regions.empty()) MapProjection::lonLatToMerc(regions[0].lat, regions[0].lon, mercX_, mercY_);
  }
  townFiles_ = filesIn("base", TOWN_Z, ".tib");
  files_ = filesIn("points", MapPlaceSource::TILE_Z, ".poi");
}

void MapSearch::readTowns(const File& file, std::vector<Town>& towns) {
  char path[64];
  snprintf(path, sizeof(path), "%s/base/%u/%u/%u.tib", MapRegions::ROOT, static_cast<unsigned>(TOWN_Z),
           static_cast<unsigned>(file.col), static_cast<unsigned>(file.row));
  if (!tile_.open(file_, path)) return;
  std::vector<Town> found;
  if (tile_.hasLayer(MapTileReader::Layer::Places) && tile_.beginLayer(MapTileReader::Layer::Places)) {
    MapTileReader::PlaceHeader header;
    char name[UINT8_MAX + 1];
    while (tile_.readPlaceHeader(header) && tile_.readPlaceName(header, name, sizeof(name))) {
      if (header.rank > TOWN_RANK_MAX || !wiki::startsWord(wiki::foldKey(name), wanted_)) continue;
      const int32_t scale = 1 << tile_.coordShift();
      found.push_back({name, static_cast<double>(tile_.originX()) + header.x * scale,
                       static_cast<double>(tile_.originY()) - header.y * scale, header.rank});
    }
    // Names from a damaged file are not shown.
    if (tile_.layerCheck() == MapTileReader::LayerCheck::Failed) found.clear();
  }
  tile_.close();
  std::stable_sort(found.begin(), found.end(), [](const Town& a, const Town& b) { return a.rank < b.rank; });
  std::move(found.begin(), found.end(), std::back_inserter(towns));
}

bool MapSearch::step(std::vector<Town>& towns, std::vector<MapPlaceSource::Place>& found) {
  if (!listed_) {
    listFiles();
    return !townFiles_.empty() || !files_.empty();
  }
  if (!townFiles_.empty()) {
    readTowns(townFiles_.back(), towns);
    townFiles_.pop_back();
    return !townFiles_.empty() || !files_.empty();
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
