#pragma once

// When to look for headphones that dropped off on their own, and when to stop. Pure (no clock, no radio):
// ClassicLink.cpp tells it what happened and asks what to do. Each try is a full connection; the tries come 2, 5, 10,
// 20, 30, 30 ... seconds apart. It ends after the caller's limit or kMaxTries tries, whichever comes first. A drop the
// user asked for never starts it (cancel()). A loss while it is already looking changes nothing; a loss after it has
// stopped, or after the headphones were back, starts it afresh.
//
// Times are milliseconds on a 32-bit clock that may wrap (millis()).

#include <cstdint>

namespace btaudio {

class Reconnect {
 public:
  enum class Do : uint8_t {
    Nothing,
    TryAll,    // search for the earbuds and set the stream up again
    TryOther,  // ask the missing bud back next to the playing one
    GiveUp,    // the limit is reached: say so (returned once)
  };
  enum class Kind : uint8_t { All, Other };

  static constexpr uint8_t kMaxTries = 8;
  static constexpr uint32_t kOtherLimitMs = 10u * 60u * 1000u;
  static constexpr uint32_t kGapsAllMs[5] = {2000, 5000, 10000, 20000, 30000};
  static constexpr uint32_t kGapsOtherMs[4] = {5000, 10000, 20000, 30000};

  // 4d.1: for this long after a loss, "everything plays" is not believed: the stream's own state may not have caught up
  // with the loss yet (4d hardware run 2: the poll in the same pass as the loss still saw both buds and ended the
  // search it had just started; nothing was ever looked for).
  static constexpr uint32_t kSettleMs = 1500;

  // A bud's link dropped although nobody asked for it. otherPlays: the other bud still streams.
  void lost(const uint32_t now, const bool otherPlays, const uint32_t allLimitMs) {
    allLimitMs_ = allLimitMs;
    lostAt_ = now;
    const Kind kind = otherPlays ? Kind::Other : Kind::All;
    if (active_ && kind == kind_) return;  // already looking: a bud that drops again mid-try does not reset the count
    begin(now, kind);
  }

  // The earbuds were let go on purpose (Disconnect, the wired output, sleep, Wi-Fi, Forget), or asked for afresh.
  void cancel() {
    active_ = false;
    gaveUp_ = false;
  }

  // Every pass of the manager. somePlays: a stream runs; allPlay: nothing is missing any more.
  Do poll(const uint32_t now, const bool somePlays, const bool allPlay) {
    if (!active_) return Do::Nothing;
    if (allPlay) {
      if (since(now, lostAt_) < static_cast<int32_t>(kSettleMs)) return Do::Nothing;  // not caught up with the loss yet
      active_ = false;
      return Do::Nothing;
    }
    const Kind kind = somePlays ? Kind::Other : Kind::All;
    if (kind != kind_) begin(now, kind);  // the first bud is back (or went too): the other one's own count
    if (tries_ >= kMaxTries || since(now, startedAt_) >= static_cast<int32_t>(limitMs())) {
      active_ = false;
      gaveUp_ = true;
      return Do::GiveUp;
    }
    if (since(now, nextAt_) < 0) return Do::Nothing;
    return kind_ == Kind::All ? Do::TryAll : Do::TryOther;
  }

  // A try has ended without everything being back (poll() says so otherwise).
  void tried(const uint32_t now) {
    if (!active_) return;
    if (tries_ < 255) tries_++;
    nextAt_ = now + gap(kind_, tries_);
  }

  bool active() const { return active_; }  // looking, or waiting for the next try
  bool gaveUp() const { return gaveUp_; }  // stopped at the limit; stays until cancel() or the next loss
  Kind kind() const { return kind_; }
  uint8_t tries() const { return tries_; }
  // Seconds left before it stops (0 when not active).
  uint32_t secondsLeft(const uint32_t now) const {
    if (!active_) return 0;
    const int32_t left = static_cast<int32_t>(limitMs()) - since(now, startedAt_);
    return left > 0 ? static_cast<uint32_t>(left) / 1000u : 0;
  }

  // The wait before try number `tries` (0: the first one after the loss).
  static uint32_t gap(const Kind kind, const uint8_t tries) {
    if (kind == Kind::All) return kGapsAllMs[tries < 5 ? tries : 4];
    return kGapsOtherMs[tries < 4 ? tries : 3];
  }

 private:
  static int32_t since(const uint32_t now, const uint32_t then) { return static_cast<int32_t>(now - then); }
  uint32_t limitMs() const { return kind_ == Kind::All ? allLimitMs_ : kOtherLimitMs; }
  void begin(const uint32_t now, const Kind kind) {
    active_ = true;
    gaveUp_ = false;
    kind_ = kind;
    tries_ = 0;
    startedAt_ = now;
    nextAt_ = now + gap(kind, 0);
  }

  bool active_ = false;
  bool gaveUp_ = false;
  Kind kind_ = Kind::All;
  uint8_t tries_ = 0;
  uint32_t startedAt_ = 0;
  uint32_t nextAt_ = 0;
  uint32_t lostAt_ = 0;
  uint32_t allLimitMs_ = 120000;
};

}  // namespace btaudio
