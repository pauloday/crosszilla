#pragma once

#include <initializer_list>

#include "HalFileSource.h"
#include "IMapRouteSource.h"
#include "MapCanvas.h"
#include "MapLabels.h"
#include "MapPlaceSource.h"
#include "MapProjection.h"
#include "MapStyle.h"
#include "MapTileSource.h"
#include "MapViewport.h"

class GfxRenderer;
struct Rect;

// Draws the map of the card into a part of the screen, for the map and for directions. Too big for a task stack.
struct MapPainter {
  struct View {
    double mercX = 0.0;  // of `anchor`
    double mercY = 0.0;
    int step = 0;         // MapZoom.h
    uint8_t heading = 0;  // what is up, in sixteenths of a turn clockwise from north
  };

  MapProjection projection;  // of the map drawn last
  HalFileSource file;
  MapTileSource source{file, projection};
  HalFileSource placeFile;  // open at the same time as a tile
  MapPlaceSource places{placeFile, projection};
  MapPlaceSource::Config shownPlaces;  // what the map on the screen was drawn with
  MapLabelScratch labels;
  MapCanvas::Scratch text;
  MapStyle style;

  // Points `projection` at the view and returns the tiles it needs. All in panel pixels.
  static MapViewport::TileRange project(const GfxRenderer& renderer, const Rect& area, int anchorX, int anchorY,
                                        const View& view, MapProjection& projection);
  // No name goes where `kept` is. `leaveOut`: a place that has a mark of its own.
  void draw(GfxRenderer& renderer, const Rect& area, int anchorX, int anchorY, const View& view,
            std::initializer_list<Rect> kept, const MapPlaceSource::Id* leaveOut = nullptr,
            IMapRouteSource* route = nullptr);
};

// Logical pixels to those of the panel.
Rect mapPanelRect(const GfxRenderer& renderer, const Rect& rect);

// The teardrop of a place, with its point at `x`, `y`: logical px.
Rect mapPinRect(const GfxRenderer& renderer, int x, int y);
void drawMapPin(const GfxRenderer& renderer, const Rect& pin);
