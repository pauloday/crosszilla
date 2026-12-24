#pragma once

#include <cstdint>

class GfxRenderer;

// The bottom tab bar on touch boards (Kaft theme: Home, Library, Files,
// Transfer, Settings). The theme decides whether there is a bar and how tall
// it is (BaseTheme::navBarHeight). Activities that sit on a tab report it
// through Activity::navTab(); the screen draws the bar (UiListActivity::render,
// the old Home screen) and ActivityManager::loop hit-tests taps on it, so
// there is no per-screen touch routing. Physical buttons are not affected.
namespace NavTabBar {
enum class Tab : uint8_t { Home, Library, Files, Transfer, Settings, None };

// True when the current theme shows the bar.
bool enabled(const GfxRenderer& renderer);
// Logical pixels the bar takes at the bottom of the screen (0 when disabled).
// Screens add this to the bottom margin of their content.
int height(const GfxRenderer& renderer);
// Called before every render: the bar counts as shown only if the render draws it.
void beginFrame();
void draw(const GfxRenderer& renderer, Tab selected);
// The tab drawn in the last rendered frame, or Tab::None (popups, menus and
// modal states draw no bar, so taps there must not switch tabs).
Tab drawn();
// The tab under a logical screen point, or Tab::None.
Tab hit(const GfxRenderer& renderer, int x, int y);
// Switch to the screen of a tab (replaces the whole activity stack).
void open(Tab tab);

}  // namespace NavTabBar
