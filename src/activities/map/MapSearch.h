#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "HalFileSource.h"
#include "MapPlaceSource.h"
#include "MapProjection.h"

// Looks for places on the card by their names, one file after another, those nearest to what the map shows first.
class MapSearch {
 public:
  // `wanted` is a fold key.
  static std::unique_ptr<MapSearch> begin(const std::string& wanted);

  // The next part. False after the last one.
  bool step(std::vector<MapPlaceSource::Place>& found);

 private:
  struct File {
    uint32_t col;
    uint32_t row;
    double distance;
  };

  void listFiles();

  std::string wanted_;
  double mercX_ = 0.0;
  double mercY_ = 0.0;
  HalFileSource file_;
  MapProjection projection_;
  MapPlaceSource places_{file_, projection_};
  std::vector<File> files_;  // the nearest one last
  bool listed_ = false;
  bool open_ = false;
  std::vector<MapPlaceSource::Id> matches_;  // in the open file
};
