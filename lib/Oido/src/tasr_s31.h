#pragma once
// Not in Oído: turns the ESP32-S31 PIE kernels on if they agree with the portable ones. Call it on core 1 (the one with the
// PIE unit), and run the engine there afterwards. Returns whether they are on; always 0 on other targets.
#define TASR_S31_CHECK_BYTES (512 * 16 + 32 + 3 * 528 + 16 + 1024)
#ifdef __cplusplus
extern "C" {
#endif
int tasr_s31_begin(void *buf);
#ifdef __cplusplus
}
#endif
