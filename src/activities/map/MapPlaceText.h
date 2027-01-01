#pragma once

#include <I18nKeys.h>

#include <cstdint>
#include <string>

#include "MapPointTypes.h"

// The words for a place on the map.
namespace mapplace {
// The name of a kind of place, for one that has no name.
StrId kindName(MapPointKind kind, uint8_t category);
// The next "key=value" line of a place's details.
bool nextDetail(const std::string& details, size_t& at, std::string& key, std::string& value);
}  // namespace mapplace
