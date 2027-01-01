#include "MapPainter.h"

#include <GfxRenderer.h>
#include <Logging.h>

#include <algorithm>
#include <cmath>

#include "MapHatch.h"
#include "MapModeMask.h"
#include "MapPlaceLevels.h"
#include "MapPointMarks.h"
#include "MapRegions.h"
#include "MapRenderer.h"
#include "MapStyleScale.h"
#include "MapStyleTable.h"
#include "MapZoom.h"
#include "components/MaskIcon.h"
#include "components/icons/uiIcons.h"

namespace {
// ExplorInk's three looks differ in what they leave out; this one keeps street names.
constexpr MapRideMode MAP_LOOK = MapRideMode::Tourist;
constexpr uint8_t MAX_STREET_NAMES = 10;

constexpr int PIN_SIZE = 42;  // design px
// Of the pin in icon_k_map_pin, on its 24 px artboard.
constexpr int PIN_ART = 24;
constexpr int PIN_POINT = 22;
}  // namespace

Rect mapPanelRect(const GfxRenderer& renderer, const Rect& rect) {
  const float scale = renderer.uiScale();
  const auto px = [scale](const int v) { return static_cast<int>(std::lround(v * scale)); };
  const int x = px(rect.x);
  const int y = px(rect.y);
  return Rect(x, y, px(rect.x + rect.width) - x, px(rect.y + rect.height) - y);
}

Rect mapPinRect(const GfxRenderer& renderer, const int x, const int y) {
  const int size = designToLogical(renderer, PIN_SIZE);
  return Rect(x - size / 2, y - size * PIN_POINT / PIN_ART, size, size);
}

void drawMapPin(const GfxRenderer& renderer, const Rect& pin) {
  const int border = designToLogical(renderer, 2);
  const auto draw = [&](const MaskArt& art, const int dx, const int dy, const bool black) {
    drawMaskIcon(renderer, art.ink, UI_ICON_SRC, UI_ICON_SRC, true, pin.x + dx, pin.y + dy, pin.width, pin.height,
                 black);
  };
  // White inside and around its line sets the pin apart from the map.
  for (int dx = -border; dx <= border; dx += border) {
    for (int dy = -border; dy <= border; dy += border) draw(icon_k_map_pin_fill, dx, dy, false);
  }
  draw(icon_k_map_pin, 0, 0, true);
}

MapViewport::TileRange MapPainter::project(const GfxRenderer& renderer, const Rect& area, const int anchorX,
                                           const int anchorY, const View& view, MapProjection& projection) {
  double lat = 0.0;
  double lon = 0.0;
  MapProjection::mercToLonLat(view.mercX, view.mercY, lat, lon);
  projection.reset(lat, lon, static_cast<int16_t>(anchorX), static_cast<int16_t>(anchorY), view.heading,
                   MapZoom::mercPerPx(view.step, lat) / renderer.uiScale());
  return MapViewport::tileRangeFor(projection, MapViewport::zoomStepAt(MapZoom::at(view.step).rung).z,
                                   area.x + area.width, area.y + area.height);
}

void MapPainter::draw(GfxRenderer& renderer, const Rect& area, const int anchorX, const int anchorY, const View& view,
                      const std::initializer_list<Rect> kept, const MapPlaceSource::Id* const leaveOut,
                      IMapRouteSource* const route) {
  const MapViewport::TileRange range = project(renderer, area, anchorX, anchorY, view, projection);
  const MapZoom::Level& zoom = MapZoom::at(view.step);
  style = scaleMapStyle(mapStyleFor(MAP_LOOK, zoom.rung), renderer.uiScale());
  widenMapRoads(style, zoom.lineScale);
  // The style allows for a rider's glance at a small screen; this one is for reading.
  if (style.roadLabelMax > 0) style.roadLabelMax = MAX_STREET_NAMES;
  style.routeArrowLenPx = 0;  // the screen marks the end itself

  const GfxRenderer::PhysicalScope physical(renderer);
  MapCanvas canvas(renderer, area, text);
  for (const Rect& rect : kept) {
    if (rect.width > 0 && rect.height > 0) canvas.reserve(rect);
  }

  MapViewState state;
  state.markerX = static_cast<int16_t>(anchorX);
  state.markerY = static_cast<int16_t>(anchorY);
  state.zoomStep = zoom.rung;

  MapTileSource::Config config;
  config.rootDir = MapRegions::ROOT;
  config.z = range.z;
  config.col0 = range.col0;
  config.row0 = range.row0;
  config.col1 = range.col1;
  config.row1 = range.row1;
  config.classMask = MapModeMasks{}.forMode(MAP_LOOK, zoom.rung);
  config.screenWidth = static_cast<int16_t>(area.x + area.width);
  config.screenHeight = static_cast<int16_t>(area.y + area.height);
  config.rejectMarginPx = mapStyleMaxStrokePx(style);

  const MapPlaceLevels::Shown shown = MapPlaceLevels::at(view.step);
  MapPlaceSource::Config& wanted = shownPlaces;
  wanted = {};
  wanted.rootDir = MapRegions::ROOT;
  wanted.screenWidth = config.screenWidth;
  wanted.screenHeight = config.screenHeight;
  wanted.marginPx = MapPointMarks::reachPx(style);
  wanted.safetyCategories = shown.categories;
  wanted.safetyRankMax = shown.rankMax;
  if (style.pointsLandmarkEnabled) {
    wanted.landmarkCategories = (1u << kLandmarkCategoryCount) - 2;  // all but Unknown
    wanted.landmarkRankMax = style.pointLandmarkRankMax;
    wanted.landmarkNames = style.pointLabelPx > 0;
  }
  if (leaveOut) wanted.leaveOut = *leaveOut;
  places.begin(wanted);

  // A layer's checksum is only known to be wrong once its geometry has been drawn. Draw again without it.
  for (int attempt = 0; attempt < 2; ++attempt) {
    renderer.fillRect(area.x, area.y, area.width, area.height, false);
    source.begin(config);
    MapRenderer::render(canvas, source, state, style, route, nullptr, nullptr, &labels, &places);
    if (source.corruptLayers() == 0) break;
    LOG_ERR("MAP", "%u damaged map layers", static_cast<unsigned>(source.corruptLayers()));
    config.knownBadLayers = source.failedLayerMask();
  }
  if (places.damagedParts() > 0) {
    LOG_ERR("MAP", "%u damaged parts of place files", static_cast<unsigned>(places.damagedParts()));
  }
  // Hatched: nothing on the card for this square.
  const uint32_t missing = source.unavailableMask();
  for (uint32_t i = 0; i < std::min(range.count(), MapViewport::kMaxTiles); ++i) {
    if ((missing & (1u << i)) != 0) MapHatch::drawTile(canvas, projection, range.z, range.colAt(i), range.rowAt(i));
  }
  // The hatching is over the way.
  if (missing != 0 && route) MapRenderer::renderRoute(canvas, *route, style);
}
