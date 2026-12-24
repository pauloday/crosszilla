#pragma once

// Whether this build routes the indexing path's memory to PSRAM first (5i): lib/Memory/PsramAlloc.h,
// src/PsramNew.cpp and lib/XmlParserUtils/XmlParserCreate.h all read CROSSFADE_PSRAM_INDEXING from here. It is on for
// the device (ESP_PLATFORM, with BOARD_HAS_PSRAM from its env), and off for the simulator. Both facts come from the
// compiler's command line -- ESP_PLATFORM from the framework, BOARD_HAS_PSRAM from the env or its board -- so every
// file of a build gets the same answer, whatever it included first.
//
// Do not decide it from a macro a header can set: files that include it at different points would disagree. And do
// not set it anywhere else: a file that does stops below.
#if defined(CROSSFADE_PSRAM_INDEXING)
#error "CROSSFADE_PSRAM_INDEXING is decided in lib/Memory/PsramSwitch.h only"
#endif

#if defined(ESP_PLATFORM) && defined(BOARD_HAS_PSRAM)
#define CROSSFADE_PSRAM_INDEXING 1
#else
#define CROSSFADE_PSRAM_INDEXING 0
#endif
