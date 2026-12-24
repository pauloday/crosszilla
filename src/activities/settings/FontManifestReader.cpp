#include "FontManifestReader.h"

#include <Logging.h>
#include <StreamingJsonParser.h>

int FontManifestReader::read() {
  char c;
  return readBytes(&c, 1) == 1 ? static_cast<unsigned char>(c) : -1;
}

int FontManifestReader::nextToken() {
  int c;
  do {
    c = read();
  } while (c == ' ' || c == '\t' || c == '\r' || c == '\n');
  return c;
}

