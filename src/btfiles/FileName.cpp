#include "FileName.h"

#include <algorithm>
#include <cstring>

namespace btfiles {

namespace {
constexpr size_t LONGEST = 200;  // bytes; FAT takes 255 characters, and numbered() adds some

size_t extensionAt(const std::string& name) {
  const size_t dot = name.rfind('.');
  return dot == std::string::npos || dot == 0 || name.size() - dot > 10 ? name.size() : dot;
}
}  // namespace

std::string fileName(const std::string& name) {
  // Some senders give a path.
  const size_t slash = name.find_last_of("/\\");
  std::string out;
  for (const char c : slash == std::string::npos ? name : name.substr(slash + 1)) {
    out += static_cast<unsigned char>(c) < 0x20 || c == 0x7F || strchr(":*?\"<>|", c) ? '_' : c;
  }
  // A dot in front hides a file; FAT leaves out dots and spaces at the end.
  out.erase(0, std::min(out.find_first_not_of(". "), out.size()));
  out.erase(out.find_last_not_of(". ") + 1);
  if (out.size() > LONGEST) {
    const std::string extension = out.substr(extensionAt(out));
    size_t keep = LONGEST - extension.size();
    while (keep > 0 && (static_cast<unsigned char>(out[keep]) & 0xC0) == 0x80) --keep;
    out = out.substr(0, keep) + extension;
  }
  return out.empty() ? "file" : out;
}

std::string numbered(const std::string& name, const int n) {
  if (n <= 1) return name;
  const size_t at = extensionAt(name);
  return name.substr(0, at) + " (" + std::to_string(n) + ")" + name.substr(at);
}

}  // namespace btfiles
