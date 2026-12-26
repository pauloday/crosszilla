#pragma once

#include <cstdint>
#include <string>

// Takes files that other devices send over Bluetooth (Object Push) and puts them in the top folder of the card. It holds
// the one radio from start() until stop(): Bluetooth audio and the page turner are off meanwhile, and Wi-Fi ends it.
namespace btfiles {

// What others see when they look for the reader.
constexpr const char* RADIO_NAME = "Crossguide";

enum class State : uint8_t {
  Off,
  Starting,
  Ready,
  Receiving,
  Failed,  // Bluetooth did not start
};

struct Status {
  State state = State::Off;
  std::string file;   // the one that comes in now, or the last one
  int percent = -1;   // of it; -1: the sender does not say how long it is
  int saved = 0;      // files since start()
  bool lost = false;  // the last one was not saved
  bool operator==(const Status&) const = default;
};

// Loop task.
void start();
// Returns at once; the radio is free a moment later.
void stop();
Status status();

// Wi-Fi is about to start: ends it and waits until the radio is free.
void beforeWifi();

}  // namespace btfiles
