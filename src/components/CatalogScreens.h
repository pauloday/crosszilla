#pragma once
#include <initializer_list>

#include "UiAppHost.h"

class GfxRenderer;

// Shared FreeInkUI screen builders for the network catalog activities (the
// OPDS book browser and the SD-plugin catalogs). Both are UiAppHost state
// machines whose states share the same themed chrome: a header band, centered status/message blocks, a
// download-progress screen, and centered status messages.

freeink::ui::Insets catalogContentMargin();

// Draw the header (status band, title, rule and back button). A real
// searchAction adds a search button to it.
void catalogScreenHeader(UiAppHost::UiScreen& screen, const GfxRenderer& renderer, const char* title,
                         freeink::ui::ActionId searchAction = freeink::ui::NO_ACTION);

// One line of a centered message block; bold marks a heading line.
struct CatalogLine {
  const char* text;
  bool bold = false;
};

// Vertically centered stack of short lines in the remaining content band
// (error screens, completion notices, sign-in hints).
void catalogCenteredBlock(UiAppHost::UiScreen& screen, std::initializer_list<CatalogLine> lines);

