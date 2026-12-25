#pragma once

#include "UiAppHost.h"

class GfxRenderer;

// The header shared by the network catalog activities (the OPDS book browser).

freeink::ui::Insets catalogContentMargin();

// Draw the header (status band, title, rule and back button). A real
// searchAction adds a search button to it.
void catalogScreenHeader(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const char* title,
                         freeink::ui::ActionId searchAction = freeink::ui::NO_ACTION);
