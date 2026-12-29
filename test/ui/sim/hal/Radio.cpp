// The Bluetooth radio of the page turner: one remote is in reach, and it connects at once.
#include <cstring>
#include <string>

#include "Arduino.h"
#include "RadioPort.h"
#include "freertos/task.h"

namespace bleturner::port {
namespace {
constexpr Peer REMOTE{"c0:de:00:00:00:01", "Page remote"};
constexpr Peer NOBODY{"", ""};
RTC_NOINIT_ATTR Memo memo;
bool on = false;
bool linkedUp = false;
bool known = false;
bool seen = false;
unsigned long scanEnds = 0;
}  // namespace

bool compiledIn() { return true; }
bool begin() { return on = true; }
bool end(uint32_t) {
  on = linkedUp = false;
  scanEnds = 0;
  return true;
}
bool running() { return on; }
bool stopping() { return false; }
bool connected() { return linkedUp; }
bool connecting() { return false; }
ConnectionActivity connectionActivity() { return {false, 0}; }
bool scanning() { return on && millis() < scanEnds; }
void poll() {}
bool popRaw(RawEdge&) { return false; }
bool popKey(KeyPress&) { return false; }
bool armBondedReconnect(uint8_t, const char*) { return false; }
Peer linked() { return linkedUp ? REMOTE : NOBODY; }
void scan(const uint32_t durationMs) {
  scanEnds = durationMs ? millis() + durationMs : 0;
  if (durationMs) seen = true;
}
bool connect(const char* addr) { return known = linkedUp = on && !strcmp(addr, REMOTE.addr); }
void disconnect() { linkedUp = false; }
void forget(const char*) { known = linkedUp = false; }
bool takeConnectFailure(char*, size_t) { return false; }
uint8_t bondCount() { return known; }
Peer bond(uint8_t) { return known ? REMOTE : NOBODY; }
uint8_t foundCount() { return seen; }
Peer found(uint8_t) { return seen ? REMOTE : NOBODY; }

bool spawnStart() {
  return xTaskCreate(
             [](void*) {
               detail::startTask();
               vTaskDelete(nullptr);
             },
             "ble-start", 3072, nullptr, 2, nullptr) == pdPASS;
}
uint32_t nowMs() { return millis(); }
void sleepMs(const uint32_t ms) { delay(ms); }
Memo& restartMemo() { return memo; }

}  // namespace bleturner::port
