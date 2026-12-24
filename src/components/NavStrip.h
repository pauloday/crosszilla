#pragma once

#include <cstdint>

#include "components/MaskIcon.h"

// The icon strip: the way from one part of the reader to another. It is the top row of the menus over a book, map or
// wiki article, and of the screens it leads to.
namespace navstrip {

// In the order shown, left to right.
enum class Place : uint8_t { Settings, Files, Recorder, Map, Wiki, Audio, Books };
constexpr int COUNT = 7;
constexpr Place NOWHERE = static_cast<Place>(COUNT);  // no icon is marked

// False for a part this build leaves out.
bool available(Place place);
const MaskArt& icon(Place place);  // not for Settings, which is the battery gear (BatteryGear.h)

// The part of the reader on screen, whose icon is marked. ActivityManager sets it before every render.
void setHere(Place place);
Place here();

}  // namespace navstrip
