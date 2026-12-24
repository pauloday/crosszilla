#include "SbcStream.h"

#if CROSSFADE_AUDIO_CLASSIC

#include <cstring>

extern "C" {
#include <sbc_encoder.h>
}

namespace btaudio {

namespace {
inline int32_t evDiff(const uint32_t a, const uint32_t b) { return static_cast<int32_t>(a - b); }
}  // namespace

void PcmPacer::start(const int64_t nowUs) {
  for (auto& s : slot_) s.store(kFree);
  now_.store(1);
  at_ = 0;
  taken_ = 0;
  zeroUs_ = nowUs;
  stats_ = Stats{};
}

void PcmPacer::put(const uint32_t event, const int16_t* stereo, int32_t gainQ15) {
  if (!pcm_ || event == kFree) return;
  const int32_t ahead = evDiff(event, now_.load());
  if (ahead < 0 || ahead >= kSlots - 1) return;
  auto& slot = slot_[event % kSlots];
  slot.store(kFree, std::memory_order_relaxed);
  int16_t* to = block(event);
  if (gainQ15 >= 32768) {
    memcpy(to, stereo, kBlock * 2 * sizeof(int16_t));
  } else {
    if (gainQ15 < 0) gainQ15 = 0;
    for (int i = 0; i < kBlock * 2; i++) to[i] = static_cast<int16_t>((static_cast<int32_t>(stereo[i]) * gainQ15) >> 15);
  }
  slot.store(event, std::memory_order_release);
}

void PcmPacer::dropUnsent() {
  const uint32_t now = now_.load();
  // The block being taken stays: the other task may be in the middle of it.
  for (auto& s : slot_) {
    uint32_t e = s.load();
    if (e != kFree && e != now) s.compare_exchange_strong(e, kFree);
  }
}

bool PcmPacer::laterThan(const uint32_t event) const {
  for (const auto& s : slot_) {
    const uint32_t e = s.load(std::memory_order_acquire);
    if (e != kFree && evDiff(e, event) > 0) return true;
  }
  return false;
}

uint32_t PcmPacer::queued() const {
  const uint32_t now = now_.load();
  uint32_t n = 0;
  for (const auto& s : slot_) {
    const uint32_t e = s.load();
    if (e != kFree && evDiff(e, now) >= 0) n++;
  }
  return n;
}

bool PcmPacer::take(const int64_t nowUs, int16_t* out, bool* silent) {
  if (silent) *silent = false;
  int64_t lag = (nowUs - zeroUs_) * 48 / 1000 - taken_;
  if (lag < kChunk) return false;
  if (lag > kMaxLag) {
    // Everything stood still for a while: carry on from here instead of sending all of it at once.
    zeroUs_ += (lag - kPatience) * 1000 / 48;
    lag = kPatience;
    stats_.resyncs++;
  }
  // What this chunk needs: the event being taken and, at its end, the one after it.
  const uint32_t first = now_.load();
  const bool two = at_ + kChunk > kBlock;
  const bool have1 = have(first);
  const bool have2 = !two || have(first + 1);
  if (!have1 || !have2) {
    const uint32_t missing = !have1 ? first : first + 1;
    if (laterThan(missing)) {
      stats_.gaps++;  // left out: later sound is here already
    } else if (lag < kPatience) {
      return false;   // it may still come
    } else {
      stats_.late++;
    }
  }
  const int n1 = two ? kBlock - at_ : kChunk;
  if (have1)
    memcpy(out, block(first) + at_ * 2, n1 * 2 * sizeof(int16_t));
  else
    memset(out, 0, n1 * 2 * sizeof(int16_t));
  if (two) {
    if (have2)
      memcpy(out + n1 * 2, block(first + 1), (kChunk - n1) * 2 * sizeof(int16_t));
    else
      memset(out + n1 * 2, 0, (kChunk - n1) * 2 * sizeof(int16_t));
  }
  if (silent) *silent = !have1 && (!two || !have2);
  at_ += kChunk;
  taken_ += kChunk;
  if (at_ >= kBlock) {
    at_ -= kBlock;
    uint32_t e = first;
    now_.store(first + 1);
    slot_[first % kSlots].compare_exchange_strong(e, kFree);
  }
  return true;
}

PcmPacer::Stats PcmPacer::takeStats() {
  const Stats s = stats_;
  stats_ = Stats{};
  return s;
}

int sbcFramesPerPacket(const int frameOctets, const int mtu) {
  // 12 octets RTP header, 1 for the frame count, and a little room (the stack checks the frames alone).
  const int room = mtu - 20;
  int n = frameOctets > 0 && room > 0 ? room / frameOctets : 0;
  if (n > 5) n = 5;
  while (n > 0 && n * frameOctets > SbcPacker::kMaxPacket) n--;
  return n;
}

uint32_t SbcPacker::bytes() { return ((sizeof(SBC_ENC_PARAMS) + 7) & ~7u) + kMaxPacket; }

void SbcPacker::init(void* mem) {
  enc_ = mem;
  packet_ = static_cast<uint8_t*>(mem) + ((sizeof(SBC_ENC_PARAMS) + 7) & ~7u);
}

bool SbcPacker::configure(const SbcConfig& c) {
  auto* enc = static_cast<SBC_ENC_PARAMS*>(enc_);
  if (!enc || c.bitpool < 2) return false;
  memset(enc, 0, sizeof(*enc));
  enc->s16SamplingFreq = SBC_sf48000;
  enc->s16ChannelMode = c.joint ? SBC_JOINT_STEREO : SBC_STEREO;
  enc->s16NumOfSubBands = 8;
  enc->s16NumOfBlocks = 16;
  enc->s16AllocationMethod = SBC_LOUDNESS;
  enc->sbc_mode = SBC_MODE_STD;
  enc->u16BitRate = 345;
  SBC_Encoder_Init(enc);
  enc->s16BitPool = c.bitpool;  // Init works one out from the bit rate; the agreed one counts
  frame_ = sbcFrameOctets(c.joint, c.bitpool);
  perPacket_ = sbcFramesPerPacket(frame_, c.mtu);
  have_ = sent_ = 0;
  samples_ = stamp_ = 0;
  return perPacket_ > 0;
}

bool SbcPacker::add(const int16_t* stereo) {
  auto* enc = static_cast<SBC_ENC_PARAMS*>(enc_);
  if (!enc || perPacket_ <= 0) return false;
  if (have_ == 0) stamp_ = samples_;
  memcpy(enc->as16PcmBuffer, stereo, PcmPacer::kChunk * 2 * sizeof(int16_t));
  enc->pu8Packet = packet_ + have_ * frame_;
  SBC_Encoder(enc);
  have_++;
  samples_ += PcmPacer::kChunk;
  if (have_ < perPacket_) return false;
  sent_ = have_;
  have_ = 0;
  return true;
}

}  // namespace btaudio

#endif  // CROSSFADE_AUDIO_CLASSIC
