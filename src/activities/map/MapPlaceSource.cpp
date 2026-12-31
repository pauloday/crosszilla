#include "MapPlaceSource.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "MapCrc32.h"
#include "MapTileGrid.h"

namespace {
constexpr char MAGIC[4] = {'C', 'G', 'P', 'O'};
constexpr uint16_t VERSION = 1;
constexpr size_t MAX_PATH = 160;

template <typename T>
T field(const uint8_t* bytes, const size_t offset) {
  T value;
  std::memcpy(&value, bytes + offset, sizeof(value));
  return value;
}

bool hasBit(const uint32_t mask, const uint8_t bit) { return bit < 32 && ((mask >> bit) & 1u) != 0; }
}  // namespace

void MapPlaceSource::begin(const Config& config) {
  config_ = config;
  const auto left = static_cast<int16_t>(-config.marginPx);
  const auto right = static_cast<int16_t>(config.screenWidth + config.marginPx);
  const auto bottom = static_cast<int16_t>(config.screenHeight + config.marginPx);
  // All four corners, so that a turned map works too.
  bool first = true;
  for (const int16_t x : {left, right}) {
    for (const int16_t y : {left, bottom}) {
      double mercX = 0.0;
      double mercY = 0.0;
      projection_.screenToMerc(x, y, mercX, mercY);
      west_ = first ? mercX : std::min(west_, mercX);
      east_ = first ? mercX : std::max(east_, mercX);
      south_ = first ? mercY : std::min(south_, mercY);
      north_ = first ? mercY : std::max(north_, mercY);
      first = false;
    }
  }
  MapTileGrid::mercToTileColRow(west_, north_, TILE_Z, col0_, row0_);
  MapTileGrid::mercToTileColRow(east_, south_, TILE_Z, col1_, row1_);
}

bool MapPlaceSource::beginMapPoints() {
  file_.close();
  nextTile_ = 0;
  tileOpen_ = false;
  cell_ = nullptr;
  emitted_ = 0;
  damaged_ = 0;
  return config_.rootDir != nullptr && (config_.safetyCategories != 0 || config_.landmarkCategories != 0);
}

bool MapPlaceSource::readAt(const uint32_t offset, void* buf, const size_t len) {
  return file_.seek(offset) && file_.read(buf, len) == static_cast<int>(len);
}

bool MapPlaceSource::openFile(const char* rootDir, const uint32_t col, const uint32_t row) {
  char path[MAX_PATH];
  const int length = std::snprintf(path, sizeof(path), "%s/points/%u/%u/%u.poi", rootDir, static_cast<unsigned>(TILE_Z),
                                   static_cast<unsigned>(col), static_cast<unsigned>(row));
  return length >= 0 && length < static_cast<int>(sizeof(path)) && file_.open(path);
}

bool MapPlaceSource::openNextTile() {
  const uint32_t cols = col1_ - col0_ + 1;
  const uint32_t tiles = cols * (row1_ - row0_ + 1);
  while (nextTile_ < tiles) {
    const uint32_t col = col0_ + nextTile_ % cols;
    const uint32_t row = row0_ + nextTile_ / cols;
    ++nextTile_;
    if (!openFile(config_.rootDir, col, row)) continue;  // no places here
    if (openTile(col, row)) return true;
    ++damaged_;
    file_.close();
  }
  return false;
}

bool MapPlaceSource::openTile(const uint32_t col, const uint32_t row) {
  uint8_t header[HEADER_LEN];
  if (!readAt(0, header, sizeof(header)) || !readAt(HEADER_LEN, cells_, sizeof(cells_))) return false;
  if (std::memcmp(header, MAGIC, sizeof(MAGIC)) != 0 || field<uint16_t>(header, 4) != VERSION ||
      field<uint16_t>(header, 6) != HEADER_LEN) {
    return false;
  }
  uint32_t crc = MapCrc32::update(MapCrc32::kInit, header, 60);
  crc = MapCrc32::final(MapCrc32::update(crc, reinterpret_cast<const uint8_t*>(cells_), sizeof(cells_)));
  if (crc != field<uint32_t>(header, 60)) return false;
  if (field<uint32_t>(header, 8) != TILE_Z || field<uint32_t>(header, 12) != col ||
      field<uint32_t>(header, 16) != row) {
    return false;
  }
  col_ = col;
  row_ = row;
  originX_ = field<int32_t>(header, 20);
  originY_ = field<int32_t>(header, 24);
  const uint32_t records = field<uint32_t>(header, 44);
  namesAt_ = field<uint32_t>(header, 48);
  const uint32_t namesLength = field<uint32_t>(header, 52);
  if (namesAt_ != HEADER_LEN + sizeof(cells_) + static_cast<uint64_t>(records) * RECORD_LEN) return false;
  records_ = records;
  detailsAt_ = field<uint32_t>(header, 56);
  if (detailsAt_ != 0 && detailsAt_ != static_cast<uint64_t>(namesAt_) + namesLength) detailsAt_ = 0;
  for (const Cell& cell : cells_) {
    if (static_cast<uint64_t>(cell.first) + cell.count > records) return false;
    if (static_cast<uint64_t>(cell.namesOffset) + cell.namesLength > namesLength) return false;
  }
  // Nothing in the whole file for this zoom level: no need to look at its cells.
  if ((field<uint32_t>(header, 36) & config_.safetyCategories) == 0 &&
      (field<uint32_t>(header, 40) & config_.landmarkCategories) == 0) {
    nextCell_ = CELLS;
  } else {
    nextCell_ = 0;
  }
  return true;
}

bool MapPlaceSource::cellInView(const uint32_t cell) const {
  const double size = MapTileGrid::kWorldSizeM / (1u << TILE_Z) / CELL_GRID;
  const double west = originX_ + (cell % CELL_GRID) * size;
  const double north = originY_ - (cell / CELL_GRID) * size;
  constexpr double ROUNDING = 2.0;  // places are stored in whole metres
  return west - ROUNDING <= east_ && west + size + ROUNDING >= west_ && north + ROUNDING >= south_ &&
         north - size - ROUNDING <= north_;
}

bool MapPlaceSource::checkRun(uint32_t offset, uint32_t length, const uint32_t crc) {
  if (!file_.seek(offset)) return false;
  uint32_t running = MapCrc32::kInit;
  while (length > 0) {
    const size_t part = std::min<size_t>(length, sizeof(scratch_));
    if (file_.read(scratch_, part) != static_cast<int>(part)) return false;
    running = MapCrc32::update(running, scratch_, part);
    length -= part;
  }
  return MapCrc32::final(running) == crc;
}

bool MapPlaceSource::loadBlock(const uint32_t record) {
  blockFirst_ = record;
  blockCount_ = std::min<uint32_t>(cell_->count - record, BLOCK_LEN / RECORD_LEN);
  return readAt(HEADER_LEN + sizeof(cells_) + (cell_->first + record) * RECORD_LEN, block_, blockCount_ * RECORD_LEN);
}

bool MapPlaceSource::openNextCell() {
  while (nextCell_ < CELLS) {
    const uint32_t index = nextCell_++;
    if (cells_[index].count == 0 || !cellInView(index)) continue;
    cell_ = &cells_[index];
    record_ = 0;
    names_ = Names::Unchecked;
    const uint32_t length = cell_->count * RECORD_LEN;
    // Checked before any of it is drawn. A cell of one block, which is most of them, is read once.
    const bool good = length <= BLOCK_LEN ? loadBlock(0) && MapCrc32::of(block_, length) == cell_->recordsCrc
                                          : checkRun(HEADER_LEN + sizeof(cells_) + cell_->first * RECORD_LEN, length,
                                                     cell_->recordsCrc) &&
                                                loadBlock(0);
    if (good) return true;
    ++damaged_;
  }
  cell_ = nullptr;
  return false;
}

bool MapPlaceSource::wanted(const uint8_t kind, const uint8_t category, const uint8_t rank) const {
  switch (static_cast<MapPointKind>(kind)) {
    case MapPointKind::Safety:
      return rank <= config_.safetyRankMax && hasBit(config_.safetyCategories, category);
    case MapPointKind::Landmark:
      return rank <= config_.landmarkRankMax && hasBit(config_.landmarkCategories, category);
    case MapPointKind::Unknown:
      break;
  }
  return false;
}

const char* MapPlaceSource::readName(const uint32_t offset, const uint8_t length) {
  if (length == 0 || length > kPointNameMaxBytes || names_ == Names::Bad) return nullptr;
  if (offset < cell_->namesOffset ||
      static_cast<uint64_t>(offset) + length > static_cast<uint64_t>(cell_->namesOffset) + cell_->namesLength) {
    return nullptr;
  }
  if (names_ == Names::Unchecked) {
    names_ = checkRun(namesAt_ + cell_->namesOffset, cell_->namesLength, cell_->namesCrc) ? Names::Good : Names::Bad;
    if (names_ == Names::Bad) {
      ++damaged_;
      return nullptr;
    }
  }
  if (!readAt(namesAt_ + offset, name_, length)) return nullptr;
  name_[length] = '\0';
  return name_;
}

bool MapPlaceSource::nextMapPoint(MapPointRef& out) {
  const uint8_t lastRank = std::max(config_.safetyRankMax, config_.landmarkRankMax);
  while (true) {
    if (cell_ == nullptr) {
      if (!tileOpen_ && !openNextTile()) return false;
      tileOpen_ = true;
      if (!openNextCell()) {
        file_.close();
        tileOpen_ = false;
        continue;
      }
    }
    if (record_ >= cell_->count) {
      cell_ = nullptr;
      continue;
    }
    if (record_ >= blockFirst_ + blockCount_ && !loadBlock(record_)) {
      ++damaged_;
      cell_ = nullptr;
      continue;
    }
    const uint8_t* record = block_ + (record_ - blockFirst_) * RECORD_LEN;
    ++record_;
    const uint8_t kind = record[4];
    const uint8_t category = record[5];
    const uint8_t rank = record[7];
    if (rank > lastRank) {  // a cell is in order of rank
      cell_ = nullptr;
      continue;
    }
    if (!wanted(kind, category, rank) || lastPlace() == config_.leaveOut) continue;

    MapPointRef point;
    projection_.projectMercWide(static_cast<double>(originX_) + field<uint16_t>(record, 0),
                                static_cast<double>(originY_) - field<uint16_t>(record, 2), point.x, point.y);
    if (point.x < -config_.marginPx || point.y < -config_.marginPx ||
        point.x > config_.screenWidth + config_.marginPx || point.y > config_.screenHeight + config_.marginPx) {
      continue;
    }
    point.kind = static_cast<MapPointKind>(kind);
    point.category = category;
    point.flags = record[6];
    point.rank = rank;
    point.ele = field<int16_t>(record, 8);
    if (config_.landmarkNames && point.kind == MapPointKind::Landmark) {
      point.name = readName(field<uint32_t>(record, 12), record[10]);
    }
    out = point;
    ++emitted_;
    return true;
  }
}

bool MapPlaceSource::beginNames(const char* rootDir, const uint32_t col, const uint32_t row) {
  file_.close();
  tileOpen_ = false;
  cell_ = nullptr;
  if (!openFile(rootDir, col, row)) return false;
  if (openTile(col, row)) {
    nextCell_ = 0;
    return true;
  }
  file_.close();
  return false;
}

bool MapPlaceSource::nextNames(const std::function<void(const Id& id, const char* name)>& use) {
  while (nextCell_ < CELLS && cells_[nextCell_].count == 0) ++nextCell_;
  if (nextCell_ >= CELLS) {
    std::vector<char>().swap(cellNames_);
    file_.close();
    return false;
  }
  cell_ = &cells_[nextCell_++];
  const uint32_t length = cell_->namesLength;
  if (length > 0 && length <= MAX_NAMES) {
    cellNames_.resize(length);
    if (readAt(namesAt_ + cell_->namesOffset, cellNames_.data(), length) &&
        MapCrc32::of(reinterpret_cast<const uint8_t*>(cellNames_.data()), length) == cell_->namesCrc) {
      for (uint32_t i = 0; i < cell_->count; ++i) {
        if (i % (BLOCK_LEN / RECORD_LEN) == 0 && !loadBlock(i)) break;
        const uint8_t* record = block_ + (i - blockFirst_) * RECORD_LEN;
        const uint8_t size = record[10];
        const uint32_t offset = field<uint32_t>(record, 12);
        if (size == 0 || size > kPointNameMaxBytes || offset < cell_->namesOffset ||
            static_cast<uint64_t>(offset) + size > static_cast<uint64_t>(cell_->namesOffset) + length) {
          continue;
        }
        std::memcpy(name_, cellNames_.data() + (offset - cell_->namesOffset), size);
        name_[size] = '\0';
        use({col_, row_, cell_->first + i}, name_);
      }
    }
  }
  cell_ = nullptr;
  return true;
}

bool MapPlaceSource::read(const char* rootDir, const Id& id, Place& out) {
  file_.close();
  tileOpen_ = false;
  cell_ = nullptr;
  if (!openFile(rootDir, id.col, id.row)) return false;
  bool good = openTile(id.col, id.row) && id.record < records_;
  if (good) {
    const Cell* cell = std::find_if(
        cells_, cells_ + CELLS, [&id](const Cell& c) { return id.record >= c.first && id.record - c.first < c.count; });
    good = cell != cells_ + CELLS &&
           checkRun(HEADER_LEN + sizeof(cells_) + cell->first * RECORD_LEN, cell->count * RECORD_LEN, cell->recordsCrc);
    if (good) cell_ = cell;
  }
  uint8_t record[RECORD_LEN];
  good = good && readAt(HEADER_LEN + sizeof(cells_) + id.record * RECORD_LEN, record, sizeof(record));
  if (good) {
    out.id = id;
    out.mercX = static_cast<double>(originX_) + field<uint16_t>(record, 0);
    out.mercY = static_cast<double>(originY_) - field<uint16_t>(record, 2);
    out.kind = static_cast<MapPointKind>(record[4]);
    out.category = record[5];
    out.flags = record[6];
    out.ele = field<int16_t>(record, 8);
    names_ = Names::Unchecked;
    const char* name = readName(field<uint32_t>(record, 12), record[10]);
    out.name = name ? name : "";
    if (!readDetails(id.record, out.details)) out.details.clear();
  }
  cell_ = nullptr;
  file_.close();
  return good;
}

bool MapPlaceSource::readDetails(const uint32_t record, std::string& out) {
  out.clear();
  if (detailsAt_ == 0) return true;
  uint8_t entry[DETAIL_LEN];
  if (!readAt(detailsAt_ + record * DETAIL_LEN, entry, sizeof(entry))) return false;
  const uint32_t length = field<uint32_t>(entry, 4);
  if (length == 0) return true;
  if (length > MAX_DETAILS) return false;
  out.resize(length);
  return readAt(detailsAt_ + records_ * DETAIL_LEN + field<uint32_t>(entry, 0), &out[0], length) &&
         MapCrc32::of(reinterpret_cast<const uint8_t*>(out.data()), length) == field<uint32_t>(entry, 8);
}
