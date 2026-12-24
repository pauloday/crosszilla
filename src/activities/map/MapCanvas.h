#pragma once

#include <GfxRenderer.h>

#include "IMapCanvas.h"
#include "MapTextMask.h"
#include "components/themes/BaseTheme.h"

// Draws the map engine's output through GfxRenderer, in panel pixels: hold a
// GfxRenderer::PhysicalScope for as long as a MapCanvas is in use. Adapted from
// ExplorInk's GfxRendererCanvas.
class MapCanvas : public IMapCanvas {
 public:
  static constexpr int MAX_RESERVED = 6;

  // Two label masks, too big for the render task's stack; the activity owns them.
  struct Scratch {
    MapTextMask mask;
    MapTextMask grown;
  };

  // `area` is where the map may draw; everything outside it is clipped.
  MapCanvas(GfxRenderer& renderer, const Rect& area, Scratch& scratch)
      : renderer_(renderer), area_(area), scratch_(scratch) {}

  // Keeps labels out from under something drawn over the finished map.
  void reserve(const Rect& rect) {
    if (reservedCount_ < MAX_RESERVED) reserved_[reservedCount_++] = rect;
  }

  void drawLine(int x1, int y1, int x2, int y2, int lineWidth, MapInk ink) override;
  void fillRoundedRect(int x, int y, int width, int height, int cornerRadius, MapInk ink) override;
  void fillPolygon(const int* xPoints, const int* yPoints, int numPoints, MapInk ink) override;
  void fillSpan(int x1, int x2, int y, MapAreaTone tone) override;
  bool measureText(const char* utf8, int sizePx, bool bold, int& outWidth, int& outHeight) override;
  void drawText(int x, int y, const char* utf8, int sizePx, bool bold, MapInk ink) override;
  bool drawTextRotated(int centreX, int centreY, const char* utf8, int sizePx, bool bold, MapInk ink, int outline,
                       int rightX, int rightY, int downX, int downY) override;
  void drawableRect(int& outX, int& outY, int& outWidth, int& outHeight) const override;
  void inkCoverage(int x, int y, int width, int height, int stepPx, int& outInked, int& outSamples) const override;
  bool areaReserved(int x, int y, int width, int height) const override;

 private:
  int right() const { return area_.x + area_.width - 1; }
  int bottom() const { return area_.y + area_.height - 1; }
  bool inside(int x, int y) const { return x >= area_.x && y >= area_.y && x <= right() && y <= bottom(); }
  // The largest UI face whose line is at most `sizePx` high, or the smallest one.
  int fontForSize(int sizePx);

  GfxRenderer& renderer_;
  const Rect area_;
  Scratch& scratch_;
  Rect reserved_[MAX_RESERVED];
  int reservedCount_ = 0;
  int memoSizePx_ = 0;
  int memoFontId_ = 0;
};
