#include <cmath>
#include <cstdlib>

#include "MapRegions.h"

namespace {
bool parseNumber(const std::string& text, const double limit, double& out) {
  char* end = nullptr;
  const double value = std::strtod(text.c_str(), &end);
  if (end == text.c_str() || *end != '\0' || !std::isfinite(value) || std::fabs(value) > limit) return false;
  out = value;
  return true;
}
}  // namespace

bool MapRegions::parse(const std::string& text, MapRegion& out) {
  MapRegion region;
  bool lat = false;
  bool lon = false;
  size_t at = 0;
  while (at < text.size()) {
    size_t end = text.find('\n', at);
    if (end == std::string::npos) end = text.size();
    std::string line = text.substr(at, end - at);
    at = end + 1;
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const size_t eq = line.find('=');
    if (eq == std::string::npos) continue;
    const std::string key = line.substr(0, eq);
    const std::string value = line.substr(eq + 1);
    if (key == "name") region.name = value;
    if (key == "lat") lat = parseNumber(value, 85.0, region.lat);
    if (key == "lon") lon = parseNumber(value, 180.0, region.lon);
  }
  if (!lat || !lon || region.name.empty()) return false;
  out = std::move(region);
  return true;
}
