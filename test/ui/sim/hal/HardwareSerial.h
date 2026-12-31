#pragma once
#include <cstdio>
#include <cstring>

#include "Arduino.h"
#include "Print.h"
#include "Stream.h"
#include "WString.h"
class HWCDC : public Stream {
public:
  void begin(unsigned long baud) {}
  void setTxTimeoutMs(uint32_t timeoutMs) {}
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t *buffer, size_t size) override {
    fwrite(buffer, 1, size, stderr);
    return size;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  template <typename... Args> void printf(const char *format, Args... args) {
    if constexpr (sizeof...(Args) == 0) {
      write((const uint8_t *)format, strlen(format));
    } else {
      char buf[256];
      snprintf(buf, sizeof(buf), format, args...);
      write((const uint8_t *)buf, strlen(buf));
    }
  }
  operator bool() const { return true; }
};

using HardwareSerial = HWCDC;

extern HWCDC Serial;
