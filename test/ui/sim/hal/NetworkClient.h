#pragma once
#include <cstdint>

#include "Print.h"
#include "WString.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// A connection that is never there.
class NetworkClient : public Print {
 public:
  virtual ~NetworkClient() {}
  int connect(const char*, uint16_t, int = 0) { return 0; }
  void setTimeout(int) {}
  size_t readBytesUntil(char, char*, size_t) { return 0; }
  size_t write(uint8_t) override { return 0; }
  size_t write(const uint8_t*, size_t) override { return 0; }
  template <typename T>
  size_t write(T&) {
    return 0;
  }
  int available() { return 0; }
  int read() { return -1; }
  void stop() {}
  void clear() {}
  uint8_t connected() { return 0; }
  operator bool() { return false; }
};

class NetworkClientSecure : public NetworkClient {
 public:
  void setHandshakeTimeout(uint32_t) {}
  void setInsecure() {}
};
