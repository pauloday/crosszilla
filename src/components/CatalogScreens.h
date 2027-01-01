#pragma once

#include "UiAppHost.h"

class GfxRenderer;
struct MaskArt;

// The header shared by the network catalog activities (the OPDS book browser).

freeink::ui::Insets catalogContentMargin();

// Draw the header (status band, title, rule and back button), with `icon` at its right. A real
// `action` gives that a tap.
void catalogScreenHeader(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const char* title,
                         const MaskArt* icon = nullptr, freeink::ui::ActionId action = freeink::ui::NO_ACTION);
