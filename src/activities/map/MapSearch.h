#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "HalFileSource.h"
#include "MapPlaceSource.h"
#include "MapProjection.h"
#include "MapTileReader.h"

// Looks for towns and then for places on the card by their names, one file after another, those nearest to what the
// map shows first.
class MapSearch {
 public:
  struct Town {
    std::string name;
    double mercX = 0.0;
    double mercY = 0.0;
    uint8_t rank = 0;  // 0 for a city, 1 for a town, 2 for a village
  };
  // `wanted` is a fold key.
  static std::unique_ptr<MapSearch> begin(const std::string& wanted);

  // The next part. False after the last one.
  bool step(std::vector<Town>& towns, std::vector<MapPlaceSource::Place>& places);

 private:
  struct File {
    uint32_t col;
    uint32_t row;
    double distance;
  };

  // The files of `folder`, <col>/<row><extension>, the nearest one last.
  std::vector<File> filesIn(const char* folder, uint8_t z, const char* extension) const;
  void listFiles();
  void readTowns(const File& file, std::vector<Town>& towns);

  std::string wanted_;
  double mercX_ = 0.0;
  double mercY_ = 0.0;
  HalFileSource file_;
  MapProjection projection_;
  MapPlaceSource places_{file_, projection_};
  MapTileReader tile_;
  std::vector<File> townFiles_;  // the nearest one last
  std::vector<File> files_;      // of places, the same
  bool listed_ = false;
  bool open_ = false;
  std::vector<MapPlaceSource::Id> matches_;  // in the open file
};
