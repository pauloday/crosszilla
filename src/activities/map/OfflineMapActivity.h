#pragma once

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "HalFileSource.h"
#include "MapCanvas.h"
#include "MapDragMark.h"
#include "MapLabels.h"
#include "MapMarkers.h"
#include "MapPlaceSource.h"
#include "MapProjection.h"
#include "MapRegions.h"
#include "MapStyle.h"
#include "MapTileSource.h"
#include "MapViewport.h"
#include "MapZoom.h"
#include "activities/Activity.h"
#include "components/ContentMenu.h"

// OpenStreetMap from the card, north up: drag to move (MapDragMark shows how far), the slider below the
// map (or the page keys, or a pinch) to zoom. A tap on a place or a marker selects it: it becomes a teardrop, and its name is in a bar at the
// top, with all there is to know about it behind the bar's icon. A tap elsewhere opens the menu: the areas on the card,
// the markers and the icon strip. Holding a finger on the map marks the place.
// The drawing engine around this screen is ExplorInk's (licenses/borrowed-code.txt).
class OfflineMapActivity final : public Activity {
 public:
  struct Town {
    double mercX = 0.0;
    double mercY = 0.0;
    uint8_t rank = 0;  // 0 for a city, 1 for a town, 2 for a village
  };
  // A marker, a place or a town that a search found.
  struct Target {
    int marker = -1;   // its number
    std::string name;  // and name, so that another one is not shown for it
    MapPlaceSource::Id place;
    std::optional<Town> town;
  };

  // With a `target`, the map opens there, with all there is to know about a marker or place.
  OfflineMapActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::optional<Target> target = {})
      : Activity("OfflineMap", renderer, mappedInput), target_(std::move(target)) {}

  void onEnter() override;
  void onExit() override;
  void prepareForSleep() override { saveView(); }
  void loop() override;
  void render(RenderLock&&) override;
  void saveState(JsonObject state) const override;
  void restoreMenu(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  std::string contentTitle() const override;
  bool handleHomeGesture() override;
  navstrip::Place place() const override { return navstrip::Place::Map; }
  bool handleLightPanelGesture() override;

 private:
  // The place at the middle of the map (Web Mercator metres) and the zoom level (MapZoom.h), 0 = closest.
  struct View {
    double mercX = 0.0;
    double mercY = 0.0;
    int step = MapZoom::START;
    bool operator==(const View& o) const { return mercX == o.mercX && mercY == o.mercY && step == o.step; }
  };
  enum class MenuSheet { Main, Areas, Markers, Details };

  // Too big for a task stack, so allocated together while the screen is open.
  struct Engine {
    MapProjection projection;
    HalFileSource file;
    MapTileSource source{file, projection};
    HalFileSource placeFile;  // open at the same time as a tile
    MapPlaceSource places{placeFile, projection};
    MapPlaceSource::Config shownPlaces;  // what the map on the screen was drawn with
    MapLabelScratch labels;
    MapCanvas::Scratch text;
    MapStyle style;
    MapDragMark drag;
  };

  Rect mapArea() const;  // logical, above the zoom bar
  Theme::ControlCenterLayout zoomBar() const;  // laid out as the slider of a light
  Rect toPanel(const Rect& rect) const;
  View currentView() const;
  void moveTo(const View& view);
  void zoomTo(int step);
  void showRegion(int index);
  // The area whose middle is nearest to what the map shows.
  int nearestRegion() const;
  void openMenu(MenuSheet sheet);
  void openDetails();
  void menuTile(int tile);
  void menuRow(int row);
  bool handleMenu();
  void leave();
  // Asks for the name first.
  void addMarker(double mercX, double mercY);
  void renameMarker(int index);
  bool isMarker(int index, const std::string& name) const;
  // `use` gets what was typed, with the render lock held.
  void askName(const std::string& initial, std::function<void(const std::string&)> use);
  void deleteMarker(int index);
  // Where its square is drawn.
  Rect markerRect(const MapMarker& marker, const View& view) const;
  double mercPerPx(const View& view) const;  // per logical pixel
  bool loadView();
  void openTarget(const Target& target);
  void saveView();

  // Points the projection at `view` and returns the tiles it needs.
  MapViewport::TileRange project(const View& view, MapProjection& projection) const;
  void drawMap(const View& view);
  void drawZoomBar(int step) const;
  void drawMarkers(const View& view) const;
  Rect pinRect(const View& view) const;
  void drawPin(const View& view) const;
  void drawScale(const View& view) const;
  void drawNameBar();
  void cancelDrag();

  bool selected() const { return selectedMarker_ >= 0 || place_.has_value(); }
  bool detailsOpen() const { return menuSheet_ == MenuSheet::Details && menu_.isOpen(); }
  // The place or marker under a finger. False when there is none.
  bool selectAt(int x, int y);
  void selectMarker(int index);
  bool selectPlace(const MapPlaceSource::Id& id);
  void showSelection();
  void clearSelection();
  bool tapNameBar(int x, int y);
  void selectionMerc(double& mercX, double& mercY) const;
  std::string selectionTitle() const;
  std::vector<ContentMenu::Row> detailRows() const;
  // The view, with the selection in the middle of what the details leave free.
  View shownView() const;
  Rect nameBar() const;
  Rect detailsButton() const;
  // Logical px from the middle of the map.
  void offsetOf(double mercX, double mercY, const View& view, int& x, int& y) const;
  // What the map of `other` shows, on the map of `view`.
  Rect areaOf(const View& other, const View& view) const;
  Rect scaleRect() const;

  const std::optional<Target> target_;
  std::unique_ptr<Engine> engine_;
  std::vector<MapRegion> regions_;
  std::vector<MapMarker> markers_;  // changed with the render lock held
  bool contentChanged_ = false;     // markers or the selection, since the map was drawn
  MenuSheet menuSheet_ = MenuSheet::Main;
  // The selection: a marker, or a place from the card, or neither. Changed with the render lock held.
  int selectedMarker_ = -1;
  std::optional<MapPlaceSource::Place> place_;
  Theme::LibraryHeaderLayout stripHits_;  // without a map to show, or over a selection
  ContentMenu menu_{renderer, navstrip::Place::Map};

  // The loop task moves the view while the render task draws an earlier one.
  mutable std::mutex viewMutex_;
  View view_;
  bool viewChanged_ = false;
  View drawnView_;  // render task

  bool dragging_ = false;
  int dragStartX_ = 0;
  int dragStartY_ = 0;
  int dragX_ = 0;
  int dragY_ = 0;
  bool zooming_ = false;  // the finger is on the slider
  int zoomX_ = 0;
  std::atomic<bool> zoomDragged_{false};  // the arrow of the slider is on the panel

  // Render task: the framebuffer holds the map of drawnView_, with nothing over it but the mark of a drag.
  bool mapInFrame_ = false;
  uint32_t frameVisit_ = 0;  // of this screen visit: another screen draws over it
};
