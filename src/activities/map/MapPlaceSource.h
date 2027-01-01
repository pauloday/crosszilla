#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "IFileSource.h"
#include "IMapPointSource.h"
#include "MapProjection.h"

// The places (stations, pharmacies, water, peaks...) around a viewport, read from the .poi files on the card:
// one per z10 tile, cut into 8 x 8 cells that are read and checked one by one (docs/map-places-format.md).
//
// Drawing allocates nothing; read(), for one place, fills strings. About 7 KB, so the caller owns it as a member.
class MapPlaceSource : public IMapPointSource {
 public:
  static constexpr uint8_t TILE_Z = 10;

  // Where a place is on the card.
  struct Id {
    uint32_t col = 0;
    uint32_t row = 0;
    uint32_t record = UINT32_MAX;  // in the file
    bool valid() const { return record != UINT32_MAX; }
    bool operator==(const Id& o) const { return col == o.col && row == o.row && record == o.record; }
  };

  // Everything the card has about one place.
  struct Place {
    Id id;
    double mercX = 0.0;
    double mercY = 0.0;
    MapPointKind kind = MapPointKind::Unknown;
    uint8_t category = 0;
    uint8_t flags = 0;
    int16_t ele = kPointEleUnknown;
    std::string name;
    std::string details;  // "key=value" lines (docs/map-places-format.md); empty in older files
  };

  struct Config {
    const char* rootDir = nullptr;  // holds points/10/<col>/<row>.poi; not copied
    int16_t screenWidth = 0;
    int16_t screenHeight = 0;
    int16_t marginPx = 0;  // how far past the screen a place may still draw something
    // Bit = category id. A category outside its mask is skipped, and so is one this build does not know.
    uint32_t safetyCategories = 0;
    uint32_t landmarkCategories = 0;
    // The highest rank to show of each kind.
    uint8_t safetyRankMax = 0;
    uint8_t landmarkRankMax = 0;
    bool landmarkNames = false;
    Id leaveOut;  // the selected place, which the screen draws itself
  };

  MapPlaceSource(IFileSource& file, const MapProjection& projection) : file_(file), projection_(projection) {}

  // Call after the projection is set. Opens nothing yet.
  void begin(const Config& config);

  bool beginMapPoints() override;
  bool nextMapPoint(MapPointRef& out) override;

  // The place nextMapPoint() gave last.
  Id lastPlace() const { return {col_, row_, cell_->first + record_ - 1}; }

  // One place by itself. Ends a walk that is going on. False when it is not there or damaged; damaged details are
  // left empty.
  bool read(const char* rootDir, const Id& id, Place& out);

  // The places of one file by their names, a cell at a time. Both end a walk that is going on. nextNames() is false
  // after the last cell.
  bool beginNames(const char* rootDir, uint32_t col, uint32_t row);
  bool nextNames(const std::function<void(const Id& id, const char* name)>& use);

  // Since beginMapPoints().
  uint32_t placesEmitted() const { return emitted_; }
  uint32_t damagedParts() const { return damaged_; }  // files or cells that failed their checks

 private:
  static constexpr uint32_t CELL_GRID = 8;
  static constexpr uint32_t CELLS = CELL_GRID * CELL_GRID;
  static constexpr size_t HEADER_LEN = 64;
  static constexpr size_t CELL_LEN = 24;
  static constexpr size_t RECORD_LEN = 16;
  static constexpr size_t DETAIL_LEN = 12;
  static constexpr uint32_t MAX_DETAILS = 4096;
  static constexpr uint32_t MAX_NAMES = 1024 * 1024;  // of a cell; more is a damaged file
  static constexpr size_t BLOCK_LEN = 256 * RECORD_LEN;

  // As in the file.
  struct Cell {
    uint32_t first;
    uint32_t count;
    uint32_t recordsCrc;
    uint32_t namesOffset;  // inside the names block
    uint32_t namesLength;
    uint32_t namesCrc;
  };
  static_assert(sizeof(Cell) == CELL_LEN);

  enum class Names : uint8_t { Unchecked, Good, Bad };

  bool openNextTile();
  bool openFile(const char* rootDir, uint32_t col, uint32_t row);
  bool readDetails(uint32_t record, std::string& out);
  bool openTile(uint32_t col, uint32_t row);
  bool openNextCell();
  bool cellInView(uint32_t cell) const;
  bool readAt(uint32_t offset, void* buf, size_t len);
  bool checkRun(uint32_t offset, uint32_t length, uint32_t crc);
  bool loadBlock(uint32_t record);  // of the open cell
  bool wanted(uint8_t kind, uint8_t category, uint8_t rank) const;
  const char* readName(uint32_t offset, uint8_t length);

  IFileSource& file_;
  const MapProjection& projection_;
  Config config_;

  // The screen and its margin, in Mercator metres.
  double west_ = 0.0;
  double south_ = 0.0;
  double east_ = 0.0;
  double north_ = 0.0;
  uint32_t col0_ = 0;
  uint32_t row0_ = 0;
  uint32_t col1_ = 0;
  uint32_t row1_ = 0;

  uint32_t nextTile_ = 0;
  bool tileOpen_ = false;
  uint32_t col_ = 0;
  uint32_t row_ = 0;
  uint32_t records_ = 0;
  uint32_t detailsAt_ = 0;
  int32_t originX_ = 0;
  int32_t originY_ = 0;
  uint32_t namesAt_ = 0;
  uint32_t nextCell_ = 0;
  const Cell* cell_ = nullptr;
  uint32_t record_ = 0;  // the next one, inside the cell
  uint32_t blockFirst_ = 0;
  uint32_t blockCount_ = 0;
  Names names_ = Names::Unchecked;
  std::vector<char> cellNames_;  // of nextNames()

  uint32_t emitted_ = 0;
  uint32_t damaged_ = 0;

  Cell cells_[CELLS] = {};
  uint8_t block_[BLOCK_LEN] = {};
  uint8_t scratch_[1024] = {};  // to check a run of bytes that is not wanted in memory
  char name_[kPointNameMaxBytes + 1] = "";
};
