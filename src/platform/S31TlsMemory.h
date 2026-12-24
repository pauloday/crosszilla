#pragma once

#include <BoardConfig.h>

// Moves the HTTPS library's memory to PSRAM. Call once, before any HTTPS connection.
void useS31PsramForTls();
