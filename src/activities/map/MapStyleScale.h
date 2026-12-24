#pragma once

#include <algorithm>
#include <cstdint>

#include "MapStyle.h"

// data/mapstyle.json is written for a 480 px wide panel of about 220 ppi. The map
// here is drawn in panel pixels, so every length in the style grows by the board's
// UI scale (x1.5 on the E-Ink 4 Plus) to keep its printed size.
inline uint8_t scaleMapPx(const uint8_t px, const float scale) {
  if (px == 0) return 0;
  return static_cast<uint8_t>(std::clamp(static_cast<int>(px * scale + 0.5f), 1, 255));
}

inline MapStyle scaleMapStyle(const MapStyle& source, const float scale) {
  MapStyle s = source;
  const auto one = [scale](uint8_t& v) { v = scaleMapPx(v, scale); };
  const auto wide = [scale](uint16_t& v) { v = static_cast<uint16_t>(v * scale + 0.5f); };
  const auto all = [&one](auto& values) {
    for (uint8_t& v : values) one(v);
  };
  all(s.roadWidthPx);
  all(s.roadCasingPx);
  all(s.roadDashPx);
  all(s.roadGapPx);
  all(s.roadMarkPx);
  all(s.roadTickWidthPx);
  for (MapRoadFlagRule& rule : s.roadFlagRules) {
    one(rule.widthPx);
    one(rule.casingPx);
    one(rule.dashPx);
    one(rule.gapPx);
  }
  one(s.buildingOutlinePx);
  one(s.buildingHatchSpacingPx);
  all(s.waterLinePx);
  all(s.waterOutlinePx);
  all(s.waterDashPx);
  all(s.waterGapPx);
  all(s.waterCasingPx);
  one(s.waterHatchSpacingPx);
  all(s.landuseOutlinePx);
  all(s.landuseHatchSpacingPx);
  all(s.landuseOutlineDashPx);
  all(s.landuseOutlineGapPx);
  all(s.contourWidthPx);
  all(s.contourTickPx);
  all(s.contourGapPx);
  all(s.contourDashPx);
  all(s.contourMarkPx);
  all(s.contourTickWidthPx);
  one(s.contourLabelPx);
  one(s.contourLabelHaloPx);
  one(s.contourLabelMinGapPx);
  one(s.roadLabelPx);
  one(s.roadLabelHaloPx);
  one(s.roadLabelMinGapPx);
  wide(s.roadLabelMaxWidthPx);
  one(s.placeDotDiameterPx);
  one(s.placeLabelPx);
  one(s.placeLabelMinorPx);
  one(s.placeLabelOffsetPx);
  one(s.placeLabelBgPadPx);
  one(s.placeLabelBgBorderPx);
  one(s.placeLabelHaloPx);
  one(s.placeLabelGapPx);
  wide(s.placeLabelMaxWidthPx);
  one(s.routeWidthPx);
  one(s.routeArrowLenPx);
  one(s.routeArrowWidthPx);
  one(s.pointLabelPx);
  one(s.pointLabelElePx);
  wide(s.pointLabelMaxWidthPx);
  one(s.pointLandmarkDotPx);
  one(s.pointLandmarkDotHaloPx);
  one(s.pointLandmarkPeakPx);
  // The place icons are drawn for this panel, so the other point fields stay. The position marker is not drawn.
  return s;
}

// Widens streets only; casings (the outline each side) and everything else keep their size.
inline void widenMapRoads(MapStyle& s, const float scale) {
  for (uint8_t& width : s.roadWidthPx) width = scaleMapPx(width, scale);
  for (MapRoadFlagRule& rule : s.roadFlagRules) rule.widthPx = scaleMapPx(rule.widthPx, scale);
}
