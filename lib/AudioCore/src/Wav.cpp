#include "Wav.h"

#include <cstring>

#include "Codecs.h"

namespace audio {
namespace {

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) { return le16(p) | (static_cast<uint32_t>(le16(p + 2)) << 16); }
void put16(uint8_t* p, const uint16_t v) {
  p[0] = static_cast<uint8_t>(v);
  p[1] = static_cast<uint8_t>(v >> 8);
}
void put32(uint8_t* p, const uint32_t v) {
  put16(p, static_cast<uint16_t>(v));
  put16(p + 2, static_cast<uint16_t>(v >> 16));
}

constexpr uint16_t FORMAT_PCM = 1;
constexpr uint16_t FORMAT_EXTENSIBLE = 0xFFFE;
constexpr int MAX_CHUNKS = 64;

class WavDecoder : public Decoder {
 public:
  bool open(AudioFile* f) override {
    f_ = f;
    return readWavInfo(*f, info_) && f_->seek(info_.dataOffset);
  }

  int decode(int16_t* out, const int maxFrames) override {
    if (!f_ || maxFrames <= 0) return -1;
    const uint32_t left = info_.frames() - frame_;
    uint32_t want = left < static_cast<uint32_t>(maxFrames) ? left : static_cast<uint32_t>(maxFrames);
    const uint32_t frameBytes = info_.frameBytes();
    if (info_.bitsPerSample != 16 || info_.channels > 2) {
      const uint32_t cap = sizeof(tmp_) / frameBytes;
      if (want > cap) want = cap;
    }
    if (want == 0) return 0;
    uint8_t* dst = info_.bitsPerSample == 16 && info_.channels <= 2 ? reinterpret_cast<uint8_t*>(out) : tmp_;
    if (!f_->readFully(dst, want * frameBytes)) return -1;
    if (dst == tmp_) {
      const uint32_t sampleBytes = info_.bitsPerSample / 8;
      const uint8_t ch = channels();
      for (uint32_t i = 0; i < want; ++i) {
        for (uint8_t c = 0; c < ch; ++c) {
          // The top 16 bits of a sample are its last two bytes.
          out[i * ch + c] = static_cast<int16_t>(le16(tmp_ + i * frameBytes + (c + 1u) * sampleBytes - 2));
        }
      }
    }
    frame_ += want;
    return static_cast<int>(want);
  }

  uint32_t sampleRate() const override { return info_.sampleRate; }
  uint8_t channels() const override { return info_.channels >= 2 ? 2 : 1; }
  bool seekMs(const uint32_t ms) override {
    uint64_t frame = static_cast<uint64_t>(ms) * info_.sampleRate / 1000;
    if (frame > info_.frames()) frame = info_.frames();
    if (!f_ || !f_->seek(info_.dataOffset + frame * info_.frameBytes())) return false;
    frame_ = static_cast<uint32_t>(frame);
    return true;
  }
  uint32_t positionMs() const override {
    return info_.sampleRate ? static_cast<uint32_t>(static_cast<uint64_t>(frame_) * 1000 / info_.sampleRate) : 0;
  }
  uint32_t durationMs() const override { return info_.durationMs(); }

 private:
  AudioFile* f_ = nullptr;
  WavInfo info_;
  uint32_t frame_ = 0;
  uint8_t tmp_[1024];
};

}  // namespace

bool readWavInfo(AudioFile& f, WavInfo& out) {
  out = WavInfo{};
  uint8_t head[12];
  if (!f.readAt(0, head, sizeof(head)) || std::memcmp(head, "RIFF", 4) != 0 || std::memcmp(head + 8, "WAVE", 4) != 0) {
    return false;
  }
  uint64_t pos = sizeof(head);
  for (int i = 0; i < MAX_CHUNKS; ++i) {
    uint8_t chunk[8];
    if (!f.readAt(pos, chunk, sizeof(chunk))) return false;
    pos += sizeof(chunk);
    const uint32_t size = le32(chunk + 4);
    if (std::memcmp(chunk, "fmt ", 4) == 0) {
      uint8_t fmt[40] = {};
      const uint32_t n = size < sizeof(fmt) ? size : sizeof(fmt);
      if (n < 16 || !f.readAt(pos, fmt, n)) return false;
      uint16_t tag = le16(fmt);
      if (tag == FORMAT_EXTENSIBLE && n >= 26) tag = le16(fmt + 24);
      out.channels = le16(fmt + 2);
      out.sampleRate = le32(fmt + 4);
      out.bitsPerSample = le16(fmt + 14);
      if (tag != FORMAT_PCM || out.channels == 0 || out.channels > 8 || out.sampleRate < 4000 ||
          out.sampleRate > 192000 || (out.bitsPerSample != 16 && out.bitsPerSample != 24 && out.bitsPerSample != 32)) {
        return false;
      }
    } else if (std::memcmp(chunk, "data", 4) == 0) {
      if (!out.sampleRate || pos > UINT32_MAX) return false;
      const uint64_t inFile = f.size() > pos ? f.size() - pos : 0;
      uint64_t bytes = size == 0 || size > inFile ? inFile : size;
      if (bytes > UINT32_MAX) bytes = UINT32_MAX;
      out.dataOffset = static_cast<uint32_t>(pos);
      out.dataBytes = static_cast<uint32_t>(bytes - bytes % out.frameBytes());
      return true;
    }
    pos += static_cast<uint64_t>(size) + (size & 1);
  }
  return false;
}

void writeWavHeader(uint8_t out[kWavHeaderBytes], const uint32_t sampleRate, const uint16_t channels,
                    const uint32_t dataBytes) {
  std::memcpy(out, "RIFF", 4);
  put32(out + 4, dataBytes + kWavHeaderBytes - 8);
  std::memcpy(out + 8, "WAVEfmt ", 8);
  put32(out + 16, 16);
  put16(out + 20, FORMAT_PCM);
  put16(out + 22, channels);
  put32(out + 24, sampleRate);
  put32(out + 28, sampleRate * channels * 2);
  put16(out + 32, static_cast<uint16_t>(channels * 2));
  put16(out + 34, 16);
  std::memcpy(out + 36, "data", 4);
  put32(out + 40, dataBytes);
}

Decoder* newWavDecoder() { return new (std::nothrow) WavDecoder(); }

}  // namespace audio
