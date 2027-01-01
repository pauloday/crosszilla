#include "MapPlaceText.h"

#include <algorithm>

StrId mapplace::kindName(const MapPointKind kind, const uint8_t category) {
  if (kind != MapPointKind::Safety) return StrId::STR_MAP_PLACE;
  switch (static_cast<MapSafetyCategory>(category)) {
    case MapSafetyCategory::Water:
      return StrId::STR_MAP_WATER;
    case MapSafetyCategory::Shelter:
      return StrId::STR_MAP_SHELTER;
    case MapSafetyCategory::Hut:
      return StrId::STR_MAP_HUT;
    case MapSafetyCategory::Lodging:
      return StrId::STR_MAP_LODGING;
    case MapSafetyCategory::Fuel:
      return StrId::STR_MAP_FUEL;
    case MapSafetyCategory::Hospital:
      return StrId::STR_MAP_HOSPITAL;
    case MapSafetyCategory::Pharmacy:
      return StrId::STR_MAP_PHARMACY;
    case MapSafetyCategory::Rescue:
      return StrId::STR_MAP_RESCUE;
    case MapSafetyCategory::EmergencyPhone:
      return StrId::STR_MAP_EMERGENCY_PHONE;
    case MapSafetyCategory::Transport:
      return StrId::STR_MAP_STOP;
    case MapSafetyCategory::Shop:
      return StrId::STR_MAP_SHOP;
    case MapSafetyCategory::Unknown:
      break;
  }
  return StrId::STR_MAP_PLACE;
}

bool mapplace::nextDetail(const std::string& details, size_t& at, std::string& key, std::string& value) {
  while (at < details.size()) {
    const size_t end = std::min(details.find('\n', at), details.size());
    const size_t equals = details.find('=', at);
    const size_t start = at;
    at = end + 1;
    if (equals >= end) continue;
    key = details.substr(start, equals - start);
    value = details.substr(equals + 1, end - equals - 1);
    return true;
  }
  return false;
}
