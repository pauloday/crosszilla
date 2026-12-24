#pragma once

#include <FrontlightManager.h>

// The two lights of the reader, a cool and a warm one, over the SDK frontlight manager. Each has its own brightness
// and switch. It is inert on boards without a frontlight, so callers do not need board-specific conditionals.
class HalFrontlight {
 public:
  enum Tone : uint8_t { COOL, WARM, TONES };
  // What is on: one, both each at its own brightness, or both linked at the same one.
  enum class Mode : uint8_t { Off, Cool, Warm, Both, Linked };
  // What shines when the light is on.
  struct Tones {
    // Each on its own. Kept while they are linked.
    uint8_t percent[TONES];  // 1-100, kept for a tone that is off
    bool on[TONES];
    // Both on, at the same brightness.
    bool linked;
    uint8_t linkedPercent;  // 1-100, kept while they are not linked; 0 = never linked, takes that of the brighter one
    bool shines(const Tone tone) const { return linked || on[tone]; }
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
  // Changes to that mode, or turns the light off when it is in it.
  void toggle(Mode mode);
  // On brings back what was on before, or both linked when neither was.
  void setOn(bool on);

  const Tones& tones() const { return selected; }
  bool isToneOn(Tone tone) const { return lit && selected.shines(tone); }
  Mode mode() const;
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
