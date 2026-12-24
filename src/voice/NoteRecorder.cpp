#include "NoteRecorder.h"

#if CROSSPOINT_VOICE_NOTES

#include <Arduino.h>
#include <BoardConfig.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Wav.h>

#include <atomic>
#include <cmath>
#include <vector>
#ifndef SIMULATOR
#include <Dsp.h>
#include <Microphone.h>
#include <esp_heap_caps.h>
#endif

namespace voice::recorder {

namespace {

constexpr uint32_t RATE = 16000;
constexpr uint32_t BYTES_PER_SECOND = RATE * sizeof(int16_t);
constexpr uint32_t HEADER_EVERY_BYTES = 5 * BYTES_PER_SECOND;
constexpr uint32_t MAX_BYTES = 3 * 3600 * BYTES_PER_SECOND;
constexpr int PASSES_OFF_SCREEN = 20;

std::atomic<State> g_state{State::Idle};
std::atomic<Problem> g_problem{Problem::None};
std::atomic<bool> g_stop{false};
std::atomic<uint32_t> g_bytes{0};  // written to the file
std::string g_path;                // changed only while Idle, or by the main task
int g_passes = 0;

class NoteFile {
 public:
  bool open(const char* path) {
    file_ = Storage.open(path, O_RDWR | O_CREAT | O_TRUNC);
    return file_ && header();
  }
  bool append(const void* data, const uint32_t n) {
    if (file_.write(data, n) != n) return false;
    bytes_ += n;
    g_bytes = bytes_;
    if (bytes_ - headerAt_ < HEADER_EVERY_BYTES) return true;
    return header();
  }
  bool close() {
    const bool ok = header();
    file_.close();
    return ok;
  }
  uint32_t bytes() const { return bytes_; }

 private:
  bool header() {
    uint8_t h[audio::kWavHeaderBytes];
    audio::writeWavHeader(h, RATE, 1, bytes_);
    headerAt_ = bytes_;
    if (!file_.seek(0) || file_.write(h, sizeof(h)) != sizeof(h) || !file_.seek(sizeof(h) + bytes_)) return false;
    file_.flush();
    return true;
  }

  HalFile file_;
  uint32_t bytes_ = 0;
  uint32_t headerAt_ = 0;
};

void fail(const Problem p) {
  Problem none = Problem::None;
  g_problem.compare_exchange_strong(none, p);
  g_stop = true;
}

#ifndef SIMULATOR

constexpr uint32_t BUFFER_BYTES = 8 * BYTES_PER_SECOND;      // of sound while the card is busy
constexpr uint32_t BUFFER_BYTES_MIN = 2 * BYTES_PER_SECOND;  // enough for most cards, when memory is short
constexpr uint32_t WRITE_BYTES = 16 * 1024;
constexpr uint32_t NO_CLOCK_MS = 1500;
constexpr uint32_t SETTLE_SAMPLES = RATE / 10;  // the click of the microphone starting
constexpr uint32_t SILENT_SAMPLES = 3 * RATE;
constexpr uint32_t CAPTURE_STACK = 4096;
constexpr uint32_t WRITER_STACK = 6144;

audio::RingBuffer* g_ring = nullptr;
std::atomic<bool> g_captureDone{false};

void capture() {
  Microphone mic;
  if (!mic.begin()) {
    fail(Problem::NoMicrophone);
    return;
  }
  if (!g_stop) g_state = State::Recording;
  uint32_t heardAt = millis();
  uint32_t samples = 0;
  int16_t first = 0;
  bool changes = false;  // a working microphone never gives the same value for long
  while (!g_stop) {
    int16_t block[32];
    const int n = mic.read(block, 32, 100);
    if (n <= 0) {
      if (n < 0 || millis() - heardAt > NO_CLOCK_MS) {
        fail(Problem::NoMicrophone);
        break;
      }
      continue;
    }
    heardAt = millis();
    if (samples == 0) first = block[0];
    samples += static_cast<uint32_t>(n);
    if (!changes) {
      for (int i = 0; i < n; ++i) changes |= block[i] != first;
      if (!changes && samples > SILENT_SAMPLES) {
        fail(Problem::Silent);
        break;
      }
    }
    if (samples <= SETTLE_SAMPLES) continue;
    const uint32_t bytes = static_cast<uint32_t>(n) * sizeof(int16_t);
    if (g_ring->space() < bytes) {  // the card has not taken anything for seconds
      fail(Problem::Card);
      break;
    }
    g_ring->write(block, bytes);
  }
  mic.end();
}

void captureTask(void*) {
  capture();
  g_captureDone = true;
  vTaskDelete(nullptr);
}

void writerTask(void*) {
  {
    uint32_t ringBytes = BUFFER_BYTES;
    uint8_t* ringMemory = nullptr;
    for (;; ringBytes /= 2) {
      ringMemory = static_cast<uint8_t*>(heap_caps_malloc(ringBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (ringMemory || ringBytes <= BUFFER_BYTES_MIN) break;
    }
    auto* chunk = static_cast<uint8_t*>(heap_caps_malloc(WRITE_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    audio::RingBuffer ring;
    NoteFile file;
    g_captureDone = true;
    if (!ringMemory || !chunk) {
      fail(Problem::Memory);
    } else if (!file.open(g_path.c_str())) {
      fail(Problem::Card);
    } else {
      ring.init(ringMemory, ringBytes);
      g_ring = &ring;
      g_captureDone = false;
      // Above everything but the radios: the I2S buffers hold 90 ms.
      if (xTaskCreatePinnedToCore(captureTask, "note_mic", CAPTURE_STACK, nullptr, 10, nullptr, 0) != pdPASS) {
        g_captureDone = true;
        fail(Problem::Memory);
      }
      for (;;) {
        const bool last = g_captureDone;  // before the look at the buffer
        if (g_stop) g_state = State::Saving;
        if (ring.available() >= WRITE_BYTES || (last && ring.available() > 0)) {
          if (g_problem != Problem::Card && !file.append(chunk, ring.read(chunk, WRITE_BYTES))) fail(Problem::Card);
          if (g_problem == Problem::Card && last) break;
          if (file.bytes() >= MAX_BYTES) g_stop = true;
        } else if (last) {
          break;
        } else {
          vTaskDelay(pdMS_TO_TICKS(50));
        }
      }
      if (!file.close()) fail(Problem::Card);
    }
    g_ring = nullptr;
    free(chunk);
    free(ringMemory);
  }
  if (g_bytes == 0) Storage.remove(g_path.c_str());
  LOG_INF("VOICE", "Note: %lu ms, problem %d", static_cast<unsigned long>(lengthMs()),
          static_cast<int>(g_problem.load()));
  g_state = State::Idle;
  vTaskDelete(nullptr);
}

// Deletes itself; the microphone library makes a recording that starts meanwhile wait for it.
void prepareTask(void*) {
  Microphone::prepare();
  vTaskDelete(nullptr);
}

bool launch() {
  return xTaskCreatePinnedToCore(writerTask, "note_file", WRITER_STACK, nullptr, 3, nullptr, 0) == pdPASS;
}

void pump() {}

#else

// The simulator has no microphone: a quiet tone, in real time.
NoteFile g_file;
uint32_t g_startedAt = 0;

bool launch() {
  g_file = NoteFile();
  if (!g_file.open(g_path.c_str())) return false;
  g_startedAt = millis();
  return true;
}

void pump() {
  if (g_state == State::Idle) return;
  if (g_stop) {
    if (!g_file.close()) fail(Problem::Card);
    g_state = State::Idle;
    return;
  }
  g_state = State::Recording;
  const uint32_t due = (millis() - g_startedAt) * (RATE / 1000);
  std::vector<int16_t> tone;
  for (uint32_t at = g_file.bytes() / sizeof(int16_t); at < due; ++at) {
    tone.push_back(static_cast<int16_t>(2000 * std::sin(at * 2 * 3.14159 * 220 / RATE)));
  }
  if (!tone.empty() && !g_file.append(tone.data(), static_cast<uint32_t>(tone.size() * sizeof(int16_t)))) {
    fail(Problem::Card);
  }
}

#endif

}  // namespace

bool available() {
#ifdef SIMULATOR
  return true;
#else
  return BoardConfig::hasMic();
#endif
}

void prepare() {
#ifndef SIMULATOR
  static bool done = false;
  if (done || !available()) return;
  done = xTaskCreatePinnedToCore(prepareTask, "note_ready", CAPTURE_STACK, nullptr, 1, nullptr, 0) == pdPASS;
#endif
}

bool start(const std::string& path) {
  if (g_state != State::Idle || path.empty()) return false;
  g_path = path;
  g_bytes = 0;
  g_stop = false;
  g_problem = Problem::None;
  g_passes = 0;
  g_state = State::Starting;
  if (launch()) return true;
  g_problem = Problem::Memory;
  g_state = State::Idle;
  return false;
}

void stop() {
  if (g_state != State::Idle) g_stop = true;
}

void stopAndWait() {
  stop();
  while (g_state != State::Idle) {
    pump();
    delay(10);
  }
}

State state() { return g_state; }
Problem problem() { return g_problem; }
uint32_t lengthMs() { return static_cast<uint32_t>(static_cast<uint64_t>(g_bytes) * 1000 / BYTES_PER_SECOND); }
std::string path() { return g_bytes > 0 ? g_path : std::string(); }

void onScreen() { g_passes = 0; }

void tick() {
  if (g_state == State::Idle) return;
  if (++g_passes > PASSES_OFF_SCREEN) stop();
  pump();
}

}  // namespace voice::recorder

#endif  // CROSSPOINT_VOICE_NOTES
