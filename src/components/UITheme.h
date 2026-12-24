#pragma once

#include <EpdFontFamily.h>

#include <string>

#include "CrossPointSettings.h"
#include "components/theme/Theme.h"

class UITheme {
 public:
  enum class TextVerticalAlignment { TOP, CENTER, BOTTOM };

  static const ThemeMetrics& getMetrics() { return themeMetrics::values; }
  static const Theme& getTheme() { return theme; }
  // `height` raised to the theme's minimum height for tappable controls.
  static int touchHeight(const int height) {
    return height > getMetrics().minTouchHeight ? height : getMetrics().minTouchHeight;
  }
  // The drawable content area: full screen minus the board's viewable insets
  // (BoardConfig::ACTIVE.viewableInsets, oriented to the current rotation). The
  // single place activities get their content bounds from, so every screen
  // clears the bezel identically.
  static Rect getContentArea(const GfxRenderer& renderer);
  // A panel docked to the bottom glass edge (keyboard, reader status bar): full
  // screen width, flush with the edge. Designs draw these to the glass, so
  // never place them from the viewable insets.
  static Rect getBottomDock(const GfxRenderer& renderer, int height);
  // The full-width header rect for GUI.drawHeader(), which applies the board's
  // viewable insets itself.
  static Rect getHeaderRect(const GfxRenderer& renderer);
  static void drawCenteredText(const GfxRenderer& renderer, Rect screen, int fontId, int y, const char* text,
                               bool black = true, EpdFontFamily::Style style = EpdFontFamily::REGULAR);
  // Wraps only overflowing text, then aligns the complete line block within bounds.
  static void drawCenteredWrappedText(const GfxRenderer& renderer, Rect bounds, int fontId, const char* text,
                                      int maxLines, bool black = true,
                                      EpdFontFamily::Style style = EpdFontFamily::REGULAR,
                                      TextVerticalAlignment verticalAlignment = TextVerticalAlignment::CENTER);
  // Thumbs are generated at physical pixels: a logical cover height times the
  // board's UI scale. getCoverThumbPath() names the file by that size too.
  static int coverThumbPixels(int coverHeight);
  static std::string getCoverThumbPath(std::string coverBmpPath, int coverHeight);
  static int getStatusBarHeight();
  static int getProgressBarHeight();

 private:
  static const Theme theme;
};

// Helper macro to access the theme
#define GUI UITheme::getTheme()
