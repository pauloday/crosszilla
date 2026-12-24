#pragma once

#include <BoardConfig.h>

#if FREEINK_DEVICE_METALIO_EINK4_PLUS
// Moves the HTTPS library's memory to PSRAM. Call once, before any HTTPS connection.
void useS31PsramForTls();
#endif
