#pragma once

#include <Epub/Page.h>

#include <memory>
#include <string>
#include <vector>

#include "fontIds.h"

class GfxRenderer;

// Dictionary definitions and book descriptions are UI text: the Allo UI body
// face, not the reader font.
constexpr int DICT_TEXT_FONT_ID = UI_10_FONT_ID;

// Lays out a StarDict HTML definition through the EPUB chapter parser,
// yielding the same styled, paginated Pages the reader renders. Returns false
// when the fragment cannot be normalized into parseable XHTML (or on OOM) —
// the caller falls back to the plain-text viewer path.
bool buildDictionaryHtmlPages(GfxRenderer& renderer, const std::string& definition, uint16_t viewportWidth,
                              uint16_t viewportHeight, std::vector<std::unique_ptr<Page>>& pagesOut);
