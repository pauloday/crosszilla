#include "XRayFile.h"

#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>

namespace xray {

std::string XRayFile::find(const std::string& bookPath) {
  const size_t dot = bookPath.rfind('.');
  const size_t slash = bookPath.rfind('/');
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return {};
  const std::string base = bookPath.substr(0, dot) + ".sdr/xray_cache";
  const std::string json = base + ".json";
  const std::string lua = base + ".lua";
  const bool hasJson = Storage.exists(json.c_str());
  const bool hasLua = Storage.exists(lua.c_str());
  if (hasJson && hasLua) {
    const auto changed = [](const std::string& path) {
      HalFile file;
      return Storage.openFileForRead("XRAY", path, file) ? file.modificationTime() : 0;
    };
    return changed(json) > changed(lua) ? json : lua;
  }
  return hasJson ? json : hasLua ? lua : std::string();
}

bool XRayFile::load(const std::string& path, const XRayBook::ChapterByTitle& chapterByTitle) {
  HalFile file;
  if (!Storage.openFileForRead("XRAY", path, file)) return false;
  const size_t size = file.size();
  if (size == 0 || size > XRayBook::MAX_BYTES) {
    LOG_ERR("XRAY", "Unusable size: %u bytes", static_cast<unsigned>(size));
    return false;
  }
  data_ = HalMemory::allocatePsram(size + 1);
  if (!data_) {
    LOG_ERR("XRAY", "OOM: %u bytes", static_cast<unsigned>(size));
    return false;
  }
  constexpr size_t CHUNK = 32 * 1024;
  for (size_t done = 0; done < size;) {
    const int got = file.read(data_.get() + done, std::min(CHUNK, size - done));
    if (got <= 0) {
      LOG_ERR("XRAY", "Short read of %s", path.c_str());
      return false;
    }
    done += static_cast<size_t>(got);
  }
  data_[size] = 0;
  if (book.parse(reinterpret_cast<char*>(data_.get()), size, chapterByTitle)) return true;
  LOG_ERR("XRAY", "Not an X-Ray file, or damaged: %s", path.c_str());
  return false;
}

}  // namespace xray
