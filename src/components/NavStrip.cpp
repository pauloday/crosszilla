#include "NavStrip.h"

#include "components/icons/uiIcons.h"

namespace navstrip {

bool available(const Place place) {
  switch (place) {
    default:
      return true;
  }
}

const MaskArt& icon(const Place place) {
  switch (place) {
    case Place::Settings:
      return icon_k_wrench;
    case Place::Files:
      return icon_k_folder_open;
    case Place::Map:
      return icon_k_earth;
    case Place::Wiki:
      return icon_k_binoculars;
    case Place::Audio:
      return icon_k_volume_1;
    case Place::Books:
    default:
      return icon_k_book_open;
  }
}

namespace {
Place current = NOWHERE;
}  // namespace

void setHere(const Place place) { current = place; }

Place here() { return current; }

}  // namespace navstrip
