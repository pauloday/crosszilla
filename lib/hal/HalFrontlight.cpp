#include "HalFrontlight.h"

#include <Logging.h>

#include <algorithm>

HalFrontlight HalFrontlight::instance;

namespace {
int brightest(const HalFrontlight::Tones& tones) {
  int top = 0;
  for (int i = 0; i < HalFrontlight::TONES; ++i) {
    if (tones.on[i]) top = std::max<int>(top, tones.percent[i]);
  }
  return top;
}
}  // namespace

uint8_t HalFrontlight::Tones::warmth() const {
  const int cool = on[COOL] ? percent[COOL] : 0;
  const int warm = on[WARM] ? percent[WARM] : 0;
  const int top = std::max({cool, warm, 1});
  const int fade = (50 * std::min(cool, warm) + top / 2) / top;
  return static_cast<uint8_t>(warm > cool ? 100 - fade : fade);
}

HalFrontlight::Tones HalFrontlight::Tones::atWarmth(const uint8_t warmPercent) const {
  const int warmth = std::min<int>(warmPercent, 100);
  const int share[TONES] = {std::min(100, 2 * (100 - warmth)), std::min(100, 2 * warmth)};
  const int top = brightest(*this);
  Tones out = *this;
  out.linked = false;
  for (int i = 0; i < TONES; ++i) {
    out.on[i] = share[i] > 0;
    if (out.on[i]) out.percent[i] = static_cast<uint8_t>(std::max(1, (top * share[i] + 50) / 100));
  }
  return out;
}

void HalFrontlight::begin(const Tones& tones, const bool on) {
  // begin() runs the hardware probe that decides present(), so it must come FIRST. Guarding on present()
  // before begin() would skip the probe forever and hide the light on units
  // that actually have one.
  manager.begin();
  if (!manager.present()) return;
  lit = on;
  setTones(tones);
  LOG_INF("LIGHT", "Frontlight up: cool %u%% %d, warm %u%% %d, %s", selected.percent[COOL], selected.on[COOL],
          selected.percent[WARM], selected.on[WARM], lit ? "on" : "off");
}

void HalFrontlight::setTones(const Tones& tones) {
  selected = tones;
  for (uint8_t& percent : selected.percent) percent = std::clamp<uint8_t>(percent, 1, 100);
  if (!selected.on[COOL] && !selected.on[WARM]) selected.on[COOL] = selected.on[WARM] = true;
  if (selected.linked) {
    selected.percent[COOL] = selected.percent[WARM] = static_cast<uint8_t>(brightest(selected));
    selected.on[COOL] = selected.on[WARM] = true;
  }
  apply();
}

void HalFrontlight::setPercent(const Tone tone, const int percent) {
  selected.percent[tone] = static_cast<uint8_t>(std::clamp(percent, 1, 100));
  if (selected.linked) selected.percent[COOL] = selected.percent[WARM] = selected.percent[tone];
  apply();
}

void HalFrontlight::setLinked(const bool linked) {
  if (linked) lit = true;
  Tones tones = selected;
  tones.linked = linked;
  setTones(tones);
}

void HalFrontlight::setToneOn(const Tone tone, const bool on) {
  if (on == isToneOn(tone)) return;
  const Tone other = tone == COOL ? WARM : COOL;
  selected.linked = false;
  if (on) {
    if (!lit) selected.on[other] = false;
    selected.on[tone] = lit = true;
  } else if (selected.on[other]) {
    selected.on[tone] = false;
  } else {
    lit = false;
  }
  apply();
}

void HalFrontlight::setOn(const bool on) {
  if (on == lit) return;
  lit = on;
  apply();
}

// The SDK takes the brightness of the brighter light, and a colour: at 50 both have it, and toward either end the other
// one fades to nothing. A light's duty is its percentage + 1 there, and rounding up keeps a dim one from going out.
void HalFrontlight::apply() {
  const int cool = selected.on[COOL] ? selected.percent[COOL] + 1 : 0;
  const int warm = selected.on[WARM] ? selected.percent[WARM] + 1 : 0;
  const int top = std::max(cool, warm);
  const int fade = (50 * std::min(cool, warm) + top - 1) / top;
  manager.setColorTemperature(static_cast<uint8_t>(warm > cool ? 100 - fade : fade));
  manager.setBrightness(static_cast<uint8_t>(lit ? top - 1 : 0));
}
