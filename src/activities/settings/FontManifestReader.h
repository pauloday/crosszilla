#pragma once

#include <ArduinoJson.h>
#include <BufferedFile.h>

// Reads the root families array one object at a time. The activity reads it
// twice so the retained catalog can be sized before it is allocated.
class FontManifestReader : private serialization::BufferedFileReader {
 public:
  explicit FontManifestReader(HalFile& file) : BufferedFileReader(file, 512) {}
  int read();
  size_t readBytes(char* dst, size_t len) { return BufferedFileReader::read(dst, len); }
  bool rewindFamilies() { return seek(familiesOffset); }

 private:
  int nextToken();
  size_t familiesOffset = 0;
};
