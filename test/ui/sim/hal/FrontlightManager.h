#pragma once
#include <Arduino.h>
struct FrontlightManager {
  void begin() {}
  bool present() const { return true; }
  void setColorTemperature(uint8_t) {}
  void setBrightness(uint8_t) {}
};
