#pragma once
#include <cstdio>

#define esp_rom_printf(...) fprintf(stderr, __VA_ARGS__)
