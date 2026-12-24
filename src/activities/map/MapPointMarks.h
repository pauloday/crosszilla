#pragma once

#include <Icon.h>

#include <cstdint>

#include "IMapCanvas.h"
#include "IMapPointSource.h"
#include "MapLabels.h"
#include "MapStyle.h"

// Draws the points of the map. A place (MapPointKind::Safety) is a white sign in
// a black circle of 40 panel px, from poi_icons.h; one of a category this build
// does not know is an empty square. A landmark is a dot, a summit a triangle.
//
// ## Honesty: one flag, and not for not_potable
//
// A point whose flags carry unverified, restricted, seasonal or fee draws one
// small filled triangle in the top-right corner
// (kPointFlaggedOnMapMask, MapPointTypes.h). One mark for all four: at this size
// a rider can tell "there is a condition" from "there is none" and nothing
// finer, and the exact condition belongs on the detail screen.
//
// `not_potable` is not in that mask and never reaches this code: the writer
// drops such a point from water entirely, so the water sign always means
// candidate for drinking water.
//
// ## Clustering
//
// At a coarse zoom, points that are metres apart on the ground land on top of
// each other in screen pixels -- an area with a dozen shelters would draw a
// dozen overlapping squares, unreadable and no more informative than one.
// `drawAll()` merges points whose screen positions land within
// style.pointClusterRadiusPx of each other into one cluster before drawing:
//
// - **One category present**: draws exactly the mark `draw()` used to, at
//   the centroid of the merged points -- an isolated point looks identical to
//   before clustering existed.
// - **More than one category present**: lays each distinct category out in a
//   style.pointClusterCellPx square grid, `ceil(sqrt(n))` to a side, centred
//   on the centroid. Two points of the *same* category collapse to one tile
//   slot -- the honesty rule is "there is a shelter here", not "there are
//   three".
//
// Merging is in screen pixels, not on the ground, which is what makes zoom
// work with no per-rung tuning: the same two points are farther apart on
// screen at a finer mpp, so they pull apart on their own as the rider zooms
// in, and re-merge zooming out. `style.pointClusterRadiusPx == 0` disables
// this entirely and restores one-mark-per-point.
//
// A cluster holds exactly one kind (MapPointKind), and addPoint() enforces it:
// a point only ever merges into a cluster of its own kind, and starts a new
// one otherwise. Without that, safety category 2 (shelter) and landmark
// category 2 (manor) would share one mask bit and the cluster would draw one
// glyph meaning two different things.
namespace MapPointMarks {

// The mark's half-width, for a source's off-screen margin: a square is drawn
// centred on its point, so this is how far past the panel a point can still put
// ink on it. Accounts for the worst-case cluster tile (every category present,
// clustered from as far as pointClusterRadiusPx away) when clustering is on.
int16_t reachPx(const MapStyle& style);

// One mark, centred on (x, y) in screen pixels. Draws nothing when the style
// hides the layer (pointSquarePx == 0), the kind is filtered out, or the
// point is a landmark ranked past style.pointLandmarkRankMax.
void draw(IMapCanvas& canvas, const MapPointRef& point, const MapStyle& style);

// The safety categories that have an icon, bit = category id.
uint32_t symbolCategories();

// The symbol of a safety category: a white sign in a black circle. Null when it has none.
const freeink::Icon* symbolOf(uint8_t category);

// Draws every point `source` yields, clustering first per style.
// pointClusterRadiusPx (see above). Same kind/enable filtering as draw().
// `labels` (may be null) collects landmark names for the same placement pass
// the place names go through -- the point walk is the only place a point's
// name is in hand, and placement cannot start until every layer has been
// walked. `anchorX/anchorY` is the viewport anchor, as MapLabels::offer wants.
void drawAll(IMapCanvas& canvas, IMapPointSource& source, const MapStyle& style, MapLabelScratch* labels = nullptr,
             int anchorX = 0, int anchorY = 0);

}  // namespace MapPointMarks
