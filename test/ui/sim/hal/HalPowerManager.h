#pragma once
#include <Arduino.h>

#include "HalGPIO.h"
#include "Sim.h"

class HalPowerManager {
 public:
  static constexpr unsigned long BATTERY_POLL_MS = 1500;
  static constexpr unsigned long IDLE_POWER_SAVING_MS = 3000;
  void begin() {}
  [[noreturn]] void sleepOnExpanderKey() const { sim::sleepUntilKey(); }
  void setPowerSaving(bool) {}
  void startDeepSleep(HalGPIO&, bool = false) const { sim::sleepUntilKey(); }
  uint16_t getBatteryPercentage() const { return static_cast<uint16_t>(sim::batteryPercent()); }
  bool readBatteryPercentage(uint16_t& percent) const {
    percent = getBatteryPercentage();
    return true;
  }
  struct Lock {
    Lock() {}
    ~Lock() {}
  };
};

inline HalPowerManager powerManager;
