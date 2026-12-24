#include "RadioNote.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <string>

#include "UiFontIds.h"
#include "components/KaftShade.h"
#include "components/MaskIcon.h"  // designToLogical
#include "components/themes/BaseTheme.h"

namespace {
// Design px, as the line under a message screen's title: 14 px text on 18 px lines in a 310 px column.
constexpr int SIDE_PAD = 16;
constexpr int LINE = 18;
constexpr int GAP = 12;  // above and below the text
constexpr int MAX_LINES = 3;

int textWidth(const GfxRenderer& renderer) {
  return renderer.getScreenWidth() - 2 * designToLogical(renderer, SIDE_PAD);
}
int lineHeight(const GfxRenderer& renderer) {
  return std::max(designToLogical(renderer, LINE), renderer.getLineHeight(UI_SMALL_FONT_ID));
}
}  // namespace

int radioNoteHeight(const GfxRenderer& renderer, const char* text) {
  const auto lines = renderer.wrappedText(UI_SMALL_FONT_ID, text, textWidth(renderer), MAX_LINES);
  return static_cast<int>(lines.size()) * lineHeight(renderer) + 2 * designToLogical(renderer, GAP);
}

void drawRadioNote(GfxRenderer& renderer, const Rect& area, const char* text) {
  const int lineH = lineHeight(renderer);
  const int fontH = renderer.getLineHeight(UI_SMALL_FONT_ID);
  int y = area.y + designToLogical(renderer, GAP);
  for (const auto& line : renderer.wrappedText(UI_SMALL_FONT_ID, text, textWidth(renderer), MAX_LINES)) {
    const int w = renderer.getTextWidth(UI_SMALL_FONT_ID, line.c_str());
    const int x = area.x + (area.width - w) / 2;
    const int ty = y + (lineH - fontH) / 2;
    renderer.drawText(UI_SMALL_FONT_ID, x, ty, line.c_str());
#if CROSSPOINT_GRAY_UI
    renderer.tintGray(x, ty, w, fontH, KaftShade::SECONDARY);
#endif
    y += lineH;
  }
}
