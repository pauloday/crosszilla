#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// A .route file: the way to a place, turn by turn (docs/directions.md).
namespace directions {

enum class Mode : uint8_t { Walk, Bike, Drive, Bus, Train, Ferry };

enum class Turn : uint8_t {
  None,  // only a text
  Start,
  Straight,
  Left,
  Right,
  SlightLeft,
  SlightRight,
  SharpLeft,
  SharpRight,
  KeepLeft,
  KeepRight,
  Back,
  Merge,
  ExitLeft,
  ExitRight,
  Roundabout,
  Stairs,
  Elevator,
  Board,
  GetOff,
  Arrive,
};

// Web Mercator, in tenths of a metre.
struct Point {
  int32_t x = 0;
  int32_t y = 0;
};

struct Step {
  Turn turn = Turn::None;
  Mode mode = Mode::Walk;
  std::string road;
  std::string text;    // the whole instruction, as the sender wrote it
  std::string place;   // the stop where one gets on or off
  std::string route;   // "C", the line to get on
  std::string toward;  // and where it goes
  int metres = -1;     // to the next step; -1: not known
  int seconds = -1;
  int stops = -1;
  int at = -1;  // minutes from the first midnight of the trip
  // What follows is worked out.
  int off = -1;        // `at` of the end of a ride
  double metresTo = 0;  // from the start to here
  double secondsTo = 0;
  size_t first = 0;  // of the points to the next step
  size_t points = 0;
  bool placed = false;  // `where` is known
  Point where;
};

struct Trip {
  std::string name;
  std::string from;
  std::string to;
  Mode mode = Mode::Walk;  // what one remembers it by: the ride when there is one, or else the longest part
  std::vector<Step> steps;
  std::vector<Point> points;
  double metres = 0;
  double seconds = 0;
  int leave = -1;      // like Step::at
  bool rides = false;  // by bus or train, where the times count and not the distances

  // How far along the way a step is, 0 to 1.
  double along(size_t step) const;
  bool hasMap() const { return points.size() > 1; }
};

// False when there is no step in it. What it does not know it skips.
bool parse(std::string_view text, Trip& trip);

}  // namespace directions
