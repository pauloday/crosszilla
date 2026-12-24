#include "BookProgress.h"

#include <Epub.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <Txt.h>

#include <algorithm>

#include "BookPagesFile.h"

int loadBookProgress(const std::string& path) {
  uint8_t data[10]{};
  if (FsHelpers::hasReflowableBookExtension(path)) {
    const auto cache = Epub::findCachePath(path, "/.crosspoint");
    HalFile file;
    if (!Storage.exists(path.c_str()) || !Storage.openFileForRead("HOME", cache + "/progress.bin", file)) return -1;
    const auto size = file.size();
    if ((size != 4 && size != 6 && size != 10) || file.read(data, size) != static_cast<int>(size)) return -1;
    file.close();
    const uint16_t spine = data[0] | (data[1] << 8);
    const int page = data[2] | (data[3] << 8);
    const int total = size >= 6 ? data[4] | (data[5] << 8) : 0;
    uint32_t before, through, bookSize, first;
    uint16_t spineCount = 0;
    if (!BookMetadataCache::readProgressSizes(cache, spine, before, through, bookSize, first, &spineCount)) return -1;
    if (Txt::isTxtOrMd(path) && !Txt::validateCache(path, cache, first)) return -1;
    // Measured at the page end, like the reader. Only the end-of-book position (spine == count) reads 100%.
    const float fraction = total > 0 && page != UINT16_MAX ? std::clamp(float(page + 1) / total, 0.0f, 1.0f) : 0;
    const float progress = (float(before) + fraction * float(through - before)) / float(bookSize);
    return spine == spineCount ? 100 : std::clamp(static_cast<int>(progress * 100 + 0.5f), 0, 99);
  }
  return -1;
}

bool loadBookPages(const std::string& bookPath, int& page, int& total) {
  if (!FsHelpers::hasReflowableBookExtension(bookPath)) return false;
  // The constructor only derives the cache path; load() is never called, so the EPUB is not parsed.
  auto epub = makeUniqueNoThrow<Epub>(bookPath, "/.crosspoint");
  if (!epub) return false;
  HalFile file;
  if (!Storage.openFileForRead("HOME", epub->getCachePath() + "/" + BookPagesFile::FILE_NAME, file)) return false;
  uint8_t data[BookPagesFile::SIZE]{};
  const int size = file.read(data, sizeof(data));
  file.close();
  if (size != static_cast<int>(BookPagesFile::SIZE) || data[0] != BookPagesFile::MAGIC ||
      data[1] != BookPagesFile::VERSION)
    return false;
  const int cachedPage = data[2] | (data[3] << 8);
  const int cachedTotal = data[4] | (data[5] << 8);
  if (cachedPage <= 0 || cachedPage > cachedTotal) return false;
  page = cachedPage;
  total = cachedTotal;
  return true;
}
