#pragma once

#include <AudioFile.h>

#include <cstddef>
#include <cstdint>
#include <string>

struct tasr_nemo;
struct tasr_lm;
struct tasr_decoder;

// Speech to text on the reader itself (lib/Oido, English). Nothing here knows about tasks, screens or the card: the
// caller supplies the files and the memory, so the same code runs in the host test (test/voice).
namespace voice {

// Speech longer than this is cut at its quietest place: the engine's working memory grows with the length.
constexpr int MAX_SPEECH_SECONDS = 12;
// What load() and transcribe() work in, measured by test/voice for the larger model and MAX_SPEECH_SECONDS.
constexpr size_t WORK_BYTES = 2880 * 1024;
// The engine reads a little past the end of its weights.
constexpr size_t MODEL_PADDING = 32;

// Hands out pieces of one block. The engine does not check its allocations, so its memory is set aside before it
// starts instead of being taken from a heap that other screens use at the same time.
class Arena {
 public:
  void init(void* block, size_t bytes);
  void* take(size_t bytes);  // 16-byte aligned; nullptr when full
  void give(void* p);
  bool owns(const void* p) const { return p >= base_ && p < base_ + size_; }
  size_t peak() const { return peak_; }

 private:
  struct Head {
    size_t bytes;  // with this header
    Head* next;    // by address
    bool used;
    uint8_t pad[16 - (sizeof(size_t) + sizeof(void*) + sizeof(bool)) % 16];
  };
  static_assert(sizeof(Head) % 16 == 0);
  uint8_t* base_ = nullptr;
  size_t size_ = 0;
  size_t used_ = 0;
  size_t peak_ = 0;
};

class SpeechToText {
 public:
  struct Hooks {
    // Memory for the inner loops, faster than the work block; may be null or return nullptr.
    void* (*fastAlloc)(size_t bytes) = nullptr;
    void (*fastFree)(void* p) = nullptr;
    // Called every few milliseconds of work. True stops: transcribe() then returns false.
    bool (*pause)(void* user) = nullptr;
    // Bytes of audio read so far.
    void (*progress)(uint32_t done, uint32_t total, void* user) = nullptr;
    void* user = nullptr;
  };

  ~SpeechToText() { unload(); }
  // Everything stays the caller's and must outlive this. `model` has MODEL_PADDING spare bytes; model, words and work
  // are 16-byte aligned.
  bool load(const uint8_t* model, size_t modelBytes, const uint8_t* words, size_t wordsBytes, void* work,
            size_t workBytes, const Hooks& hooks);
  void unload();
  // 16 kHz mono 16-bit. Appends to `text`, a paragraph for each long pause. False: cannot be read, or stopped.
  bool transcribe(audio::AudioFile& wav, std::string& text);
  // Out of working memory: the text cannot be trusted.
  bool overflowed() const { return overflowed_; }
  size_t workPeak() const { return arena_.peak(); }
  bool stopped() const { return stopped_; }

 private:
  static void* alloc(size_t bytes, int kind);
  static void release(void* p);
  static void run(void (*fn)(void*, int, int, int), void* ctx, int n);
  void utterance(const int16_t* pcm, int n, bool newParagraph, std::string& text);

  Arena arena_;
  Hooks hooks_;
  tasr_nemo* model_ = nullptr;
  tasr_lm* words_ = nullptr;
  tasr_decoder* decoder_ = nullptr;
  bool overflowed_ = false;
  bool stopped_ = false;
};

// "i was there" -> "I was there": the engine writes lower case without punctuation.
void tidySentence(std::string& text);

}  // namespace voice
