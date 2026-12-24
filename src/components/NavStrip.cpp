#include "NavStrip.h"

#include "components/icons/kaftIcons.h"

namespace navstrip {

bool available(const Place place) {
  switch (place) {
#if !CROSSPOINT_OFFLINE_MAPS
    case Place::Map:
      return false;
#endif
#if !CROSSPOINT_WIKI
    case Place::Wiki:
      return false;
#endif
#if !(CROSSFADE_AUDIO && CROSSPOINT_VOICE_NOTES)
    case Place::Recorder:
      return false;
#endif
#if !CROSSFADE_AUDIO
    case Place::Audio:
      return false;
#endif
    default:
      return true;
  }
}

const MaskArt& icon(const Place place) {
  switch (place) {
    case Place::Settings:
      return icon_k_wrench;
    case Place::Files:
      return icon_k_folderOpen;
    case Place::Recorder:
      return icon_k_microphone;
    case Place::Map:
      return icon_k_earth;
    case Place::Wiki:
      return icon_k_wiki;
    case Place::Audio:
      return icon_k_speaker;
    case Place::Books:
    default:
      return icon_k_bookOpen;
  }
}

namespace {
Place current = NOWHERE;
}  // namespace

void setHere(const Place place) { current = place; }

Place here() { return current; }

}  // namespace navstrip
