#pragma once

#include <HalMemory.h>

// Where the audio apps are offered: only with PSRAM. Home and Settings ask it before they show anything audio.
namespace audio {

inline bool deviceSupported() {
  return HalMemory::getPsramHeap().totalBytes > 0;
}

}  // namespace audio
