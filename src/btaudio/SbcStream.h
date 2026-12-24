#pragma once

#include <atomic>
#include <cstdint>

// Classic Bluetooth audio's sound path, the part without a radio: 10 ms blocks of 48 kHz stereo from the player go in,
// packets of SBC frames for the headphones come out. Pure (no clock, no FreeRTOS): src/btaudio/ClassicLink.cpp gives
// it the time and sends what it makes; test/bt_audio runs it on a made-up clock and decodes the packets again.
//
//   audio::LeStream --putPcm(event)--> PcmPacer (16 blocks) --128 samples at a time--> SbcPacker --packet--> A2DP
namespace btaudio {

// Blocks numbered by 10 ms events, handed out at the speed they are to be heard.
//
// The headphones have no clock the reader could follow, so the reader's own one sets the pace. It is not strict: when
// the next sound is late (a flash write stops the encoder's core for tens of ms) the pacer waits up to kPatience and
// then catches up, which the headphones' own buffer (100 ms and more) covers. Only sound later than that becomes
// silence, so a short stall costs nothing.
//
// Threads: put() and dropUnsent() on one task, take() on another; eventNow() and queued() anywhere.
class PcmPacer {
 public:
  static constexpr int kBlock = 480;     // samples (per channel) of one event: 10 ms
  static constexpr int kSlots = 16;      // blocks held
  static constexpr int kChunk = 128;     // samples (per channel) of one SBC frame
  static constexpr int kPatience = 80 * 48;     // samples the sound may be late before silence stands in for it
  static constexpr int kMaxLag = 200 * 48;      // further behind than this (everything stood still): the clock moves
  static constexpr uint32_t bytes() { return kSlots * kBlock * 2 * sizeof(int16_t); }

  void init(void* mem) { pcm_ = static_cast<int16_t*>(mem); }
  bool ready() const { return pcm_ != nullptr; }
  void start(int64_t nowUs);  // from an empty state, event 1; only while neither side runs

  // One block (kBlock stereo samples), turned down by gainQ15 (32768: as it is). Ignored when its event has gone or is
  // too far ahead.
  void put(uint32_t event, const int16_t* stereo, int32_t gainQ15);
  void dropUnsent();

  // The next kChunk stereo samples when they are due: true, and out is filled (*silent: nothing of it was sound).
  bool take(int64_t nowUs, int16_t* out, bool* silent = nullptr);

  uint32_t eventNow() const { return now_.load(); }
  uint32_t queued() const;  // blocks put and not taken yet

  struct Stats {
    uint32_t late = 0;      // chunks of silence while sound had been missing for too long
    uint32_t gaps = 0;      // chunks with a skipped event inside (the player left it out)
    uint32_t resyncs = 0;
  };
  Stats takeStats();

 private:
  static constexpr uint32_t kFree = 0;  // events start at 1
  int16_t* block(const uint32_t event) const { return pcm_ + (event % kSlots) * kBlock * 2; }
  bool have(const uint32_t event) const { return slot_[event % kSlots].load(std::memory_order_acquire) == event; }
  bool laterThan(uint32_t event) const;

  int16_t* pcm_ = nullptr;
  std::atomic<uint32_t> slot_[kSlots] = {};
  std::atomic<uint32_t> now_{1};  // the event being taken
  int at_ = 0;                    // samples of it already taken
  int64_t taken_ = 0;             // samples taken since zeroUs_
  int64_t zeroUs_ = 0;
  Stats stats_;
};

// What the headphones agreed to.
struct SbcConfig {
  bool joint = true;
  uint8_t bitpool = 51;   // 51: "high quality" at 48 kHz (345 kbit/s)
  uint16_t mtu = 0;       // of the audio channel
};
constexpr uint8_t kBestBitpool = 51;

// Octets of one 48 kHz stereo frame of 16 blocks and 8 subbands (A2DP specification, 12.9).
constexpr int sbcFrameOctets(const bool joint, const int bitpool) {
  return 4 + 8 + (16 * bitpool + (joint ? 8 : 0) + 7) / 8;
}
// Whole frames in one packet: 5 (13 ms, one 2-DH5 radio packet), fewer when the channel takes less. 0: none fits.
int sbcFramesPerPacket(int frameOctets, int mtu);

// Only one at a time: the encoder below keeps its filter memory in statics.
class SbcPacker {
 public:
  static constexpr int kMaxPacket = 5 * 128;
  static uint32_t bytes();  // for the encoder's state and the packet
  void init(void* mem);
  bool ready() const { return enc_ != nullptr; }
  bool configure(const SbcConfig& c);  // starts afresh; false: no frame fits the channel
  // One frame (PcmPacer::kChunk stereo samples). True: a packet is complete (data() .. timestamp() until the next add).
  bool add(const int16_t* stereo);

  const uint8_t* data() const { return packet_; }
  int octets() const { return sent_ * frame_; }
  int frames() const { return sent_; }
  uint32_t timestamp() const { return stamp_; }  // of its first sample
  int frameOctets() const { return frame_; }
  int framesPerPacket() const { return perPacket_; }

 private:
  void* enc_ = nullptr;
  uint8_t* packet_ = nullptr;
  int frame_ = 0;
  int perPacket_ = 0;
  int have_ = 0;
  int sent_ = 0;
  uint32_t samples_ = 0;
  uint32_t stamp_ = 0;
};

}  // namespace btaudio
