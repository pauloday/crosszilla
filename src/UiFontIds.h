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

// The clock screen. The digits of its keys (30 px), drawn with Regular; the lengths of the timers and the stopwatch
// (28 px) and the time (58 px), with the Bold style at wght 700.
#define UI_DIGIT_FONT_ID (1263682140)
#define UI_LENGTH_FONT_ID (1263682141)
#define UI_TIME_FONT_ID (1263682142)

// The title of a section in the settings list (23 px): Allo with its Bold style at wght 700.
#define UI_SECTION_FONT_ID (1263682143)

// What plays, on the audio screen (21 px): Allo with its Bold style at wght 600.
#define UI_TRACK_FONT_ID (1263682144)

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
