// ESP32-S31 HTTPS memory (Metalio Plus). With Wi-Fi on, little internal RAM is left that the radio
// can send from, and one secure session in it starved the Wi-Fi driver: handshakes timed out.
// wolfSSL has one allocator for the whole program, so its other users move too.
// When PSRAM is full, requests go to the default heap.
#include "S31TlsMemory.h"

#if FREEINK_DEVICE_METALIO_EINK4_PLUS

#include <esp_heap_caps.h>
#include <wolfssl/ssl.h>
#include <wolfssl/wolfcrypt/memory.h>

#include <cstdlib>

namespace {
constexpr uint32_t kPsram = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;

void* tlsMalloc(const size_t size) { return heap_caps_malloc_prefer(size, 2, kPsram, MALLOC_CAP_DEFAULT); }

void* tlsRealloc(void* ptr, const size_t size) {
  return heap_caps_realloc_prefer(ptr, size, 2, kPsram, MALLOC_CAP_DEFAULT);
}
}  // namespace

void useS31PsramForTls() { wolfSSL_SetAllocators(tlsMalloc, free, tlsRealloc); }

#endif
