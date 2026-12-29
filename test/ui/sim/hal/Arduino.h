#pragma once
#include "SimClock.h"
#include <algorithm>
#include <cassert>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "freertos/FreeRTOS.h"
#include "esp_system.h"

#define PROGMEM
#define ICACHE_RODATA_ATTR
#define IRAM_ATTR
#define DRAM_ATTR
// Memory that a restart keeps: Sim.cpp saves this section.
#ifdef __APPLE__
#define RTC_NOINIT_ATTR __attribute__((section("__DATA,rtc_noinit")))
#else
#define RTC_NOINIT_ATTR __attribute__((section("rtc_noinit")))
#endif
#define SET_LOOP_TASK_STACK_SIZE(bytes)
#define PGM_P const char *
#define PSTR(s) (s)
#define pgm_read_byte(addr) (*(const uint8_t *)(addr))
#define memcpy_P(dest, src, num) memcpy((dest), (src), (num))

inline unsigned long micros() { return SimClock::get().micros(); }
inline unsigned long millis() { return micros() / 1000; }
inline void delay(unsigned long ms) {
  SimClock::get().wait([] { return false; }, static_cast<int64_t>(ms) * 1000);
}
inline void yield() { std::this_thread::yield(); }
inline void configTzTime(const char *, const char *) {}

// Native builds have no GPIO pins. Treat every input as released, matching the
// idle pull-up state used by the button diagnostics in firmware startup.
inline int digitalRead(int /*pin*/) { return 1; }

#include "HardwareSerial.h"
#include "Print.h"
#include "WString.h"

struct ESPMock {
  static constexpr uint32_t HEAP_SIZE = 1024 * 1024;

  uint32_t getFreeHeap() { return HEAP_SIZE; }
  void restart() { esp_restart(); }
  uint32_t getHeapSize() { return HEAP_SIZE; }
  uint32_t getMinFreeHeap() { return getFreeHeap(); }
  uint32_t getMaxAllocHeap() {
    return HEAP_SIZE;
  }
  const char *getChipModel() const { return "simulator"; }
  uint32_t getChipRevision() const { return 0; }
  uint32_t getFlashChipSize() const { return 16U * 1024U * 1024U; }
};
extern ESPMock ESP;

inline long random(long max) { return std::rand() % max; }

template <typename A, typename B>
constexpr auto max(A a, B b) -> decltype(a > b ? a : b) {
  return a > b ? a : b;
}
template <typename A, typename B>
constexpr auto min(A a, B b) -> decltype(a < b ? a : b) {
  return a < b ? a : b;
}
