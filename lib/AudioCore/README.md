# AudioCore

Decoders, container and tag parsers, DSP and a music index for an audiobook and music player. Pure C++20 in
namespace `audio`: no Arduino, ESP-IDF or FreeRTOS includes, no exceptions, no RTTI, no iostream, no threads (only
32-bit `std::atomic`), no `long double`. It builds with `clang++` on the host too (for the simulator).

Include `<AudioCore.h>` (umbrella).

## Public API

| Header | Contents |
| --- | --- |
| `Alloc.h` | `setAllocator`, `allocate`, `release` (default malloc/free; the device points it at PSRAM), `allocTotals`, `HookArray`, `HeapObj` |
| `AudioFile.h` | `AudioFile` byte source interface |
| `TrackInfo.h` | `Format`, `formatFromPath`, `CoverType`, `Chapter`, `TrackInfo`, `readTrackInfo` |
| `Decoder.h` | `Decoder`, `makeDecoder`, `destroyDecoder`, `formatSupported`, `decoderName` |
| `Dsp.h` | `TimeStretch`, `Resampler`, `RingBuffer`, `Pipeline`, `chooseOutputRate` |
| `Text.h` | `naturalLess`, `naturalCompare`, `sortKey`, `Utf8Out` |
| `M3u.h` | `parseM3u` |
| `MusicIndex.h` | `ByteSink`, `IndexWriter`, `IndexReader` and the record structs |

Every large buffer (decoder state, Sonic buffers, dr_flac state, index tables) goes through
`allocate()`/`release()`; nothing big lives in globals or statics, so decoders can be created and destroyed freely.
`Decoder` objects themselves are allocated through the hook too (`makeDecoder` returns `nullptr` on failure).

Notes on behaviour:

* `RingBuffer` is default-constructible; `init(mem, capacity)` later. The full capacity is usable (free-running
  indexes modulo `2 * capacity`), lock-free with 32-bit atomics, one producer and one consumer.
* `Pipeline::pull()` returns 0 only when the source ended and everything is drained. `setSpeed` may be called at
  any time; once Sonic has been engaged it stays in the chain until the next `seekMs()` (at speed 1.0 it copies).
* Format support: MP3 (Layer III only; free-format files are skipped), FLAC (any bit depth is shifted to 16
  bit; more than two channels are folded to stereo). MP4/M4A/M4B files are read for their tags and chapters only;
  there is no AAC decoder.
* MP3 seeking: Xing TOC, else VBRI TOC, else bitrate estimate, then resync on a chain of two valid frame headers.
  The decoder backs up two frames and discards their output so the bit reservoir has settled; `positionMs()` is the
  frame-quantised target (within one frame). The LAME encoder delay and padding are parsed (`Mp3Scan`) but not
  applied: durations include them (25-50 ms on a typical encode).
* MP4: tables (`stts`, `stsc`, `stsz`, `stco`/`co64`) are never loaded; a cursor reads them through 252-byte windows,
  so a 20 hour book costs the same RAM as a 3 minute track. Seeking by time walks `stts` and `stsc` linearly (a
  handful of entries in real audiobooks). Chapters come from Nero `chpl`, else from the QuickTime text track named by
  `tref/chap`.
* The music index file format is documented at the top of `MusicIndex.h`. A path passed to `IndexWriter::addTrack`
  must contain a `/` (it is stored as a shared directory string plus the file name).

## Resource use

Measured on the host (counting allocator, decode run on a 16 KB thread stack) and from `-fstack-usage` of the
Xtensa build (`-Os`):

| Component | Heap (hook memory) | Stack |
| --- | --- | --- |
| MP3 decoder (minimp3) | 34 KB (6 KB input buffer, 4.6 KB PCM, 16 KB scratch moved off the stack, 6.7 KB decoder) | `mp3dec_decode_frame` frame is 352 bytes (it was ~16 KB upstream); whole decode chain well under 1.5 KB |
| FLAC decoder (dr_flac) | 23 KB mono 22.05 kHz, 41 KB stereo 44.1 kHz (grows with the stream's block size: ~65 KB at 4608 samples stereo) | `drflac_open` needs ~5 KB (4.6 KB frame in `drflac_open_with_metadata_private`); decoding ~0.8 KB |
| Sonic (`TimeStretch`) | 37 KB (44.1 kHz stereo, speed 2.0), 45 KB (48 kHz stereo, speed 0.5) | frames up to 128 bytes |
| `Pipeline` itself | 12 KB at 44.1 to 48 kHz stereo (decode, stretch and output blocks), more at large upsampling ratios | `Resampler::process` 144 bytes |
| `readTrackInfo` | a few KB transient (MP4 tables, ID3 tag body for tag-level unsynchronisation, capped at 96 KB) | about 2 KB deepest chain (ID3 `parseFrames` frame 864 bytes plus `handleApic`); run it on a task with at least 8 KB |
| `IndexWriter` | about 190 bytes per track: 0.93 MB for 5,000 tracks, 3.6 MB at the 20,000 cap (paged arrays, no growth copies) | `finish()` frame about 1.2 KB |
| `IndexReader` | none | about 0.8 KB (`findTrackByPath`) |

Decode task: 8 KB of stack covers every decoder in steady state. The one-time `open()` of a FLAC file needs about
5 KB; use 8 KB or more for the task that opens decoders.

Flash (Xtensa `-Os`, code plus read-only tables): dr_flac 55 KB, minimp3 17 KB, Sonic 5 KB and our code 39 KB.

## Vendored components

Each component's licence text sits next to its code. Local changes are marked `CrossInk:` in the source.

### minimp3

* Upstream: https://github.com/lieff/minimp3
* Version: commit `142823796ab8efa55e1bf11406028f3be77ecceb` (2026-11-18), file `minimp3.h` only
* Licence: CC0 1.0 Universal (`src/vendor/minimp3/LICENSE`)
* Build: `MINIMP3_ONLY_MP3`, `MINIMP3_NO_SIMD`, 16-bit output (`Mp3Decoder.cpp`, `library.json`)
* Local changes: `mp3dec_t` gets a `scratch_mem` pointer and `mp3dec_scratch_size()` is added; `mp3dec_decode_frame`
  uses that heap block instead of a local `mp3dec_scratch_t` (~16 KB on the stack upstream). The decoder object
  allocates it and stores it after `mp3dec_init()`; the internal `memset` of the decoder state keeps the pointer.

### dr_flac

* Upstream: https://github.com/mackron/dr_libs, file `dr_flac.h`, commit `7f032b984ae5dd3ab8a58721375aca9200f91965`
  (2026-11-19), header version string "v0.13.5 - TBD"
* Licence: public domain (Unlicense) or MIT-0, at your choice (`src/vendor/dr_flac/LICENSE`; also at the end of
  `dr_flac.h`)
* Build: `DR_FLAC_NO_STDIO`, `DR_FLAC_NO_OGG`, `DR_FLAC_NO_SIMD`, `DR_FLAC_NO_WCHAR` (`FlacDecoder.cpp`); CRC checks
  stay on because binary-search seeking needs them. Memory goes through `drflac_allocation_callbacks` on the audio
  allocator.
* Local changes: none (configured by macros and callbacks only).

### Sonic

* Upstream: https://github.com/waywardgeek/sonic, files `sonic.c` and `sonic.h`, commit
  `b93885dcb70aae50c6f76b0fe4e0868f029a077e` (2026-03-14)
* Licence: Apache License 2.0 (`src/vendor/sonic/LICENSE`)
* Local changes: the `calloc`/`realloc`/`free` wrappers in `sonic.c` call `audioCoreAlloc`/`audioCoreFree`
  (`Alloc.cpp`) so Sonic's buffers live in the hook memory. The int16 API is used.
