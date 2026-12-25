#include "AlarmSound.h"

#include <Arduino.h>
#include <Logging.h>

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>

#include "audio/AudioPlayer.h"

#ifndef SIMULATOR
#include <MetalioAudio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#endif

namespace alarmsound {
namespace {
std::atomic<bool> wanted{false};
bool paused = false;  // what was playing, by start()

#ifndef SIMULATOR
namespace metalio = freeink::metalio;

constexpr uint32_t STACK = 4096;
constexpr uint32_t OPEN_TRIES_MS = 5000;  // the player takes a moment to let go of the speaker

// Three short notes, then a rest.
constexpr int NOTE_MS = 130;
constexpr int GAP_MS = 70;
constexpr int NOTES = 3;
constexpr int ROUND_MS = 1500;
constexpr float NOTE_HZ[NOTES] = {1568.0f, 1568.0f, 2093.0f};
constexpr int FADE = metalio::AUDIO_RATE / 200;  // samples, 5 ms: a note that begins at once clicks
constexpr float LEVEL = 0.6f;

const char owner = 0;  // its address names this side of the bus
std::atomic<bool> taskRuns{false};

int32_t sampleAt(const int at) {
  constexpr int step = metalio::AUDIO_RATE / 1000 * (NOTE_MS + GAP_MS);
  constexpr int length = metalio::AUDIO_RATE / 1000 * NOTE_MS;
  const int note = at / step;
  const int in = at % step;
  if (note >= NOTES || in >= length) return 0;
  const float fade = std::min(1.0f, static_cast<float>(std::min(in, length - in)) / FADE);
  const float angle = 2 * static_cast<float>(M_PI) * NOTE_HZ[note] * in / metalio::AUDIO_RATE;
  return static_cast<int32_t>(std::sin(angle) * fade * LEVEL * INT32_MAX);
}

void play() {
  metalio::setAudioAmplifier(true);
  constexpr int FRAMES = 160;
  int32_t frames[2 * FRAMES];
  int at = 0;
  while (wanted.load()) {
    for (int i = 0; i < FRAMES; ++i) {
      frames[2 * i] = frames[2 * i + 1] = sampleAt(at);
      if (++at == metalio::AUDIO_RATE / 1000 * ROUND_MS) at = 0;
    }
    size_t written = 0;
    i2s_channel_write(metalio::audioBus().tx, frames, sizeof(frames), &written, 100);
    if (written == 0) vTaskDelay(pdMS_TO_TICKS(10));
  }
  metalio::setAudioAmplifier(false);
}

void task(void*) {
  do {
    const uint32_t from = millis();
    bool open = false;
    while (wanted.load() && !(open = metalio::openAudio(&owner, false)) && millis() - from < OPEN_TRIES_MS) {
      vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (open) {
      play();
      metalio::releaseAudio(&owner, false);
    } else if (wanted.exchange(false)) {
      LOG_ERR("TMR", "The speaker cannot be opened");
    }
    taskRuns = false;
    // Wanted again since play() ended, and no other task was started for it.
  } while (wanted.load() && !taskRuns.exchange(true));
  vTaskDelete(nullptr);
}
#endif
}  // namespace

void start() {
  wanted = true;
  audio::Player& player = audio::Player::get();
  if (player.playing()) {
    player.pause();
    paused = true;
  }
#ifndef SIMULATOR
  if (taskRuns.exchange(true)) return;
  if (xTaskCreatePinnedToCore(task, "alarm", STACK, nullptr, 5, nullptr, 0) != pdPASS) {
    LOG_ERR("TMR", "No memory for the sound");
    taskRuns = false;
  }
#endif
}

void stop() {
  wanted = false;
  if (!paused) return;
  paused = false;
#ifndef SIMULATOR
  // The player opens the speaker itself.
  for (int i = 0; i < 50 && taskRuns.load(); ++i) delay(10);
#endif
  audio::Player::get().resume();
}

}  // namespace alarmsound
