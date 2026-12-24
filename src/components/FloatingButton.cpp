#include "FloatingButton.h"

#include <BoardConfig.h>
#include <GfxRenderer.h>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/RenderLock.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/icons/kaftIcons.h"

namespace {
// Material 3's floating action button, in design px. An outline of paper stands in for its shadow.
constexpr int SIZE = 56;
constexpr int RADIUS = 16;
constexpr int EDGE = 16;
constexpr int ICON = 24;
constexpr int STOP = 16;
constexpr int OUTLINE = 3;
}  // namespace

void FloatingButton::draw(const GfxRenderer& renderer, const Rect& area, const MaskArt* icon) {
  clear();
  if (!GUI.hasLibraryHeader() || !BoardConfig::hasTouch()) return;
  const auto d = [&renderer](const int px) { return designToLogical(renderer, px); };
  const int size = d(SIZE);
  const Rect box(area.x + area.width - d(EDGE) - size, area.y + area.height - d(EDGE) - size, size, size);
  const int outline = d(OUTLINE);
  renderer.fillRoundedRect(box.x - outline, box.y - outline, size + 2 * outline, size + 2 * outline,
                           d(RADIUS) + outline, Color::White);
  renderer.fillRoundedRect(box.x, box.y, size, size, d(RADIUS), Color::Black);
  const int side = d(ICON);
  if (!icon) {
    const int square = d(STOP);
    const int inset = (size - square) / 2;
    renderer.fillRoundedRect(box.x + inset, box.y + inset, square, square, d(2), Color::White);
  } else {
    drawMaskArt(renderer, *icon, KAFT_ICON_SRC, box.x + (size - side) / 2, box.y + (size - side) / 2, side, false);
  }
  inputfeedback::target(renderer, box);
  hit_ = box;
}

bool FloatingButton::tapped(const GfxRenderer& renderer, const MappedInputManager& input) const {
  int x = 0;
  int y = 0;
  if (!input.wasScreenTapped(x, y)) return false;
  Rect hit;
  {
    RenderLock lock;
    hit = hit_;
  }
  if (hit.width <= 0 || x < hit.x || x >= hit.x + hit.width || y < hit.y || y >= hit.y + hit.height) return false;
  inputfeedback::show(renderer, hit);
  haptic_feedback::touchAction();
  return true;
}
