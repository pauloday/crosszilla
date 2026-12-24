#include "MapCanvas.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "MapStroke.h"
#include "UiFontIds.h"
#include "fontIds.h"

namespace {
constexpr int LABEL_FONTS[] = {UI_CAPTION_FONT_ID, UI_SMALL_FONT_ID, UI_VALUE_FONT_ID,
                               UI_HEADING_FONT_ID, UI_KEY_FONT_ID,   UI_12_FONT_ID};

EpdFontFamily::Style styleFor(const bool bold) { return bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR; }

// Liang-Barsky. False when the segment misses the box. Geometry reaches a few
// thousand pixels past the screen, so walking it pixel by pixel to clip is out.
bool clipLine(int& x1, int& y1, int& x2, int& y2, const int left, const int top, const int right, const int bottom) {
  const auto in = [&](const int x, const int y) { return x >= left && x <= right && y >= top && y <= bottom; };
  if (in(x1, y1) && in(x2, y2)) return true;
  const double dx = x2 - x1;
  const double dy = y2 - y1;
  double enter = 0.0;
  double leave = 1.0;
  const double p[4] = {-dx, dx, -dy, dy};
  const double q[4] = {static_cast<double>(x1) - left, static_cast<double>(right) - x1,
                       static_cast<double>(y1) - top, static_cast<double>(bottom) - y1};
  for (int i = 0; i < 4; ++i) {
    if (p[i] == 0.0) {
      if (q[i] < 0.0) return false;
      continue;
    }
    const double t = q[i] / p[i];
    if (p[i] < 0.0) {
      enter = std::max(enter, t);
    } else {
      leave = std::min(leave, t);
    }
    if (enter > leave) return false;
  }
  const int ox = x1;
  const int oy = y1;
  x1 = std::clamp(static_cast<int>(std::lround(ox + enter * dx)), left, right);
  y1 = std::clamp(static_cast<int>(std::lround(oy + enter * dy)), top, bottom);
  x2 = std::clamp(static_cast<int>(std::lround(ox + leave * dx)), left, right);
  y2 = std::clamp(static_cast<int>(std::lround(oy + leave * dy)), top, bottom);
  return true;
}
}  // namespace

void MapCanvas::drawLine(const int x1, const int y1, const int x2, const int y2, const int lineWidth,
                         const MapInk ink) {
  // GfxRenderer's own wide line only stacks downwards, which thins steep roads.
  const MapStroke::Stack stack = MapStroke::stackFor(x1, y1, x2, y2, lineWidth);
  for (int i = 0; i < stack.count; ++i) {
    const int offset = stack.first + i;
    const int ox = stack.alongY ? 0 : offset;
    const int oy = stack.alongY ? offset : 0;
    int ax = x1 + ox, ay = y1 + oy, bx = x2 + ox, by = y2 + oy;
    if (!clipLine(ax, ay, bx, by, area_.x, area_.y, right(), bottom())) continue;
    renderer_.drawLine(ax, ay, bx, by, ink == MapInk::Black);
  }
}

void MapCanvas::fillRoundedRect(const int x, const int y, const int width, const int height, const int cornerRadius,
                                const MapInk ink) {
  if (!inside(x, y) || !inside(x + width - 1, y + height - 1)) return;
  renderer_.fillRoundedRect(x, y, width, height, cornerRadius, ink == MapInk::Black ? Color::Black : Color::White);
}

void MapCanvas::fillPolygon(const int* xPoints, const int* yPoints, const int numPoints, const MapInk ink) {
  for (int i = 0; i < numPoints; ++i) {
    if (!inside(xPoints[i], yPoints[i])) return;
  }
  renderer_.fillPolygon(xPoints, yPoints, numPoints, ink == MapInk::Black);
}

void MapCanvas::fillSpan(int x1, int x2, const int y, const MapAreaTone tone) {
  if (tone == MapAreaTone::None || y < area_.y || y > bottom()) return;
  if (x2 < x1) std::swap(x1, x2);
  x1 = std::max(x1, area_.x);
  x2 = std::min(x2, right());
  if (x2 < x1) return;
  if (MapTone::hasNativeDither(tone)) {
    const Color color = tone == MapAreaTone::Solid  ? Color::Black
                        : tone == MapAreaTone::Dark ? Color::DarkGray
                                                    : Color::LightGray;
    renderer_.fillRectDither(x1, y, x2 - x1 + 1, 1, color);
    return;
  }
  const int period = MapTone::dotPeriod(tone);
  if (period > 0) {
    if (y % period != 0) return;
    for (int x = MapTone::firstInkedX(x1, y, tone); x <= x2; x += period) renderer_.drawPixel(x, y, true);
    return;
  }
  for (int x = x1; x <= x2; ++x) {
    if (MapTone::inkAt(x, y, tone)) renderer_.drawPixel(x, y, true);
  }
}

int MapCanvas::fontForSize(const int sizePx) {
  if (sizePx == memoSizePx_) return memoFontId_;
  const auto& fonts = renderer_.getFontMap();
  int best = 0;
  int bestHeight = 0;
  int smallest = 0;
  int smallestHeight = 0;
  for (const int id : LABEL_FONTS) {
    if (fonts.find(id) == fonts.end()) continue;
    const int height = renderer_.getLineHeight(id);
    if (height <= 0) continue;
    if (smallest == 0 || height < smallestHeight) {
      smallest = id;
      smallestHeight = height;
    }
    if (height <= sizePx && height > bestHeight) {
      best = id;
      bestHeight = height;
    }
  }
  memoSizePx_ = sizePx;
  memoFontId_ = best != 0 ? best : smallest;
  return memoFontId_;
}

bool MapCanvas::measureText(const char* utf8, const int sizePx, const bool bold, int& outWidth, int& outHeight) {
  outWidth = 0;
  outHeight = 0;
  if (utf8 == nullptr || *utf8 == '\0') return true;
  const int font = fontForSize(sizePx);
  if (font == 0) return false;
  outWidth = renderer_.getTextWidth(font, utf8, styleFor(bold));
  outHeight = renderer_.getLineHeight(font);
  return outWidth > 0 && outHeight > 0;
}

void MapCanvas::drawText(const int x, const int y, const char* utf8, const int sizePx, const bool bold,
                         const MapInk ink) {
  if (utf8 == nullptr || *utf8 == '\0') return;
  const int font = fontForSize(sizePx);
  if (font != 0) renderer_.drawText(font, x, y, utf8, ink == MapInk::Black, styleFor(bold));
}

bool MapCanvas::drawTextRotated(const int centreX, const int centreY, const char* utf8, const int sizePx,
                                const bool bold, const MapInk ink, const int outline, const int rightX,
                                const int rightY, const int downX, const int downY) {
  if (utf8 == nullptr || *utf8 == '\0') return false;
  const int font = fontForSize(sizePx);
  if (font == 0) return false;
  MapTextMask& mask = scratch_.mask;
  mask.reset(MapTextMask::kMaxW, MapTextMask::kMaxH);
  int width = 0;
  int height = 0;
  if (!renderer_.renderTextMask(font, utf8, styleFor(bold), mask.bits, MapTextMask::kMaxW, MapTextMask::kMaxW,
                                MapTextMask::kMaxH, width, height)) {
    return false;
  }
  mask.w = width;
  mask.h = height;
  const auto plot = [this](const bool black) {
    return [this, black](const int x, const int y) {
      if (inside(x, y)) renderer_.drawPixel(x, y, black);
    };
  };
  const bool black = ink == MapInk::Black;
  if (outline > 0) {
    if (!mask.dilateInto(scratch_.grown, outline)) return false;
    mapTextMaskBlit(scratch_.grown, centreX, centreY, rightX, rightY, downX, downY, plot(!black));
  }
  mapTextMaskBlit(mask, centreX, centreY, rightX, rightY, downX, downY, plot(black));
  return true;
}

void MapCanvas::drawableRect(int& outX, int& outY, int& outWidth, int& outHeight) const {
  outX = area_.x;
  outY = area_.y;
  outWidth = area_.width;
  outHeight = area_.height;
}

void MapCanvas::inkCoverage(const int x, const int y, const int width, const int height, const int stepPx,
                            int& outInked, int& outSamples) const {
  outInked = 0;
  outSamples = 0;
  const int step = std::max(stepPx, 1);
  for (int py = std::max(y, area_.y); py < y + height && py <= bottom(); py += step) {
    for (int px = std::max(x, area_.x); px < x + width && px <= right(); px += step) {
      ++outSamples;
      if (renderer_.isPixelInked(px, py)) ++outInked;
    }
  }
}

bool MapCanvas::areaReserved(const int x, const int y, const int width, const int height) const {
  for (int i = 0; i < reservedCount_; ++i) {
    const Rect& r = reserved_[i];
    if (x < r.x + r.width && r.x < x + width && y < r.y + r.height && r.y < y + height) return true;
  }
  return false;
}
