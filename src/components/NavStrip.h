#pragma once

#include <cstdint>

#include "components/MaskIcon.h"

// The icon strip: the way from one part of the reader to another. It is the top row of the menus over a book, map or
// wiki article, and of the screens it leads to.
namespace navstrip {

// In the order shown, left to right.
// The clock has no icon in the strip: it is under the last one, in place of the battery.
enum class Place : uint8_t { Settings, Files, Map, Wiki, Audio, Books, Clock };
constexpr int COUNT = 6;                               // the icons of the strip
constexpr int PLACES = COUNT + 1;                      // with the clock
constexpr Place NOWHERE = static_cast<Place>(PLACES);  // no icon is marked

// False for a part this build leaves out.
bool available(Place place);
// That of the local internet shows whether something is unread, and whether the reader is connected or gets something.
const MaskArt& icon(Place place);

// What is unread is kept, so that the icon is right from the start.
enum class News : uint8_t { Mail = 1, Texts = 2 };
void setUnread(News kind, bool unread);
void setDownloading(bool downloading);
// True while one of these is there.
struct Downloading {
  Downloading() { setDownloading(true); }
  ~Downloading() { setDownloading(false); }
};

// The part of the reader on screen, whose icon is marked. ActivityManager sets it before every render.
void setHere(Place place);
Place here();

}  // namespace navstrip
