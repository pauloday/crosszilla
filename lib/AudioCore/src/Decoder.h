#pragma once
#include <cstdint>

#include "Alloc.h"
#include "AudioFile.h"
#include "TrackInfo.h"

// There is no AAC decoder: MP4 files (.m4a, .m4b) are recognised and their tags can be read, but formatSupported()
// is false for them and makeDecoder() returns nullptr.

namespace audio {

class Decoder : public HookAllocated {
 public:
  virtual ~Decoder() = default;
  virtual bool open(AudioFile* f) = 0;                  // does not own f
  virtual int decode(int16_t* out, int maxFrames) = 0;  // interleaved; frames, 0 = end, <0 = error
  virtual uint32_t sampleRate() const = 0;
  virtual uint8_t channels() const = 0;  // 1 or 2
  virtual bool seekMs(uint32_t ms) = 0;
  virtual uint32_t positionMs() const = 0;  // of the next frame decode() returns
  virtual uint32_t durationMs() const = 0;
};

// True when this build can decode the format.
bool formatSupported(Format fmt);
// The decoder this build uses for the format, for the log ("MP3, minimp3"); "none" if unsupported.
const char* decoderName(Format fmt);
Decoder* makeDecoder(Format fmt);  // nullptr on allocation failure, or an unknown or unsupported format
void destroyDecoder(Decoder*);

}  // namespace audio
