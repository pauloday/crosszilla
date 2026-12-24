#pragma once

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>

// Estimated book page and page total shown by the reader status bar, cached so the Library can show
// them without opening the book. Written next to progress.bin, as `<cachePath>/pages.bin`:
//   [0] magic 'P', [1] version 1, [2..3] page (uint16 LE, 1-based), [4..5] total (uint16 LE).
namespace BookPagesFile {

constexpr const char* FILE_NAME = "pages.bin";
constexpr uint8_t MAGIC = 'P';
constexpr uint8_t VERSION = 1;
constexpr size_t SIZE = 6;

// Same temp-file-then-rename scheme as ProgressFile::writeAtomic, so pages.bin is never torn.
inline bool writeAtomic(const std::string& cachePath, int page, int total) {
  const uint16_t pageValue = static_cast<uint16_t>(std::clamp(page, 0, 0xFFFF));
  const uint16_t totalValue = static_cast<uint16_t>(std::clamp(total, 0, 0xFFFF));
  const uint8_t data[SIZE] = {MAGIC, VERSION, uint8_t(pageValue & 0xFF), uint8_t(pageValue >> 8),
                              uint8_t(totalValue & 0xFF), uint8_t(totalValue >> 8)};
  const std::string finalPath = cachePath + "/" + FILE_NAME;
  const std::string tmpPath = finalPath + ".tmp";

  {
    HalFile f;
    if (!Storage.openFileForWrite("PGS", tmpPath, f)) {
      LOG_ERR("PGS", "Could not open temp pages file for write: %s", tmpPath.c_str());
      return false;
    }
    if (f.write(data, SIZE) != SIZE) {
      LOG_ERR("PGS", "Short write saving pages to %s", tmpPath.c_str());
      return false;
    }
    f.flush();
  }

  // Rename does not overwrite on SdFat, so drop the old file first (see ProgressFile::writeAtomic).
  Storage.remove(finalPath.c_str());
  if (!Storage.rename(tmpPath.c_str(), finalPath.c_str())) {
    LOG_ERR("PGS", "Failed to rename temp pages file into place: %s", finalPath.c_str());
    return false;
  }
  return true;
}

// No estimate for the current layout (e.g. after a font change): drop the old
// one so the Library does not show a stale count.
inline void remove(const std::string& cachePath) {
  const std::string path = cachePath + "/" + FILE_NAME;
  if (Storage.exists(path.c_str())) Storage.remove(path.c_str());
}

}  // namespace BookPagesFile
