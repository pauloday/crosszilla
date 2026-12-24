#include "AudioArt.h"

#if CROSSFADE_AUDIO

#include <Arduino.h>

#include <algorithm>
#include <cmath>

#include "audio/CoverArt.h"
#include "audio/ListenRules.h"
#include "components/MaskIcon.h"

namespace audioart {

namespace {
uint32_t keyOf(const audio::CoverRef& ref, const int size) {
  char tail[40];
  snprintf(tail, sizeof(tail), "|%llu|%d", static_cast<unsigned long long>(ref.offset), size);
  return audio::rules::hashText(tail, audio::rules::hashText(ref.path));
}
}  // namespace

int panelPixels(const GfxRenderer& r, const int design) {
  return static_cast<int>(lroundf(designToLogical(r, design) * r.uiScale()));
}

void Maker::want(const audio::CoverRef& ref, const int panelPx) {
  if (!ref.valid()) return;
  const uint32_t key = keyOf(ref, panelPx);
  if (std::find(tried_.begin(), tried_.end(), key) != tried_.end()) return;
  for (const Item& item : queue_) {
    if (item.key == key) return;
  }
  queue_.push_back(Item{key, ref, panelPx, false});
}

bool Maker::step() {
  if (queue_.empty()) return false;
  // Making one reads and writes the card the decoder also reads: it waits until enough sound is decoded ahead.
  if (!audio::cover::cardWorkAllowed() || !audio::cover::pacedNow()) return false;
  Item item = queue_.front();
  queue_.erase(queue_.begin());
  if (tried_.size() >= 512) tried_.clear();
  char path[128];
  const uint32_t started = millis();
  if (audio::cover::thumbnail(item.ref, item.size, path, sizeof(path), true)) {
    made_ = true;
  } else if (audio::cover::wasPutOff() && !item.retried) {
    item.retried = true;
    queue_.push_back(item);
    audio::cover::stepDone("a cover put off", millis() - started);
    return false;
  }
  tried_.push_back(item.key);
  audio::cover::stepDone("a cover made", millis() - started);
  if (!queue_.empty()) return false;
  const bool redraw = made_;
  made_ = false;
  return redraw;
}

BaseTheme::ListRowSpec::Cover find(const GfxRenderer& r, const audio::CoverRef& ref, const int design, Maker& maker,
                                   char* path, const size_t cap) {
  using Cover = BaseTheme::ListRowSpec::Cover;
  if (cap) path[0] = '\0';
  if (!ref.valid()) return Cover::Missing;
  const int size = panelPixels(r, design);
  if (audio::cover::thumbnail(ref, size, path, cap, false)) return Cover::Art;
  maker.want(ref, size);
  return maker.busy() ? Cover::Pending : Cover::Missing;
}

}  // namespace audioart

#endif  // CROSSFADE_AUDIO
