#pragma once

#include <string>

#include "audio/AudioConfig.h"

#if CROSSFADE_AUDIO

// Wi-Fi for the audio screens.
namespace audionet {

// Held by a screen that uses Wi-Fi. The first one pauses what plays (Bluetooth audio and Wi-Fi take turns on the one
// radio, and a transfer needs the card); when the last one goes, Wi-Fi is switched off and the sound goes on.
class Session {
 public:
  Session();
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;
};

bool connected();
// Enough memory for a secure connection. Lets go of the caches that are made again on demand first.
bool memoryOk();

// A whole answer of at most `cap` bytes. cancel: asked while it comes.
bool get(const std::string& url, std::string& body, size_t cap, bool (*cancelled)(void*), void* ctx);

}  // namespace audionet

#endif
