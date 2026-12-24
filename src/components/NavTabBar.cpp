#include "NavTabBar.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <atomic>

#include "activities/ActivityManager.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "icons/tabIcons.h"

namespace {
constexpr int TAB_COUNT = 5;

// Sizes are in design pixels (designToLogical); the items share the visible
// width between the side paddings, so the bar fills any screen.
struct Layout {
  int barY, barH, itemY, itemH, icon, radius, left, right;
  // Item i spans [edge(i), edge(i + 1)): the leftover pixels spread out
  // instead of collecting after the last item.
  int edge(const int i) const { return left + (right - left) * i / TAB_COUNT; }
};

Layout layoutFor(const GfxRenderer& renderer) {
  const Rect area = UITheme::getContentArea(renderer);
  const int padding = designToLogical(renderer, 16);
  Layout l{};
  l.barH = GUI.navBarHeight(renderer);
  l.barY = renderer.getScreenHeight() - l.barH;
  l.itemH = designToLogical(renderer, 40);
  l.itemY = l.barY + (l.barH - l.itemH) / 2;
  l.icon = designToLogical(renderer, 24);
  l.radius = designToLogical(renderer, 8);
  l.left = area.x + padding;
  l.right = area.x + area.width - padding;
  return l;
}

const uint8_t* iconFor(const int index) {
  switch (index) {
    case 0:
      return kTabIconHome;
    case 1:
      return kTabIconLibrary;
    case 2:
      return kTabIconFolder;
    case 3:
      return kTabIconTransfer;
    default:
      return kTabIconSettings;
  }
}
}  // namespace

namespace NavTabBar {

static std::atomic<Tab> drawnTab{Tab::None};

bool enabled(const GfxRenderer& renderer) { return height(renderer) > 0; }

int height(const GfxRenderer& renderer) { return GUI.navBarHeight(renderer); }

void beginFrame() { drawnTab.store(Tab::None, std::memory_order_relaxed); }

Tab drawn() { return drawnTab.load(std::memory_order_relaxed); }

void draw(const GfxRenderer& renderer, const Tab selected) {
  if (selected == Tab::None || !enabled(renderer)) return;
  drawnTab.store(selected, std::memory_order_relaxed);
  const Layout l = layoutFor(renderer);
  renderer.fillRect(0, l.barY, renderer.getScreenWidth(), l.barH, false);
  for (int i = 0; i < TAB_COUNT; ++i) {
    const int x = l.edge(i);
    const int itemW = l.edge(i + 1) - x;
    const bool on = static_cast<int>(selected) == i;
    if (on) renderer.fillRoundedRect(x, l.itemY, itemW, l.itemH, l.radius, Color::Black);
    drawMaskIcon(renderer, iconFor(i), TAB_ICON_SRC, TAB_ICON_SRC, false, x + (itemW - l.icon) / 2,
                 l.itemY + (l.itemH - l.icon) / 2, l.icon, l.icon, !on);
  }
}

Tab hit(const GfxRenderer& renderer, const int x, const int y) {
  if (!enabled(renderer)) return Tab::None;
  const Layout l = layoutFor(renderer);
  // The whole strip is the target, not just the item boxes.
  if (y < l.barY || x < 0 || x >= renderer.getScreenWidth()) return Tab::None;
  int index = 0;
  while (index < TAB_COUNT - 1 && x >= l.edge(index + 1)) ++index;
  return static_cast<Tab>(index);
}

void open(const Tab tab) {
  switch (tab) {
    case Tab::Home:
      activityManager.goHome();
      break;
    case Tab::Library:
      activityManager.goToLibrary();
      break;
    case Tab::Files:
      activityManager.goToFileBrowser();
      break;
    case Tab::Transfer:
      activityManager.goToFileTransfer();
      break;
    case Tab::Settings:
      activityManager.goToSettings();
      break;
    case Tab::None:
      break;
  }
}

}  // namespace NavTabBar
