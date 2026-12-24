
#include <Arduino.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "AudioLock.h"
#include "AudioLog.h"

#ifndef SIMULATOR
#include <esp_heap_caps.h>
#endif

namespace audio::log {

namespace {

constexpr const char* kPath = "/audio-log.txt";
constexpr const char* kOldPath = "/audio-log.1.txt";
constexpr size_t kQueueBytes = 6144;

// c.9.2: the queue and the flush copy (12 KB) live in PSRAM on the Picco: tasks only, never an interrupt, and the SD
// card's block device copies through its own DMA buffer.
char* allocBuffer(const size_t n) {
#ifndef SIMULATOR
  void* p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return static_cast<char*>(p ? p : malloc(n));
#else
  return static_cast<char*>(malloc(n));
#endif
}
char* const g_queue = allocBuffer(kQueueBytes);
size_t g_used = 0;
uint32_t g_dropped = 0;
SpinLock g_lock;

// c.9.7: the route trace (trace()): kTraceLines lines of up to kTraceWidth bytes each, newest at g_traceNext - 1.
constexpr const char* kTracePath = "/audio-trace.txt";
constexpr const char* kTracePrevPath = "/audio-trace.prev.txt";
constexpr size_t kTraceWidth = 160;
char* const g_trace = allocBuffer(kTraceLines * kTraceWidth);
int g_traceNext = 0;
int g_traceCount = 0;
uint32_t g_traceSerial = 0;   // bumps on every trace line (g_lock)
uint32_t g_traceWritten = 0;  // the serial last written to the card (main task)
bool g_traceRotated = false;  // this start's first write moved the previous file aside (main task)

// "[AUDIO] <s.ms> <text>\n" into buf; returns its length without the terminator, or -1.
int format(char (&buf)[200], const char* fmt, va_list args) {
  const unsigned long ms = millis();
  int n = snprintf(buf, sizeof(buf), "[AUDIO] %lu.%03lu ", ms / 1000, ms % 1000);
  if (n < 0) return -1;
  const int m = vsnprintf(buf + n, sizeof(buf) - n - 1, fmt, args);
  if (m < 0) return -1;
  n = std::min<int>(n + m, static_cast<int>(sizeof(buf)) - 2);
  buf[n++] = '\n';
  buf[n] = '\0';
  return n;
}

void queue(const char* buf, const int n, const bool traced) {
  LOG_INF("AUDIO", "%.*s", n - 1, buf);
  SpinLock::Guard guard(g_lock);
  if (traced && g_trace) {
    char* slot = g_trace + static_cast<size_t>(g_traceNext) * kTraceWidth;
    const size_t len = std::min<size_t>(static_cast<size_t>(n), kTraceWidth - 1);
    memcpy(slot, buf, len);
    if (len == kTraceWidth - 1) slot[len - 1] = '\n';  // cut short: still one line
    slot[len] = '\0';
    g_traceNext = (g_traceNext + 1) % kTraceLines;
    if (g_traceCount < kTraceLines) g_traceCount++;
    g_traceSerial++;
  }
  if (!g_queue || g_used + n > kQueueBytes) {
    g_dropped++;
    return;
  }
  memcpy(g_queue + g_used, buf, n);
  g_used += n;
}

void flushTrace() {
  static char* const out = allocBuffer(kTraceLines * kTraceWidth + 1);
  if (!out || !g_trace) return;
  uint32_t serial;
  int first, count;
  {
    SpinLock::Guard guard(g_lock);
    serial = g_traceSerial;
    if (serial == g_traceWritten) return;
    count = g_traceCount;
    first = (g_traceNext - g_traceCount + kTraceLines) % kTraceLines;
  }
  // One line at a time under the lock (a PSRAM copy of a few KB with interrupts off would hold up the other core's
  // log::line callers); a line written meanwhile can land in the copy or wait for the next flush.
  size_t len = 0;
  for (int i = 0; i < count; i++) {
    char* dst = out + len;
    {
      SpinLock::Guard guard(g_lock);
      const char* slot = g_trace + static_cast<size_t>((first + i) % kTraceLines) * kTraceWidth;
      const size_t l = strnlen(slot, kTraceWidth - 1);
      memcpy(dst, slot, l);
      len += l;
    }
  }
  if (!g_traceRotated && Storage.exists(kTracePath)) {
    Storage.remove(kTracePrevPath);
    Storage.rename(kTracePath, kTracePrevPath);
  }
  HalFile f = Storage.open(kTracePath, O_WRONLY | O_CREAT | O_TRUNC);
  if (!f) return;  // no card: the previous start's file is moved aside on the first write that works
  g_traceRotated = true;
  f.write(out, len);
  f.close();
  g_traceWritten = serial;
}

}  // namespace

void line(const char* fmt, ...) {
  char buf[200];
  va_list args;
  va_start(args, fmt);
  const int n = format(buf, fmt, args);
  va_end(args);
  if (n > 0) queue(buf, n, false);
}

void trace(const char* fmt, ...) {
  char buf[200];
  va_list args;
  va_start(args, fmt);
  const int n = format(buf, fmt, args);
  va_end(args);
  if (n > 0) queue(buf, n, true);
}

void flush() {
  flushTrace();
  static char* const out = allocBuffer(kQueueBytes + 64);
  if (!out) return;
  size_t len = 0;
  uint32_t dropped = 0;
  {
    SpinLock::Guard guard(g_lock);
    if (g_used == 0 && g_dropped == 0) return;
    memcpy(out, g_queue, g_used);
    len = g_used;
    dropped = g_dropped;
    g_used = 0;
    g_dropped = 0;
  }
  if (dropped) len += snprintf(out + len, 64, "[AUDIO] (%lu lines dropped)\n", static_cast<unsigned long>(dropped));
  {
    HalFile probe = Storage.open(kPath, O_RDONLY);
    const uint64_t size = probe ? probe.fileSize64() : 0;
    if (probe) probe.close();
    if (size + len > kMaxBytes) {
      Storage.remove(kOldPath);
      Storage.rename(kPath, kOldPath);
    }
  }
  HalFile f = Storage.open(kPath, O_WRONLY | O_CREAT | O_APPEND);
  if (!f) return;
  f.write(out, len);
  f.close();
}

}  // namespace audio::log

