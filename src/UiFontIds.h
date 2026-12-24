#pragma once

// UI font ids not made by lib/EpdFont/scripts/build-font-ids.sh (fontIds.h):
// faces derived at run time rather than built in.

// Figma caption (13 px, Medium): Allo with its Bold style at wght 600. Without
// a vector UI font it draws the built-in small UI family.
#define UI_CAPTION_FONT_ID (1263682132)

// Figma keyboard key label (20 px, Medium): Allo with its Bold style at wght
// 500. Without a vector UI font it draws the built-in UI 12 family.
#define UI_KEY_FONT_ID (1263682133)

// Figma label/status (14 px): Allo with Regular at wght 400 and its Bold style
// at wght 500 (Medium). Without a vector UI font it draws the built-in small UI
// family.
#define UI_SMALL_FONT_ID (1263682134)

// Figma label/medium (15 px, Medium): Allo with its Bold style at wght 500.
// Without a vector UI font it draws the built-in UI 10 family.
#define UI_VALUE_FONT_ID (1263682135)

// Figma heading (16 px, SemiBold): Allo with its Bold style at wght 600; the
// value in a reader menu sheet header. Without a vector UI font it draws the
// built-in UI 10 family.
#define UI_HEADING_FONT_ID (1263682136)

// Reader menu tile label (14 px): Allo with its Bold style at wght 700, the
// weight of a list row's label (UI 10 Bold). Without a vector UI font it draws
// the built-in small UI family.
#define UI_TILE_FONT_ID (1263682137)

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
static_assert(UI_SMALL_FONT_ID != 0, "Font ID collision with sentinel");
