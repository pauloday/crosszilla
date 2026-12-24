// WAV files: the header reader, and the header voice notes are written with.
#pragma once
#include <cstdint>

#include "AudioFile.h"

namespace audio {

struct WavInfo {
  uint32_t sampleRate = 0;
  uint16_t channels = 0;
  uint16_t bitsPerSample = 0;  // 16, 24 or 32, integer
  uint32_t dataOffset = 0;
  uint32_t dataBytes = 0;  // whole frames that are in the file

  uint32_t frameBytes() const { return static_cast<uint32_t>(channels) * (bitsPerSample / 8); }
  uint32_t frames() const { return frameBytes() ? dataBytes / frameBytes() : 0; }
  uint32_t durationMs() const {
    return sampleRate ? static_cast<uint32_t>(static_cast<uint64_t>(frames()) * 1000 / sampleRate) : 0;
  }
};

// Integer PCM only. A data size that is 0 or runs past the end of the file (a recording that was cut off) becomes what
// the file holds.
bool readWavInfo(AudioFile& f, WavInfo& out);

constexpr uint32_t kWavHeaderBytes = 44;
void writeWavHeader(uint8_t out[kWavHeaderBytes], uint32_t sampleRate, uint16_t channels, uint32_t dataBytes);

}  // namespace audio
