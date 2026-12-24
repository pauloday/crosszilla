#include "HalFrontlight.h"

#include <Logging.h>

#include <algorithm>

HalFrontlight HalFrontlight::instance;

namespace {
// Of those that shine, or of both when neither does.
int brightest(const HalFrontlight::Tones& tones) {
  int top = 0;
  int kept = 0;
  for (int i = 0; i < HalFrontlight::TONES; ++i) {
    const auto tone = static_cast<HalFrontlight::Tone>(i);
    if (tones.shines(tone)) top = std::max(top, tones.level(tone));
    kept = std::max(kept, tones.level(tone));
  }
  return top > 0 ? top : kept;
}
}  // namespace

uint8_t HalFrontlight::Tones::warmth() const {
  const int cool = shines(COOL) ? level(COOL) : 0;
  const int warm = shines(WARM) ? level(WARM) : 0;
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
  LOG_INF("LIGHT", "Frontlight up: cool %d%% %d, warm %d%% %d, %s", selected.level(COOL), selected.shines(COOL),
          selected.level(WARM), selected.shines(WARM), lit ? "on" : "off");
}

void HalFrontlight::setTones(const Tones& tones) {
  selected = tones;
  if (lit && !selected.on[COOL] && !selected.on[WARM]) selected.linked = true;
  if (selected.linked && selected.linkedPercent == 0) {
    selected.linked = false;
    selected.linkedPercent = static_cast<uint8_t>(brightest(selected));
    selected.linked = true;
  }
  for (uint8_t& percent : selected.percent) percent = std::clamp<uint8_t>(percent, 1, 100);
  if (selected.linked) selected.linkedPercent = std::clamp<uint8_t>(selected.linkedPercent, 1, 100);
  apply();
}

void HalFrontlight::setPercent(const Tone tone, const int percent) {
  (selected.linked ? selected.linkedPercent : selected.percent[tone]) =
      static_cast<uint8_t>(std::clamp(percent, 1, 100));
  apply();
}

HalFrontlight::Mode HalFrontlight::mode() const {
  if (!lit) return Mode::Off;
  if (selected.linked) return Mode::Linked;
  if (selected.on[COOL] && selected.on[WARM]) return Mode::Both;
  return selected.on[COOL] ? Mode::Cool : Mode::Warm;
}

void HalFrontlight::toggle(const Mode mode) {
  if (mode == Mode::Off || mode == this->mode()) {
    setOn(false);
    return;
  }
  Tones tones = selected;
  tones.linked = mode == Mode::Linked;
  if (!tones.linked) {
    tones.on[COOL] = mode != Mode::Warm;
    tones.on[WARM] = mode != Mode::Cool;
  }
  lit = true;
  setTones(tones);
}

void HalFrontlight::setOn(const bool on) {
  if (on == lit) return;
  lit = on;
  setTones(selected);
}

// The SDK takes the brightness of the brighter light, and a colour: at 50 both have it, and toward either end the other
// one fades to nothing. A light's duty is its percentage + 1 there, and rounding up keeps a dim one from going out.
void HalFrontlight::apply() {
  const int cool = selected.shines(COOL) ? selected.level(COOL) + 1 : 0;
  const int warm = selected.shines(WARM) ? selected.level(WARM) + 1 : 0;
  const int top = std::max({cool, warm, 1});
  const int fade = (50 * std::min(cool, warm) + top - 1) / top;
  manager.setColorTemperature(static_cast<uint8_t>(warm > cool ? 100 - fade : fade));
  manager.setBrightness(static_cast<uint8_t>(lit ? top - 1 : 0));
}
