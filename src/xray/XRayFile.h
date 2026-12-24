#pragma once

#include <HalMemory.h>

#include <string>

#include "XRayBook.h"

namespace xray {

// The X-Ray file of a book, kept in PSRAM while it is used.
struct XRayFile {
  XRayBook book;

  // Its path, empty when the book has none: KOReader keeps it in "<book without extension>.sdr" beside the book. Of
  // the two formats the newer file counts, as in KOReader.
  static std::string find(const std::string& bookPath);
  bool load(const std::string& path, const XRayBook::ChapterByTitle& chapterByTitle);

 private:
  HalMemory::PsramBuffer data_;
};

}  // namespace xray
