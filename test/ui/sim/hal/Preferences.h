#pragma once
#include <cstring>
#include <string>

#include "nvs.h"

class Preferences {
  nvs_handle_t handle_ = 0;
  template <typename T>
  T get(const char* key, const T otherwise) const {
    T value;
    return getBytesLength(key) == sizeof(T) && getBytes(key, &value, sizeof(T)) == sizeof(T) ? value : otherwise;
  }

 public:
  bool begin(const char* space, bool = false) {
    return nvs_open(space, NVS_READWRITE, &handle_) == ESP_OK;
  }
  void end() {}
  bool remove(const char* key) { return nvs_erase_key(handle_, key) == ESP_OK; }
  bool isKey(const char* key) const {
    size_t size = 0;
    return nvs_get_blob(handle_, key, nullptr, &size) == ESP_OK;
  }
  size_t getBytesLength(const char* key) const {
    size_t size = 0;
    return nvs_get_blob(handle_, key, nullptr, &size) == ESP_OK ? size : 0;
  }
  size_t getBytes(const char* key, void* out, size_t size) const {
    return nvs_get_blob(handle_, key, out, &size) == ESP_OK ? size : 0;
  }
  size_t putBytes(const char* key, const void* value, const size_t size) {
    return nvs_set_blob(handle_, key, value, size) == ESP_OK ? size : 0;
  }
  int64_t getLong64(const char* key, const int64_t d = 0) const { return get(key, d); }
  size_t putLong64(const char* key, const int64_t v) { return putBytes(key, &v, sizeof(v)); }
  bool getBool(const char* key, const bool d = false) const { return get(key, d); }
  size_t putBool(const char* key, const bool v) { return putBytes(key, &v, sizeof(v)); }
  uint8_t getUChar(const char* key, const uint8_t d = 0) const { return get(key, d); }
  size_t putUChar(const char* key, const uint8_t v) { return putBytes(key, &v, sizeof(v)); }
  size_t getString(const char* key, char* out, const size_t size) const { return getBytes(key, out, size); }
  size_t putString(const char* key, const char* v) { return putBytes(key, v, strlen(v) + 1); }
};
