#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "RouteFile.h"

// The directions on the card: the .route files of /directions, and apart from them how far each one is followed. A file
// that another one replaces starts anew.
namespace directions {

struct Saved {
  std::string file;  // its name in the folder
  std::string name;
  Mode mode = Mode::Walk;
  bool good = false;  // it can be read
  int steps = 0;
  int done = 0;  // of them
  double metres = 0;
  double seconds = 0;
  bool rides = false;
};

// The one being followed, those that were not opened yet, and then the last one opened first. Takes the .route files from the top folder of
// the card into the folder first: that is where files from a phone or a computer end up.
std::vector<Saved> list();

// False when it cannot be read. `done`: how many of its steps are crossed off.
bool open(const std::string& file, Trip& trip, int& done);
// For the trip opened last.
void setDone(int done);
bool remove(const std::string& file);

}  // namespace directions
