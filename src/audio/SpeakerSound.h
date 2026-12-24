#pragma once

#include <cstdint>
#include <cstring>

// The output's 48 kHz stereo as the speaker takes it: 16 kHz mono. Pure code, checked by test/audio_core.
namespace audio {

class SpeakerDecimator {
 public:
  static constexpr int kFactor = 3;

  void reset() {
    memset(history_, 0, sizeof(history_));
    phase_ = 0;
  }

  // Returns the samples written, at most frames / kFactor + 1.
  int process(const int16_t* stereo, const uint32_t frames, int16_t* mono) {
    int out = 0;
    for (uint32_t i = 0; i < frames; i++) {
      memmove(history_, history_ + 1, (kTaps - 1) * sizeof(history_[0]));
      history_[kTaps - 1] = static_cast<int16_t>((stereo[2 * i] + stereo[2 * i + 1]) / 2);
      if (++phase_ < kFactor) continue;
      phase_ = 0;
      int64_t sum = 1 << 14;
      for (int k = 0; k < kTaps / 2; k++) {
        sum += static_cast<int64_t>(kHalf[k]) * (history_[k] + history_[kTaps - 1 - k]);
      }
      const int64_t v = sum >> 15;
      mono[out++] = static_cast<int16_t>(v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v);
    }
    return out;
  }

 private:
  static constexpr int kTaps = 48;
  // Low-pass at 7 kHz (Kaiser window), symmetric, Q15: flat to 5.5 kHz, -33 dB at 8.5 kHz.
  static constexpr int16_t kHalf[kTaps / 2] = {3,    13,   17,  -2,  -43, -69,  -32,   75,    176,  150,  -56,  -326,
                                               -406, -109, 455, 846, 581, -417, -1543, -1741, -183, 3040, 6743, 9212};
  int16_t history_[kTaps] = {};
  int phase_ = 0;
};

// Volume percent to a gain (Q15). A small speaker needs more than earphones at the same setting: 25% is -7 dB.
inline int32_t speakerGain(const int percent) {
  const int rest = 100 - (percent < 0 ? 0 : percent > 100 ? 100 : percent);
  return 32768 - rest * rest * 32768 / 10000;
}

}  // namespace audio
