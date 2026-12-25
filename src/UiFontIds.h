#pragma once

// UI font ids of the faces derived at run time (the others are in fontIds.h).

// Figma caption (13 px, Medium): Allo with its Bold style at wght 600.
#define UI_CAPTION_FONT_ID (1263682132)

// Text fields and number pads (20 px, Medium): Allo with its Bold style at wght
// 500.
#define UI_KEY_FONT_ID (1263682133)

// Figma label/status (14 px): Allo with Regular at wght 400 and its Bold style
// at wght 500 (Medium).
#define UI_SMALL_FONT_ID (1263682134)

// Figma label/medium (15 px, Medium): Allo with its Bold style at wght 500.
#define UI_VALUE_FONT_ID (1263682135)

// Figma heading (16 px, SemiBold): Allo with its Bold style at wght 600; the
// value in a reader menu sheet header.
#define UI_HEADING_FONT_ID (1263682136)

// Reader menu tile label (14 px): Allo with its Bold style at wght 700, the
// weight of a list row's label (UI 10 Bold).
#define UI_TILE_FONT_ID (1263682137)

// Letters on the keyboard (27 px), drawn with Regular at wght 400.
#define UI_KEYBOARD_FONT_ID (1263682138)

// The result of the calculator (42 px): Allo with its Bold style at wght 700.
#define UI_RESULT_FONT_ID (1263682139)

static_assert(UI_SMALL_FONT_ID != UI_CAPTION_FONT_ID && UI_SMALL_FONT_ID != UI_KEY_FONT_ID,
              "UI font id collision");
static_assert(UI_VALUE_FONT_ID != UI_CAPTION_FONT_ID && UI_VALUE_FONT_ID != UI_KEY_FONT_ID &&
                  UI_VALUE_FONT_ID != UI_SMALL_FONT_ID,
              "UI font id collision");
static_assert(UI_HEADING_FONT_ID != UI_CAPTION_FONT_ID && UI_HEADING_FONT_ID != UI_KEY_FONT_ID &&
                  UI_HEADING_FONT_ID != UI_SMALL_FONT_ID && UI_HEADING_FONT_ID != UI_VALUE_FONT_ID,
              "UI font id collision");
static_assert(UI_TILE_FONT_ID != UI_CAPTION_FONT_ID && UI_TILE_FONT_ID != UI_KEY_FONT_ID &&
                  UI_TILE_FONT_ID != UI_SMALL_FONT_ID && UI_TILE_FONT_ID != UI_VALUE_FONT_ID &&
                  UI_TILE_FONT_ID != UI_HEADING_FONT_ID,
              "UI font id collision");
static_assert(UI_KEYBOARD_FONT_ID != UI_CAPTION_FONT_ID && UI_KEYBOARD_FONT_ID != UI_KEY_FONT_ID &&
                  UI_KEYBOARD_FONT_ID != UI_SMALL_FONT_ID && UI_KEYBOARD_FONT_ID != UI_VALUE_FONT_ID &&
                  UI_KEYBOARD_FONT_ID != UI_HEADING_FONT_ID && UI_KEYBOARD_FONT_ID != UI_TILE_FONT_ID,
              "UI font id collision");
static_assert(UI_RESULT_FONT_ID != UI_CAPTION_FONT_ID && UI_RESULT_FONT_ID != UI_KEY_FONT_ID &&
                  UI_RESULT_FONT_ID != UI_SMALL_FONT_ID && UI_RESULT_FONT_ID != UI_VALUE_FONT_ID &&
                  UI_RESULT_FONT_ID != UI_HEADING_FONT_ID && UI_RESULT_FONT_ID != UI_TILE_FONT_ID &&
                  UI_RESULT_FONT_ID != UI_KEYBOARD_FONT_ID,
              "UI font id collision");
static_assert(UI_SMALL_FONT_ID != 0, "Font ID collision with sentinel");
