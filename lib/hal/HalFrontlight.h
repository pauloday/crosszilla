#pragma once

#include <FrontlightManager.h>

// The two lights of the reader, a cool and a warm one, over the SDK frontlight manager. Each has its own brightness
// and switch. It is inert on boards without a frontlight, so callers do not need board-specific conditionals.
class HalFrontlight {
 public:
  enum Tone : uint8_t { COOL, WARM, TONES };
  // What shines when the light is on: at least one of the two.
  struct Tones {
    uint8_t percent[TONES];  // 1-100, kept for a tone that is off and while they are linked
    bool on[TONES];
    bool linked;            // both on, at the same brightness:
    uint8_t linkedPercent;  // 1-100, kept while they are not linked; 0 = never linked, takes that of the brighter one
    // The brightness a tone has when it shines.
    int level(const Tone tone) const { return linked ? linkedPercent : percent[tone]; }
    // The colour: 0 = cool only, 50 = both alike, 100 = warm only.
    uint8_t warmth() const;
    // The same brightness at another colour.
    Tones atWarmth(uint8_t warmPercent) const;
  };

  static HalFrontlight& getInstance() { return instance; }

  void begin(const Tones& tones, bool on);

  bool present() const { return manager.present(); }

  void setTones(const Tones& tones);
  // Linked, it sets both.
  void setPercent(Tone tone, int percent);
  // Turns both on: at the same brightness, or each at its own. Either way as they were left.
  void link(bool linked);
  // Turning one on turns the light on; turning the last one off turns it off. Turning one off ends a link.
  void setToneOn(Tone tone, bool on);
  // On brings back what was on before.
  void setOn(bool on);

  const Tones& tones() const { return selected; }
  bool isToneOn(Tone tone) const { return lit && selected.on[tone]; }
  bool isLinked() const { return lit && selected.linked; }
  bool isOn() const { return lit; }

 private:
  HalFrontlight() = default;
  void apply();

  FrontlightManager manager;
  Tones selected{{30, 60}, {true, true}, false, 0};
  bool lit = false;

  static HalFrontlight instance;
};

#define Frontlight HalFrontlight::getInstance()
