#include "LocalStrip.h"

#include <GfxRenderer.h>

#include <algorithm>

#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/icons/uiIcons.h"

namespace localstrip {

namespace {
// Design px.
constexpr int HEIGHT = 46;
constexpr int ICON = 24;
constexpr int PAGER = 40;
}  // namespace

int height(const GfxRenderer& r) { return designToLogical(r, HEIGHT); }

int pagerHeight(const GfxRenderer& r) { return designToLogical(r, PAGER); }

void draw(const GfxRenderer& r, const Rect& strip, const Button open) {
  static constexpr const MaskArt* ICONS[BUTTONS] = {&icon_k_send, &icon_k_library, &icon_k_calculator,
                                                    &icon_k_list_checks, &icon_k_network};
  const int line = designToLogical(r, 1);
  const int size = designToLogical(r, ICON);
  r.fillRect(strip.x, strip.y, strip.width, strip.height, false);
  themeDottedHLine(r, strip.x, strip.y, strip.width, line);
  for (int i = 0; i < BUTTONS; ++i) {
    const int x = strip.x + strip.width * i / BUTTONS;
    const Rect cell(x, strip.y, strip.x + strip.width * (i + 1) / BUTTONS - x, strip.height);
    const Rect icon(cell.x + (cell.width - size) / 2, cell.y + line + (cell.height - line - size) / 2, size, size);
    drawMaskArt(r, *ICONS[i], UI_ICON_SRC, icon.x, icon.y, size, true);
    if (static_cast<int>(open) == i) themeRing(r, icon);
    inputfeedback::circle(r, icon);
    inputfeedback::target(r, cell);
  }
}

Button at(const Rect& strip, const int x) {
  return static_cast<Button>(std::clamp((x - strip.x) * BUTTONS / strip.width, 0, BUTTONS - 1));
}

}  // namespace localstrip

void drawCheckBox(const GfxRenderer& r, const int x, const int y, const bool on) {
  const auto D = [&r](const int px) { return designToLogical(r, px); };
  if (on) {
    drawMaskArt(r, icon_k_square_check, UI_ICON_SRC, x, y, D(CHECK_BOX), true);
    return;
  }
  const int inset = D(2);
  const int size = D(CHECK_BOX) - 2 * inset;
  const int line = D(2);
  r.fillRoundedRect(x + inset, y + inset, size, size, D(5), Color::Black);
  r.fillRoundedRect(x + inset + line, y + inset + line, size - 2 * line, size - 2 * line, D(3), Color::White);
}
