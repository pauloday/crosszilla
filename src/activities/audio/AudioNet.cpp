#include "AudioNet.h"

#if CROSSFADE_AUDIO

#include <Arduino.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <Logging.h>
#include <WiFi.h>

#include "audio/AudioPlayer.h"
#include "network/HttpDownloader.h"

extern GfxRenderer renderer;  // main.cpp

namespace audionet {

namespace {
int sessions = 0;
bool resumeAfter = false;
}  // namespace

Session::Session() {
  if (sessions++ > 0) return;
  audio::Player& player = audio::Player::get();
  resumeAfter = player.playing();
  if (resumeAfter) player.pause();
}

Session::~Session() {
  if (--sessions > 0) return;
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    WiFi.mode(WIFI_OFF);
  }
  if (resumeAfter) audio::Player::get().resume();
  resumeAfter = false;
}

bool connected() { return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0); }

bool memoryOk() {
  if (auto* fonts = renderer.getFontCacheManager()) fonts->releaseSdFontCaches();
  const bool ok = ESP.getFreeHeap() >= HttpDownloader::MIN_TLS_FREE_HEAP &&
                  ESP.getMaxAllocHeap() >= HttpDownloader::MIN_TLS_MAX_ALLOC;
  if (!ok) LOG_ERR("AUDIO", "Low heap for a connection (%u free)", static_cast<unsigned>(ESP.getFreeHeap()));
  return ok;
}

bool get(const std::string& url, std::string& body, const size_t cap, bool (*cancelled)(void*), void* ctx) {
  body.clear();
  if (!memoryOk()) return false;
  bool fits = true;
  const bool ok = HttpDownloader::fetchUrl(url, [&](const uint8_t* data, const size_t length) {
    if (cancelled && cancelled(ctx)) return false;
    fits = body.size() + length <= cap;
    if (fits) body.append(reinterpret_cast<const char*>(data), length);
    return fits;
  });
  // An answer cut at the cap is still of use: the readers take the entries before the cut.
  return ok || !fits;
}

}  // namespace audionet

#endif  // CROSSFADE_AUDIO
