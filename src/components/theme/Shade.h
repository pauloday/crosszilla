#pragma once

#include <HalDisplay.h>

// The design's gray tokens as panel levels (0 paper .. 15 ink), named after Figma's UI colour tokens. On a screen with
// three shades 3 to 9 are its one gray, less is paper and more is ink.
namespace Shade {
constexpr int PAPER = 0;         // surface/default
constexpr int PLACEHOLDER = 1;   // surface/placeholder, #d0cec9
constexpr int DIVIDER = 3;       // border/subtle, #b8b6b2
constexpr int TRACK = 4;         // fill/track, #c4c2be
constexpr int TERTIARY = 6;      // text/tertiary, icon/tertiary, #92908d
constexpr int INTERACTION_BORDER = 8;
constexpr int INTERACTION_PRESS = 5;  // a quick frame can draw only this, INK - this and STRONG (EpdiyDriver.cpp)
constexpr int SECONDARY = 10;    // text/secondary, icon/secondary, #5c5b59
constexpr int STRONG = 13;       // fill/strong: level 10 reads too light on the glass. The darkest that is as fast as the press gray
constexpr int INK = 15;          // text/primary
}  // namespace Shade
