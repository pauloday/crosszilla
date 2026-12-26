#pragma once

#include <cstdint>
#include <string>

// What the radio is used for now, for the line in the quick settings. Wi-Fi, Bluetooth files, headphones and the page turner take
// turns with the one radio, so there is at most one. What uses it turns it on and off by itself.
namespace radiouse {

enum class Kind : uint8_t { None, Wifi, Headphones, PageTurner, Files };

struct Use {
  Kind kind = Kind::None;
  std::string name;     // what uses it: a screen, or the device
  std::string detail;   // when it goes off by itself, or that it still connects
  bool operator==(const Use& o) const { return kind == o.kind && name == o.name && detail == o.detail; }
};

// Looks again, a few times a second unless `force`. Loop task. The version changes with what current() says.
uint32_t refresh(bool force = false);
// As last looked at. Any task.
Use current();
// Ends it: the screen that uses Wi-Fi closes, the headphones disconnect, the page turner is off until a book is opened.
// Loop task.
void end(Kind kind);

}  // namespace radiouse
