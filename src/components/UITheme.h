#pragma once

#include <EpdFontFamily.h>

#include <functional>
#include <memory>

#include "CrossPointSettings.h"
#include "components/themes/BaseTheme.h"

class UITheme {
  // Static instance
  static UITheme instance;

 public:
  enum class TextVerticalAlignment { TOP, CENTER, BOTTOM };

  static UITheme& getInstance() { return instance; }

  const ThemeMetrics& getMetrics() const;
  // `height` raised to the theme's minimum height for tappable controls.
  static int touchHeight(const int height) {
    return height > getInstance().getMetrics().minTouchHeight ? height : getInstance().getMetrics().minTouchHeight;
  }
  const BaseTheme& getTheme() const { return currentTheme ? *currentTheme : fallbackTheme; }
  // The drawable content area: full screen minus the board's viewable insets
  // (bezel / rounded-corner clearance from BoardConfig::ACTIVE.viewableInsets,
  // oriented to the current rotation). THE single place activities should get
  // their content bounds from so every screen clears the bezel identically.
  // Zero-inset on rectangular panels, so no visible change there.
  static Rect getContentArea(const GfxRenderer& renderer);
  // A panel docked to the bottom glass edge (keyboard, tab bar, reader status
  // bar): full screen width, flush with the edge. Designs draw these to the
  // glass, so never place them from the viewable insets or button-hint metrics.
  static Rect getBottomDock(const GfxRenderer& renderer, int height);
  Rect getScreenSafeArea(const GfxRenderer& renderer, bool hasFrontButtonHints = false,
                         bool hasSideButtonHints = false);
  // Header rect for GUI.drawHeader() on a screen laid out in getScreenSafeArea():
  // clear of the button hints but NOT inset for the bezel, since the header band
  // applies the board's viewable insets itself.
  Rect getHeaderRect(const GfxRenderer& renderer, bool hasFrontButtonHints = false, bool hasSideButtonHints = false);
  static void drawCenteredText(const GfxRenderer& renderer, Rect screen, int fontId, int y, const char* text,
                               bool black = true, EpdFontFamily::Style style = EpdFontFamily::REGULAR);
  // Wraps only overflowing text, then aligns the complete line block within bounds.
  static void drawCenteredWrappedText(const GfxRenderer& renderer, Rect bounds, int fontId, const char* text,
                                      int maxLines, bool black = true,
                                      EpdFontFamily::Style style = EpdFontFamily::REGULAR,
                                      TextVerticalAlignment verticalAlignment = TextVerticalAlignment::CENTER);
  // Picks Kaft (boards with PSRAM) or the base theme. setup() calls it once at boot.
  void reload();
  // True when Kaft is the active theme (false on boards that fall back to the base theme).
  bool isKaft() const { return currentTheme != nullptr; }
  // Thumbs are generated at physical pixels: a logical cover height times the
  // board's UI scale. getCoverThumbPath() names the file by that size too.
  static int coverThumbPixels(int coverHeight);
  static std::string getCoverThumbPath(std::string coverBmpPath, int coverHeight);
  static UIIcon getFileIcon(const std::string& filename);
  static int getStatusBarHeight();
  static int getProgressBarHeight();
  static int getReaderStatusBarHeight();
  // The board's statusBarOffsetY for the current orientation. The drop is tuned
  // for the panel's bottom edge; an edge with a smaller inset gets less, so the
  // status line keeps the same distance from the screen edge.
  static int getStatusBarOffsetY(const GfxRenderer& renderer);

 private:
  BaseTheme fallbackTheme;
  const ThemeMetrics* currentMetrics = &BaseMetrics::values;
  std::unique_ptr<BaseTheme> currentTheme;
  mutable ThemeMetrics adjustedMetrics;
  mutable bool metricsValid = false;
  mutable bool metricsForHiddenHints = false;
};

// Helper macro to access current theme
#define GUI UITheme::getInstance().getTheme()
