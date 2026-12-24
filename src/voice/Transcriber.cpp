#include "Transcriber.h"

#if CROSSPOINT_VOICE_NOTES

#include <Arduino.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <vector>
#ifndef SIMULATOR
#include <esp_heap_caps.h>
#endif

#include "SpeechToText.h"
#include "VoiceNotes.h"
#include "audio/AudioPlayer.h"
#include "audio/HalAudioFile.h"
#include "tasr_s31.h"

namespace voice::transcriber {

namespace {

// The larger model first; the smaller one when memory is short.
constexpr const char* MODELS[] = {"/speech/oido_v2a.tnm", "/speech/oido_v2b.tnm"};
constexpr const char* WORDS = "/speech/oido_v2.tlm";
// Present while the vector instructions are tried for the first time after a start. Found at the next start, it says
// that trying them ended in a crash, and the portable code is used.
constexpr const char* TRYING = "/speech/.trying-vector";
constexpr const char* LAST_RUN = "/speech/last-run.txt";
constexpr size_t MEMORY_LEFT = 700 * 1024;  // for the screens, while a note is written out
constexpr size_t PIECE_LEFT = 300 * 1024;   // of it in one piece: the recorder's buffer for the next note

std::vector<std::string> g_queue;  // main task only
std::string g_current;             // set by the main task before the work starts
std::atomic<bool> g_running{false};
std::atomic<bool> g_stop{false};
std::atomic<bool> g_done{false};
std::atomic<int> g_percent{0};
std::atomic<Problem> g_result{Problem::None};
Problem g_problem = Problem::None;
uint32_t g_version = 0;

#ifndef SIMULATOR
constexpr uint32_t STACK = 14 * 1024;
constexpr uint32_t WORK_MS = 40;             // between the pauses that let the screen's task in
constexpr size_t INTERNAL_LEFT = 60 * 1024;  // Bluetooth and Wi-Fi need internal memory

void* fastAlloc(const size_t bytes) {
  constexpr uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  if (heap_caps_get_free_size(caps) < bytes + INTERNAL_LEFT) return nullptr;
  return heap_caps_aligned_alloc(16, bytes, caps);
}
void fastFree(void* p) { heap_caps_free(p); }

bool pause(void* user) {
  auto& last = *static_cast<uint32_t*>(user);
  if (millis() - last >= WORK_MS) {
    vTaskDelay(1);
    last = millis();
  }
  return g_stop;
}

struct FreeBig {
  void operator()(uint8_t* p) const { heap_caps_free(p); }
};
using Big = std::unique_ptr<uint8_t, FreeBig>;

Big big(const size_t bytes) {
  return Big(static_cast<uint8_t*>(heap_caps_aligned_alloc(16, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)));
}

size_t sizeOf(const char* path) {
  HalFile f = Storage.open(path, O_RDONLY);
  return f ? f.fileSize() : 0;
}

bool readFile(const char* path, uint8_t* out, const size_t bytes) {
  HalFile f = Storage.open(path, O_RDONLY);
  constexpr size_t PIECE = 32 * 1024;
  for (size_t at = 0; at < bytes && !g_stop;) {
    const size_t n = std::min(PIECE, bytes - at);
    if (!f || f.read(out + at, n) != static_cast<int>(n)) return false;
    at += n;
    vTaskDelay(1);
  }
  return !g_stop;
}

bool vectorReady() {
  static bool tried = false;
  static bool on = false;
  if (tried) return on;
  tried = true;
  if (Storage.exists(TRYING)) return false;
  const Big buffer = big(TASR_S31_CHECK_BYTES);
  if (!buffer || !Storage.writeFile(TRYING, "1")) return false;
  on = tasr_s31_begin(buffer.get()) != 0;
  Storage.remove(TRYING);
  return on;
}

// To the log, and to the card in place of the last run's figures.
void reportNoMemory() {
  char report[160];
  snprintf(report, sizeof(report),
           "No memory for speech\nPSRAM: %u free, %u in one piece. Internal: %u free, %u in one piece\n",
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
           static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM)),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
           static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
  LOG_ERR("VOICE", "%s", report);
  Storage.writeFile(LAST_RUN, report);
}

Problem work(const std::string& path) {
  const uint32_t startedAt = millis();
  const size_t wordsBytes = sizeOf(WORDS);
  const char* model = nullptr;
  size_t modelBytes = 0;
  bool any = false;
  Big modelData;
  Big wordsData;
  Big workData;
  for (const char* candidate : MODELS) {
    modelBytes = sizeOf(candidate);
    if (!modelBytes || !wordsBytes) continue;
    any = true;
    const size_t need = modelBytes + wordsBytes + 2 * MODEL_PADDING + WORK_BYTES;
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < need + MEMORY_LEFT) continue;
    modelData = big(modelBytes + MODEL_PADDING);
    wordsData = big(wordsBytes + MODEL_PADDING);
    workData = big(WORK_BYTES);
    if (modelData && wordsData && workData && heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) >= PIECE_LEFT) {
      model = candidate;
      break;
    }
    modelData.reset();
    wordsData.reset();
    workData.reset();
  }
  if (!any) return Problem::NoFiles;
  if (!model) {
    reportNoMemory();
    return Problem::Memory;
  }
  if (!readFile(model, modelData.get(), modelBytes) || !readFile(WORDS, wordsData.get(), wordsBytes)) {
    return Problem::Card;
  }

  uint32_t lastPause = millis();
  SpeechToText::Hooks hooks;
  hooks.fastAlloc = &fastAlloc;
  hooks.fastFree = &fastFree;
  hooks.pause = &pause;
  hooks.progress = [](const uint32_t done, const uint32_t total, void*) {
    g_percent = static_cast<int>(static_cast<uint64_t>(done) * 100 / total);
  };
  hooks.user = &lastPause;
  const bool vector = vectorReady();
  SpeechToText speech;
  if (!speech.load(modelData.get(), modelBytes, wordsData.get(), wordsBytes, workData.get(), WORK_BYTES, hooks)) {
    return Problem::Card;
  }
  const uint32_t loadedAt = millis();
  audio::HalAudioFile wav;
  std::string text;
  const bool ok = wav.open(path.c_str()) && speech.transcribe(wav, text);
  if (g_stop) return Problem::None;
  if (!ok) return speech.overflowed() ? Problem::Memory : Problem::Card;

  char report[256];
  snprintf(report, sizeof(report),
           "%s\nsound %lu ms, reading the speech files %lu ms, writing it out %lu ms, vector %d\n"
           "work memory %u, free PSRAM %u, internal %u, stack left %u\n",
           model, static_cast<unsigned long>(wav.size() / 32), static_cast<unsigned long>(loadedAt - startedAt),
           static_cast<unsigned long>(millis() - loadedAt), vector ? 1 : 0, static_cast<unsigned>(speech.workPeak()),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
           static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
  LOG_INF("VOICE", "%s", report);
  Storage.writeFile(LAST_RUN, report);
  if (text.empty()) return Problem::NoWords;
  return writeText(path, text) ? Problem::None : Problem::Card;
}

void task(void*) {
  g_result = work(g_current);
  g_done = true;
  vTaskDelete(nullptr);
}

// Core 1: the only one with the vector unit (FreeRTOS stops a task that uses it on core 0).
bool launch() {
  if (xTaskCreatePinnedToCore(task, "note_text", STACK, nullptr, 1, nullptr, 1) == pdPASS) return true;
  reportNoMemory();
  return false;
}
void pump() {}

#else

// The simulator shows the screens' states: a few seconds of work, then made-up text.
uint32_t g_startedAt = 0;
bool launch() {
  g_startedAt = millis();
  return true;
}
void pump() {
  if (!g_running || g_done) return;
  g_percent = std::min<int>(100, static_cast<int>((millis() - g_startedAt) / 80));
  if (g_percent < 100 && !g_stop) return;
  if (!g_stop)
    writeText(g_current, "Remember to call the library about the reserved book\n\nAnd I need milk and bread");
  g_result = Problem::None;
  g_done = true;
}

#endif

bool exists(const char* path) { return Storage.exists(path); }

void finish() {
  g_running = false;
  if (!g_stop) {
    const Problem result = g_result;
    if (result != Problem::None) g_problem = result;
    // Neither changes by itself for the next note.
    if (result == Problem::NoFiles || result == Problem::Memory) g_queue.clear();
  }
  g_current.clear();
  ++g_version;
}

void giveUpCurrent() {
  if (!g_running) return;
  g_stop = true;
  while (!g_done) {
    pump();
    delay(10);
  }
  finish();
  g_stop = false;
}

}  // namespace

bool ready() {
#ifdef SIMULATOR
  return true;
#else
  return exists(WORDS) && std::any_of(std::begin(MODELS), std::end(MODELS), &exists);
#endif
}

void add(const std::string& notePath) {
  if (notePath.empty() || waiting(notePath) || (g_running && g_current == notePath)) return;
  g_queue.push_back(notePath);
  ++g_version;
}

void addFirst(const std::string& notePath) {
  if (notePath.empty() || (g_running && g_current == notePath)) return;
  remove(notePath);
  makeRoom();
  g_queue.insert(g_queue.begin(), notePath);
  ++g_version;
}

void makeRoom() {
  if (!g_running) return;
  const std::string again = g_current;
  giveUpCurrent();
  g_queue.insert(g_queue.begin(), again);
}

void remove(const std::string& notePath) {
  g_queue.erase(std::remove(g_queue.begin(), g_queue.end(), notePath), g_queue.end());
  if (g_running && g_current == notePath) giveUpCurrent();
}

bool busy() { return g_running || !g_queue.empty(); }

bool waiting(const std::string& notePath) {
  return std::find(g_queue.begin(), g_queue.end(), notePath) != g_queue.end();
}

std::string current(int& percent) {
  percent = g_percent;
  return g_running ? g_current : std::string();
}

uint32_t version() { return g_version; }

Problem takeProblem() {
  const Problem p = g_problem;
  g_problem = Problem::None;
  return p;
}

void stopAndWait() {
  g_queue.clear();
  giveUpCurrent();
}

void tick() {
  pump();
  if (g_running && g_done) finish();
  if (g_running || g_queue.empty()) return;
  audio::beforeSoundHook = &makeRoom;
  if (!audio::Player::get().releaseMemory()) return;  // the note waits until the sound ends
  g_current = g_queue.front();
  g_queue.erase(g_queue.begin());
  g_stop = g_done = false;
  g_percent = 0;
  g_running = true;
  if (!launch()) {
    g_result = Problem::Memory;
    finish();
  }
}

}  // namespace voice::transcriber

#endif  // CROSSPOINT_VOICE_NOTES
