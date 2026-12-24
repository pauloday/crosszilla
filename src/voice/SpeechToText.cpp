#include "SpeechToText.h"

#if CROSSPOINT_VOICE_NOTES

#include <Wav.h>
#include <tasr_nemo.h>
#include <tasr_seg.h>
#include <tinyasr.h>
extern "C" {
#include <tinyasr_lm.h>
}

#include <cstdlib>
#include <cstring>

namespace voice {

namespace {

constexpr int RATE = 16000;
constexpr int BLOCK = 320;  // 20 ms, what the segmenter takes
constexpr int MAX_SAMPLES = MAX_SPEECH_SECONDS * RATE;
constexpr int QUIET_BLOCKS = 5;                     // a forced cut looks for the quietest 0.1 s
constexpr int PARAGRAPH_SAMPLES = RATE + RATE / 4;  // after the 0.8 s that end an utterance
constexpr int TEXT_BYTES = 4096;                    // of one utterance
constexpr int VOCABULARY = 1025;                    // with the blank
constexpr int BEAM = 4;
constexpr int TOP_K = 6;

SpeechToText* active = nullptr;  // the engine's hooks carry no context

uint32_t word(const uint8_t* blob, const int index) {
  uint32_t v;
  memcpy(&v, blob + 4 + index * 4, sizeof(v));
  return v;
}

// The two version 2 models only: WORK_BYTES is measured for them.
bool knownModel(const uint8_t* blob, const size_t bytes) {
  return bytes > 64 && memcmp(blob, "TNM1", 4) == 0 && word(blob, 1) == 176 && word(blob, 2) == 4 &&
         word(blob, 3) == 704 && word(blob, 4) == 31 && word(blob, 5) <= 16 && word(blob, 6) == 64 &&
         word(blob, 7) == VOCABULARY - 1 && word(blob, 9) == 0 && word(blob, 13) == 2;
}

// Where to cut speech that filled the buffer: the quietest place in its second half.
int quietest(const int16_t* pcm, const int n) {
  int best = n;
  float least = 0;
  for (int at = n / 2; at + QUIET_BLOCKS * BLOCK <= n; at += BLOCK) {
    float energy = 0;
    for (int i = at; i < at + QUIET_BLOCKS * BLOCK; ++i) energy += static_cast<float>(pcm[i]) * pcm[i];
    if (best == n || energy < least) {
      least = energy;
      best = at + QUIET_BLOCKS * BLOCK / 2;
    }
  }
  return best;
}

}  // namespace

void Arena::init(void* block, const size_t bytes) {
  base_ = static_cast<uint8_t*>(block);
  size_ = bytes & ~static_cast<size_t>(15);
  used_ = peak_ = 0;
  auto* h = reinterpret_cast<Head*>(base_);
  h->bytes = size_;
  h->next = nullptr;
  h->used = false;
}

void* Arena::take(const size_t bytes) {
  if (!base_ || bytes > size_) return nullptr;
  const size_t need = ((bytes + 15) & ~static_cast<size_t>(15)) + sizeof(Head);
  Head* best = nullptr;
  for (Head* h = reinterpret_cast<Head*>(base_); h; h = h->next) {
    if (!h->used && h->bytes >= need && (!best || h->bytes < best->bytes)) best = h;
  }
  if (!best) return nullptr;
  if (best->bytes - need > sizeof(Head)) {
    auto* rest = reinterpret_cast<Head*>(reinterpret_cast<uint8_t*>(best) + need);
    rest->bytes = best->bytes - need;
    rest->next = best->next;
    rest->used = false;
    best->bytes = need;
    best->next = rest;
  }
  best->used = true;
  used_ += best->bytes;
  // The end of the furthest piece: gaps between pieces count too.
  const size_t end = static_cast<size_t>(reinterpret_cast<uint8_t*>(best) - base_) + best->bytes;
  if (end > peak_) peak_ = end;
  return best + 1;
}

void Arena::give(void* p) {
  auto* mine = static_cast<Head*>(p) - 1;
  mine->used = false;
  used_ -= mine->bytes;
  for (Head* h = reinterpret_cast<Head*>(base_); h; h = h->next) {
    while (!h->used && h->next && !h->next->used) {
      h->bytes += h->next->bytes;
      h->next = h->next->next;
    }
  }
}

void* SpeechToText::alloc(const size_t bytes, const int kind) {
  if (kind == 1 && active->hooks_.fastAlloc) {
    if (void* p = active->hooks_.fastAlloc(bytes)) return memset(p, 0, bytes);
  }
  // Zeroed, as the engine's own allocator does: it relies on that (the rows around the convolution's input).
  if (void* p = active->arena_.take(bytes)) return memset(p, 0, bytes);
  // Cannot happen while WORK_BYTES holds. The engine would write to address 0: end here, with a message.
  active->overflowed_ = true;
  abort();
}

void SpeechToText::release(void* p) {
  if (!p) return;
  if (active->arena_.owns(p)) {
    active->arena_.give(p);
  } else if (active->hooks_.fastFree) {
    active->hooks_.fastFree(p);
  }
}

void SpeechToText::run(void (*fn)(void*, int, int, int), void* ctx, const int n) {
  if (!active->stopped_ && active->hooks_.pause && active->hooks_.pause(active->hooks_.user)) active->stopped_ = true;
  // Once stopped the rest of the utterance is skipped: its text is thrown away.
  if (!active->stopped_) fn(ctx, 0, n, 0);
}

bool SpeechToText::load(const uint8_t* model, const size_t modelBytes, const uint8_t* words, const size_t wordsBytes,
                        void* work, const size_t workBytes, const Hooks& hooks) {
  if (active || workBytes < WORK_BYTES || !knownModel(model, modelBytes)) return false;
  hooks_ = hooks;
  stopped_ = overflowed_ = false;
  arena_.init(work, workBytes);
  active = this;
  tasr_alloc = &alloc;
  tasr_free = &release;
  tasr_parallel = &run;
  model_ = tasr_nemo_load(model, modelBytes);
  words_ = model_ ? tasr_lm_load(words, wordsBytes) : nullptr;
  if (words_) {
    decoder_ =
        tasr_decoder_create(words_, VOCABULARY, BEAM, TOP_K, tasr_lm_weight(words_, 0.3f), tasr_lm_bonus(words_, 0.5f));
  }
  if (decoder_) return true;
  unload();
  return false;
}

void SpeechToText::unload() {
  if (active != this) return;
  if (decoder_) tasr_decoder_free(decoder_);
  if (words_) tasr_lm_free(words_);
  if (model_) tasr_nemo_free(model_);
  tasr_nemo_free_tables();
  decoder_ = nullptr;
  words_ = nullptr;
  model_ = nullptr;
  active = nullptr;
}

void SpeechToText::utterance(const int16_t* pcm, const int n, const bool newParagraph, std::string& text) {
  auto* out = static_cast<char*>(arena_.take(TEXT_BYTES));
  if (!out) {
    overflowed_ = true;
    return;
  }
  tasr_nemo_transcribe(model_, pcm, n, decoder_, out, TEXT_BYTES, nullptr, 0, nullptr);
  if (!stopped_ && out[0]) {
    std::string piece = out;
    if (text.empty() || newParagraph) {
      if (!text.empty()) text += "\n\n";
      if (piece[0] >= 'a' && piece[0] <= 'z') piece[0] = static_cast<char>(piece[0] - 'a' + 'A');
    } else {
      text += ' ';
    }
    tidySentence(piece);
    text += piece;
  }
  arena_.give(out);
}

bool SpeechToText::transcribe(audio::AudioFile& wav, std::string& text) {
  audio::WavInfo info;
  if (active != this || !audio::readWavInfo(wav, info) || info.sampleRate != RATE || info.channels != 1 ||
      info.bitsPerSample != 16 || !wav.seek(info.dataOffset)) {
    return false;
  }
  auto* buffer = static_cast<int16_t*>(arena_.take(MAX_SAMPLES * sizeof(int16_t)));
  if (!buffer) {
    overflowed_ = true;
    return false;
  }
  tasr_seg_t seg;
  tasr_seg_init(&seg, buffer, MAX_SAMPLES);

  const uint32_t total = info.frames();
  uint32_t at = 0;
  uint32_t lastEnd = 0;  // where the last utterance ended
  bool ok = true;
  bool first = true;
  // One piece of speech: its text, and whether the pause before it makes it a paragraph.
  const auto speak = [&](const int n, const int stillInBuffer) {
    const uint32_t end = at - static_cast<uint32_t>(stillInBuffer);
    const uint32_t begin = end - static_cast<uint32_t>(n);
    utterance(buffer, n, !first && begin > lastEnd + PARAGRAPH_SAMPLES, text);
    first = false;
    lastEnd = end;
  };

  while (at < total && !stopped_ && !overflowed_) {
    int16_t block[BLOCK] = {};
    const uint32_t n = total - at < BLOCK ? total - at : BLOCK;
    if (!wav.readFully(block, n * sizeof(int16_t))) {
      ok = false;
      break;
    }
    at += n;
    const int ready = tasr_seg_feed(&seg, block, static_cast<int>(n));
    if (ready >= MAX_SAMPLES) {
      // Full in the middle of speech: the text up to a quiet place, and the rest stays for the next piece.
      const int cut = quietest(buffer, ready);
      speak(cut, ready - cut);
      memmove(buffer, buffer + cut, static_cast<size_t>(ready - cut) * sizeof(int16_t));
      seg.n = ready - cut;
    } else if (ready > 0) {
      speak(ready, 0);
      tasr_seg_next(&seg);
    }
    if (hooks_.progress) hooks_.progress(at, total, hooks_.user);
  }
  if (ok && !stopped_ && !overflowed_ && seg.speech && seg.voiced >= TASR_SEG_MIN_VOICED) speak(seg.n, 0);
  arena_.give(buffer);
  return ok && !stopped_ && !overflowed_;
}

void tidySentence(std::string& text) {
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] != 'i' || (i > 0 && text[i - 1] != ' ')) continue;
    if (i + 1 == text.size() || text[i + 1] == ' ' || text[i + 1] == '\'') text[i] = 'I';
  }
}

}  // namespace voice

#endif  // CROSSPOINT_VOICE_NOTES
