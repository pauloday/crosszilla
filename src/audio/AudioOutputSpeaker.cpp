// The output's speaker route: the reader's own speaker, behind the Metalio boards' audio module (MetalioAudio.h).
#include "AudioConfig.h"

#if CROSSFADE_AUDIO

#include "AudioOutput.h"
#include "AudioOutputShared.h"

#if CROSSFADE_AUDIO_SPEAKER && CROSSFADE_AUDIO_USB
#include <Arduino.h>
#include <MetalioAudio.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

#include <algorithm>
#include <mutex>

#include "AudioLog.h"
#include "SpeakerSound.h"

namespace audio {

namespace {

namespace metalio = freeink::metalio;

constexpr uint32_t RATE = 48000;  // what the output gives
constexpr uint32_t DMA_MS = 90;   // the driver's 6 buffers of 240 frames
constexpr int MAX_SAMPLES = kFeedFrames / SpeakerDecimator::kFactor + 1;
constexpr uint32_t FEEDER_STACK = 4096;

const char g_owner = 0;  // its address names this side of the bus

// The feeder task writes; everything else happens while `running` is off and the feeder is out of its step.
class SpeakerSink final : public OutputSink {
 public:
  SinkWrite write(const int16_t* stereo, const uint32_t frames) override {
    if (!push()) return SinkWrite::Full;
    int16_t mono[MAX_SAMPLES];
    const int n = decimator_.process(stereo, frames, mono);
    const int32_t gain = speakerGain(Output::get().volume());
    for (int i = 0; i < n; i++) slots_[2 * i] = slots_[2 * i + 1] = static_cast<int32_t>(mono[i]) * gain * 2;
    bytes_ = static_cast<size_t>(n) * 2 * sizeof(slots_[0]);
    sent_ = 0;
    push();
    return SinkWrite::Ok;
  }
  void reset() {
    decimator_.reset();
    bytes_ = sent_ = 0;
  }

 private:
  // True when nothing of the last chunk is left.
  bool push() {
    if (sent_ < bytes_) {
      size_t written = 0;
      i2s_channel_write(metalio::audioBus().tx, reinterpret_cast<const uint8_t*>(slots_) + sent_, bytes_ - sent_,
                        &written, 0);
      sent_ += written;
      if (written) lastWrite = millis();
    }
    return sent_ >= bytes_;
  }

  SpeakerDecimator decimator_;
  int32_t slots_[MAX_SAMPLES * 2] = {};
  size_t bytes_ = 0;
  size_t sent_ = 0;

 public:
  std::atomic<uint32_t> lastWrite{0};
};

SpeakerSink g_sink;
std::atomic<bool> g_open{false};
std::atomic<bool> g_busy{false};
TaskHandle_t g_feeder = nullptr;

void feederTask(void*) {
  Output& out = Output::get();
  for (;;) {
    g_busy = true;
    const FeedStep step = out.route() == OutputRoute::Speaker && g_open.load() ? out.feedStep(g_sink) : FeedStep::Idle;
    g_busy = false;
    if (step == FeedStep::Idle) {
      vTaskDelay(pdMS_TO_TICKS(20));
    } else if (step != FeedStep::Sent) {
      vTaskDelay(pdMS_TO_TICKS(3));
    }
  }
}

void waitForFeeder() {
  while (g_busy.load()) vTaskDelay(1);
}

void setStatus(const OutputState state, const uint32_t streamRate) {
  SpinLock::Guard guard(outdetail::statusLock);
  OutputStatus& st = outdetail::speakerStatus;
  st.state = state;
  st.rates[0] = RATE;
  st.rateCount = 1;
  st.streamRate = streamRate;
  st.volumeControl = true;
  outdetail::bump();
}

}  // namespace

uint32_t outdetail::speakerQueuedMs() {
  const uint32_t since = millis() - g_sink.lastWrite.load();
  return g_open.load() && since < DMA_MS ? DMA_MS - since : 0;
}

bool Output::speakerStart() {
  if (speakerStarted_.load()) return true;
  if (!allocRing()) return false;
  // The stack in PSRAM, as the Bluetooth feeder's: internal RAM is for the radios.
  if (!g_feeder && xTaskCreatePinnedToCoreWithCaps(feederTask, "speaker", FEEDER_STACK, nullptr, 6, &g_feeder, 0,
                                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    log::line("speaker: no memory for its task");
    return false;
  }
  setStatus(OutputState::Ready, 0);
  speakerStarted_ = true;
  return true;
}

bool Output::speakerOpenStream(const uint32_t rate) {
  if (!speakerStarted_.load() || rate != RATE) return false;
  if (g_open.load()) return true;
  const uint32_t startedAt = millis();
  if (!metalio::openAudio(&g_owner, false)) {
    log::line("speaker: the audio module cannot be opened");
    return false;
  }
  g_sink.reset();
  g_open = true;
  setStatus(OutputState::Ready, RATE);
  log::line("speaker on in %lu ms", static_cast<unsigned long>(millis() - startedAt));
  return true;
}

bool Output::speakerSetRunning(const bool running, const uint32_t fadeMs) {
  if (running) {
    if (!speakerOpenStream(RATE)) return false;
    metalio::setAudioAmplifier(true);
    requestFade(true, fadeMs);
    running_ = true;
    return true;
  }
  if (running_.load() && fadeMs > 0) fadeOutAndDrain();
  speakerClose();
  return true;
}

// Gives the module and its 23 KB of internal DMA memory back.
void Output::speakerClose() {
  running_ = false;
  waitForFeeder();
  if (!g_open.exchange(false)) return;
  waitForFeeder();  // a step that saw it open
  metalio::setAudioAmplifier(false);
  metalio::releaseAudio(&g_owner, false);
  setStatus(OutputState::Ready, 0);
}

void Output::speakerFlush() {
  running_ = false;
  waitForFeeder();
  ring_.clear();
  noteFlush();
  g_sink.reset();
}

}  // namespace audio

#else  // the simulator plays it on the pretend earphones, and other builds have no speaker

namespace audio {

uint32_t outdetail::speakerQueuedMs() { return 0; }
bool Output::speakerStart() { return false; }
bool Output::speakerOpenStream(uint32_t) { return false; }
bool Output::speakerSetRunning(bool, uint32_t) { return false; }
void Output::speakerClose() {}
void Output::speakerFlush() {}

}  // namespace audio

#endif

#endif  // CROSSFADE_AUDIO
