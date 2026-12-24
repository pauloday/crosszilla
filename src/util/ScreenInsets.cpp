#include "ScreenInsets.h"

#include <BoardConfig.h>

#include <algorithm>
#include <cstdio>

#include "CrossPointSettings.h"

namespace screeninsets {
namespace {
uint32_t g_revision = 0;

void write(const Insets& in) {
  BoardConfig::ViewableInsets& vi = BoardConfig::ACTIVE.viewableInsets;
  vi.top = in.top;
  vi.right = in.right;
  vi.bottom = in.bottom;
  vi.left = in.left;
}

// First called at boot, before any override, so it sees the board profile.
const Insets& profileInsets() {
#ifdef CROSSPOINT_SIM_ZERO_INSETS
  // Desktop window: no case covers the glass, so match the Figma mocks 1:1.
  static const Insets profile = {0, 0, 0, 0};
  static const bool applied = (write(profile), true);
  (void)applied;
#else
  static const Insets profile = {BoardConfig::ACTIVE.viewableInsets.top, BoardConfig::ACTIVE.viewableInsets.right,
                                 BoardConfig::ACTIVE.viewableInsets.bottom, BoardConfig::ACTIVE.viewableInsets.left};
#endif
  return profile;
}

uint8_t clampInset(const uint8_t v) { return std::min<uint8_t>(v, CrossPointSettings::MAX_SCREEN_INSET); }

bool same(const Insets& a, const Insets& b) {
  return a.top == b.top && a.right == b.right && a.bottom == b.bottom && a.left == b.left;
}
}  // namespace

Insets current() {
  const BoardConfig::ViewableInsets& vi = BoardConfig::ACTIVE.viewableInsets;
  return {vi.top, vi.right, vi.bottom, vi.left};
}

void applyFromSettings() {
  profileInsets();
  if (!SETTINGS.screenInsetsCustom) return;
  write({clampInset(SETTINGS.screenInsetTop), clampInset(SETTINGS.screenInsetRight),
         clampInset(SETTINGS.screenInsetBottom), clampInset(SETTINGS.screenInsetLeft)});
  ++g_revision;
}

void set(Insets insets) {
  insets = {clampInset(insets.top), clampInset(insets.right), clampInset(insets.bottom), clampInset(insets.left)};
  if (same(insets, current())) return;
  write(insets);
  ++g_revision;
}

void save() {
  const Insets now = current();
  const bool custom = !same(now, profileInsets());
  SETTINGS.screenInsetsCustom = custom ? 1 : 0;
  SETTINGS.screenInsetTop = now.top;
  SETTINGS.screenInsetRight = now.right;
  SETTINGS.screenInsetBottom = now.bottom;
  SETTINGS.screenInsetLeft = now.left;
  SETTINGS.saveToFile();
}

void formatDesignPx(const uint8_t panelPx, char* out, const size_t size) {
  if (panelPx % 2) {
    snprintf(out, size, "%u.5", panelPx / 2);
  } else {
    snprintf(out, size, "%u", panelPx / 2);
  }
}

uint32_t revision() { return g_revision; }

}  // namespace screeninsets
