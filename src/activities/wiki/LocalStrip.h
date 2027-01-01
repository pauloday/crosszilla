#pragma once

#include <cstdint>

#include "components/theme/Theme.h"

class GfxRenderer;

// The bar at the bottom of the local internet: an icon for each part of it, the one that is open with a ring around it.
namespace localstrip {

enum class Button : uint8_t { Communication, Reference, Calculator, Sources, Connections };
constexpr int BUTTONS = 5;
constexpr Button NONE = static_cast<Button>(BUTTONS);

int height(const GfxRenderer& r);
// Of the page line above it, which has no numbers.
int pagerHeight(const GfxRenderer& r);
void draw(const GfxRenderer& r, const Rect& strip, Button open);
Button at(const Rect& strip, int x);

}  // namespace localstrip

// A check box, as large as an icon.
constexpr int CHECK_BOX = 24;  // design px
void drawCheckBox(const GfxRenderer& r, int x, int y, bool on);
