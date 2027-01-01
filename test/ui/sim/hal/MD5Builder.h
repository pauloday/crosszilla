#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "WString.h"
#include "openssl/md5.h"

class MD5Builder {
  MD5_CTX state_{};
  uint8_t digest_[16] = {};

 public:
  void begin() { MD5_Init(&state_); }
  void add(const uint8_t* data, size_t size) { MD5_Update(&state_, data, size); }
  void add(const char* text) { add(reinterpret_cast<const uint8_t*>(text), strlen(text)); }
  void calculate() { MD5_Final(digest_, &state_); }
  String toString() const {
    char hex[33];
    for (int i = 0; i < 16; ++i) snprintf(hex + i * 2, 3, "%02x", digest_[i]);
    return hex;
  }
};
