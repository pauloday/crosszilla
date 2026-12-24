#include "OfflineMapActivity.h"

#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "CrossPointState.h"
#include "HapticFeedback.h"
#include "MapHatch.h"
#include "MapModeMask.h"
#include "MapPlaceLevels.h"
#include "MapPointMarks.h"
#include "MapRenderer.h"
#include "MapStyleScale.h"
#include "MapStyleTable.h"
#include "MapZoom.h"
#include "UiFontIds.h"
#include "activities/ActivityManager.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/DragLine.h"
#include "components/MaskIcon.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "fontIds.h"

namespace {
constexpr char VIEW_FILE[] = "/.crosspoint/map_view.txt";
// OpenStreetMap's licence asks for it; it is under the list of areas. Not translated.
constexpr char OSM_CREDIT[] = "© OpenStreetMap contributors";

// ExplorInk's three looks differ in what they leave out; this one keeps street names.
constexpr MapRideMode MAP_LOOK = MapRideMode::Tourist;
constexpr double MERC_LIMIT = 20037508.0;

// Design px (see designToLogical).
constexpr int ZOOM_BAR = 48;
constexpr int ZOOM_ICON = 24;
constexpr int EDGE = 16;
constexpr int SCALE_MAX_WIDTH = 96;
constexpr uint8_t MAX_STREET_NAMES = 10;
constexpr int MARKER_SIZE = 24;
constexpr int MARKER_DOT = 8;
constexpr int PIN_SIZE = 42;  // of the selected place
// Of the pin in icon_k_map, on its 24 px artboard: its point, and the middle and size of its hole.
constexpr int PIN_ART = 24;
constexpr int PIN_POINT = 22;
constexpr int PIN_HOLE_Y = 10;
constexpr int PIN_HOLE = 8;
constexpr int INFO_ICON = 24;
constexpr int TOUCH = 40;
constexpr int DRAG_MIN = 19;  // logical px, 28 on the panel: from here on it is a drag

enum Tile { TILE_AREAS, TILE_MARKERS, TILE_ADD_MARKER, TILE_COUNT };
enum DetailRow { ROW_TEXT, ROW_RENAME, ROW_DELETE };

// Where the zoom slider has a level: the closest is at the right.
int zoomPermille(const int step) { return (MapZoom::COUNT - 1 - step) * 1000 / (MapZoom::COUNT - 1); }

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

// The name of a kind of place, for one that has no name.
StrId kindName(const MapPlaceSource::Place& place) {
  if (place.kind != MapPointKind::Safety) return StrId::STR_MAP_PLACE;
  switch (static_cast<MapSafetyCategory>(place.category)) {
    case MapSafetyCategory::Water:
      return StrId::STR_MAP_WATER;
    case MapSafetyCategory::Shelter:
      return StrId::STR_MAP_SHELTER;
    case MapSafetyCategory::Hut:
      return StrId::STR_MAP_HUT;
    case MapSafetyCategory::Lodging:
      return StrId::STR_MAP_LODGING;
    case MapSafetyCategory::Fuel:
      return StrId::STR_MAP_FUEL;
    case MapSafetyCategory::Hospital:
      return StrId::STR_MAP_HOSPITAL;
    case MapSafetyCategory::Pharmacy:
      return StrId::STR_MAP_PHARMACY;
    case MapSafetyCategory::Rescue:
      return StrId::STR_MAP_RESCUE;
    case MapSafetyCategory::EmergencyPhone:
      return StrId::STR_MAP_EMERGENCY_PHONE;
    case MapSafetyCategory::Transport:
      return StrId::STR_MAP_STOP;
    case MapSafetyCategory::Shop:
      return StrId::STR_MAP_SHOP;
    case MapSafetyCategory::Unknown:
      break;
  }
  return StrId::STR_MAP_PLACE;
}

// The next "key=value" line of a place's details.
bool nextDetail(const std::string& details, size_t& at, std::string& key, std::string& value) {
  while (at < details.size()) {
    const size_t end = std::min(details.find('\n', at), details.size());
    const size_t equals = details.find('=', at);
    const size_t start = at;
    at = end + 1;
    if (equals >= end) continue;
    key = details.substr(start, equals - start);
    value = details.substr(equals + 1, end - equals - 1);
    return true;
  }
  return false;
}

// "opening_hours" as "Opening hours". The names of the details come with the map, like its place names, so a map can
// have details that this build does not know.
std::string detailLabel(std::string key) {
  std::replace(key.begin(), key.end(), '_', ' ');
  if (!key.empty() && key[0] >= 'a' && key[0] <= 'z') key[0] -= 'a' - 'A';
  return key;
}

// For repeat(): a marker being added. The others are the number of the one being renamed.
constexpr int STEP_ADD = -1;

// The largest 1, 2 or 5 x 10^n metres that is at most `limit`.
int niceDistance(const double limit) {
  int best = 1;
  for (int decade = 1; decade <= 100000; decade *= 10) {
    for (const int factor : {1, 2, 5}) {
      if (decade * factor <= limit) best = decade * factor;
    }
  }
  return best;
}
}  // namespace

void OfflineMapActivity::onEnter() {
  Activity::onEnter();
  mapInFrame_ = false;
  regions_ = MapRegions::load();
  markers_ = MapMarkers::load();
  if (!regions_.empty()) {
    engine_ = makeUniqueNoThrow<Engine>();
    if (!engine_) LOG_ERR("MAP", "OOM: map engine (%u bytes)", static_cast<unsigned>(sizeof(Engine)));
    if (!loadView()) showRegion(0);
    if (engine_) APP_STATE.viewing(CrossPointState::Content::Map);
  }
  requestUpdate();
}

void OfflineMapActivity::onExit() {
  if (engine_) engine_->drag.erase(renderer, /*restore=*/false);
  saveView();
  menu_.release();
  engine_.reset();
  Activity::onExit();
}

bool OfflineMapActivity::loadView() {
  std::string text;
  if (!Storage.exists(VIEW_FILE) || !Storage.readFileToString("MAP", VIEW_FILE, 128, text)) return false;
  View view;
  if (std::sscanf(text.c_str(), "%lf %lf %d", &view.mercX, &view.mercY, &view.step) != 3) return false;
  if (!std::isfinite(view.mercX) || !std::isfinite(view.mercY)) return false;
  moveTo(view);
  viewChanged_ = false;
  return true;
}

void OfflineMapActivity::saveView() {
  if (!viewChanged_) return;
  const View view = currentView();
  char text[80];
  snprintf(text, sizeof(text), "%.3f %.3f %d\n", view.mercX, view.mercY, view.step);
  if (Storage.writeFile(VIEW_FILE, text)) {
    viewChanged_ = false;
  } else {
    LOG_ERR("MAP", "Could not save the map position");
  }
}

OfflineMapActivity::View OfflineMapActivity::currentView() const {
  const std::lock_guard<std::mutex> lock(viewMutex_);
  return view_;
}

void OfflineMapActivity::moveTo(const View& target) {
  View view = target;
  view.mercX = std::clamp(view.mercX, -MERC_LIMIT, MERC_LIMIT);
  view.mercY = std::clamp(view.mercY, -MERC_LIMIT, MERC_LIMIT);
  view.step = std::clamp(view.step, 0, MapZoom::COUNT - 1);
  // Mercator stretches towards the poles, so the widest rungs would need more tiles than the engine
  // tracks there.
  MapProjection projection;
  while (view.step > 0 && project(view, projection).count() > MapViewport::kMaxTiles) --view.step;
  {
    const std::lock_guard<std::mutex> lock(viewMutex_);
    view_ = view;
  }
  viewChanged_ = true;
  requestUpdate();
}

void OfflineMapActivity::zoomTo(const int step) {
  View view = currentView();
  const int before = view.step;
  view.step = std::clamp(step, 0, MapZoom::COUNT - 1);
  if (view.step != before) moveTo(view);
}

void OfflineMapActivity::showRegion(const int index) {
  if (index < 0 || index >= static_cast<int>(regions_.size())) return;
  View view = currentView();
  MapProjection::lonLatToMerc(regions_[index].lat, regions_[index].lon, view.mercX, view.mercY);
  moveTo(view);
}

int OfflineMapActivity::nearestRegion() const {
  const View view = currentView();
  int nearest = -1;
  double best = 0.0;
  for (size_t i = 0; i < regions_.size(); ++i) {
    double x = 0.0;
    double y = 0.0;
    MapProjection::lonLatToMerc(regions_[i].lat, regions_[i].lon, x, y);
    const double distance = std::hypot(x - view.mercX, y - view.mercY);
    if (nearest >= 0 && distance >= best) continue;
    nearest = static_cast<int>(i);
    best = distance;
  }
  return nearest;
}

void OfflineMapActivity::openMenu(const MenuSheet which) {
  cancelDrag();
  menuSheet_ = which;
  ContentMenu::Sheet sheet;
  switch (which) {
    case MenuSheet::Main:
      sheet.tiles.resize(TILE_COUNT);
      sheet.tiles[TILE_AREAS] = {&icon_k_areas, tr(STR_MAP_AREAS)};
      sheet.tiles[TILE_MARKERS] = {&icon_k_map, tr(STR_MAP_MARKERS)};
      sheet.tiles[TILE_ADD_MARKER] = {&icon_k_add, tr(STR_MAP_ADD_MARKER)};
      if (const int region = nearestRegion(); region >= 0) sheet.foot = regions_[region].name;
      break;
    case MenuSheet::Areas:
      sheet.title = tr(STR_MAP_AREAS);
      for (const auto& region : regions_) sheet.rows.push_back({region.name, "", false});
      sheet.caption = OSM_CREDIT;
      break;
    case MenuSheet::Markers:
      sheet.title = tr(STR_MAP_MARKERS);
      for (const auto& marker : markers_) sheet.rows.push_back({marker.name, "", false});
      if (markers_.empty()) sheet.caption = tr(STR_MAP_MARKER_HINT);
      break;
    case MenuSheet::Details:
      sheet.rows = detailRows();
      sheet.overContent = true;
      break;
  }
  menu_.open(std::move(sheet));
  requestUpdate();
}

void OfflineMapActivity::openDetails() {
  if (selected()) openMenu(MenuSheet::Details);
}

std::vector<ContentMenu::Row> OfflineMapActivity::detailRows() const {
  std::vector<ContentMenu::Row> rows;
  const auto add = [&rows](std::string label, std::string value) {
    rows.push_back({std::move(label), std::move(value), false, ROW_TEXT});
  };
  if (place_) {
    const MapPlaceSource::Place& place = *place_;
    if (place.kind == MapPointKind::Safety && place.category == static_cast<uint8_t>(MapSafetyCategory::Water) &&
        (place.flags & kPointUnverified) != 0) {
      add(tr(STR_MAP_WATER), tr(STR_MAP_WATER_UNSURE));
    }
    std::string key;
    std::string value;
    for (size_t at = 0; nextDetail(place.details, at, key, value);) add(detailLabel(key), value);
    if (place.details.empty() && !place.name.empty() && place.kind == MapPointKind::Safety) {
      add(tr(STR_MAP_KIND), I18N.get(kindName(place)));
    }
    char text[24];
    if (place.ele != kPointEleUnknown) {
      snprintf(text, sizeof(text), "%d m", place.ele);
      add(tr(STR_MAP_ELEVATION), text);
    }
  }
  double mercX = 0.0;
  double mercY = 0.0;
  double lat = 0.0;
  double lon = 0.0;
  selectionMerc(mercX, mercY);
  MapProjection::mercToLonLat(mercX, mercY, lat, lon);
  char position[40];
  snprintf(position, sizeof(position), "%.5f, %.5f", lat, lon);
  add(tr(STR_MAP_POSITION), position);
  if (selectedMarker_ >= 0) {
    rows.push_back({tr(STR_RENAME), "", false, ROW_RENAME});
    rows.push_back({tr(STR_DELETE), "", false, ROW_DELETE});
  }
  return rows;
}

void OfflineMapActivity::menuTile(const int tile) {
  if (tile == TILE_AREAS) {
    openMenu(MenuSheet::Areas);
  } else if (tile == TILE_MARKERS) {
    openMenu(MenuSheet::Markers);
  } else if (tile == TILE_ADD_MARKER) {
    menu_.close();
    const View view = currentView();
    addMarker(view.mercX, view.mercY);
  }
}

void OfflineMapActivity::menuRow(const int row) {
  if (menuSheet_ == MenuSheet::Details && row == ROW_TEXT) return;
  menu_.close();
  if (menuSheet_ == MenuSheet::Areas) {
    clearSelection();
    showRegion(row);
  } else if (menuSheet_ == MenuSheet::Markers) {
    View view = currentView();
    MapProjection::lonLatToMerc(markers_[row].lat, markers_[row].lon, view.mercX, view.mercY);
    moveTo(view);
    selectMarker(row);
    openDetails();
  } else if (row == ROW_RENAME) {
    renameMarker(selectedMarker_);
  } else if (row == ROW_DELETE) {
    deleteMarker(selectedMarker_);
  }
}

bool OfflineMapActivity::handleMenu() {
  const auto choice = menu_.handleInput(*this, mappedInput);
  if (!choice.handled) return menu_.isOpen();
  dragging_ = false;
  requestUpdate();
  if (choice.tile >= 0 || choice.row >= 0 || choice.back || choice.toPlace) haptic_feedback::touchAction();
  if (choice.tile >= 0) {
    menuTile(choice.tile);
  } else if (choice.row >= 0) {
    menuRow(choice.row);
  } else if (choice.back) {
    openMenu(MenuSheet::Main);
  } else if (choice.toPlace) {
    if (choice.place == navstrip::Place::Map) {
      menu_.close();
    } else {
      menu_.leaveFor(choice.place);
    }
  }
  return true;
}

void OfflineMapActivity::addMarker(const double mercX, const double mercY) {
  char name[48];
  int number = static_cast<int>(markers_.size());
  const auto taken = [&name](const MapMarker& marker) { return marker.name == name; };
  do {
    snprintf(name, sizeof(name), tr(STR_MAP_MARKER_NUMBER), ++number);
  } while (std::any_of(markers_.begin(), markers_.end(), taken));
  char place[48];
  snprintf(place, sizeof(place), "%.3f %.3f", mercX, mercY);
  noteStep({screenstate::Step::Kind::Action, STEP_ADD, place});
  askName(name, [this, mercX, mercY](const std::string& typed) {
    MapMarker marker;
    marker.name = typed;
    MapProjection::mercToLonLat(mercX, mercY, marker.lat, marker.lon);
    markers_.insert(markers_.begin(), std::move(marker));  // the newest first
    if (selectedMarker_ >= 0) ++selectedMarker_;
  });
}

void OfflineMapActivity::renameMarker(const int index) {
  noteStep({screenstate::Step::Kind::Action, index, markers_[index].name});
  askName(markers_[index].name, [this, index](const std::string& typed) { markers_[index].name = typed; });
}

// The place on the map is in its own file.
void OfflineMapActivity::saveState(const JsonObject state) const {
  if (selectedMarker_ >= 0) {
    state["marker"] = selectedMarker_;
    state["name"] = markers_[selectedMarker_].name;
  } else if (place_) {
    const JsonArray place = state["place"].to<JsonArray>();
    place.add(place_->id.col);
    place.add(place_->id.row);
    place.add(place_->id.record);
  }
  if (!menu_.isOpen()) return;
  const JsonObject menu = state["menu"].to<JsonObject>();
  menu["sheet"] = static_cast<int>(menuSheet_);
  menu_.saveView(menu);
}

void OfflineMapActivity::restoreMenu(const JsonObjectConst state) {
  if (!engine_) return;
  const int marker = state["marker"] | -1;
  const JsonArrayConst place = state["place"];
  if (isMarker(marker, state["name"] | "")) {
    selectMarker(marker);
  } else if (place.size() == 3) {
    selectPlace({place[0] | 0u, place[1] | 0u, place[2] | UINT32_MAX});
  }
  const JsonObjectConst menu = state["menu"];
  const int sheet = menu["sheet"] | -1;
  if (sheet < 0 || sheet > static_cast<int>(MenuSheet::Details)) return;
  if (static_cast<MenuSheet>(sheet) == MenuSheet::Details && !selected()) return;
  openMenu(static_cast<MenuSheet>(sheet));
  menu_.restoreView(menu);
}

bool OfflineMapActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action) return Activity::repeat(step, child);
  if (step.index == STEP_ADD) {
    double mercX = 0.0;
    double mercY = 0.0;
    if (std::sscanf(step.what.c_str(), "%lf %lf", &mercX, &mercY) != 2) return false;
    addMarker(mercX, mercY);
    return true;
  }
  if (!isMarker(step.index, step.what)) return false;
  renameMarker(step.index);
  return true;
}

bool OfflineMapActivity::isMarker(const int index, const std::string& name) const {
  return index >= 0 && index < static_cast<int>(markers_.size()) && markers_[index].name == name;
}

void OfflineMapActivity::deleteMarker(const int index) {
  {
    RenderLock lock(*this);
    markers_.erase(markers_.begin() + index);
    selectedMarker_ = -1;
    contentChanged_ = true;
  }
  MapMarkers::save(markers_);
}

void OfflineMapActivity::askName(const std::string& initial, std::function<void(const std::string&)> use) {
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_MAP_MARKER_NAME), initial,
                                                           MapMarkers::MAX_NAME);
  if (!keyboard) {
    LOG_ERR("MAP", "OOM: keyboard");
    return;
  }
  {
    RenderLock lock(*this);
    // The keyboard paints the framebuffer.
    if (engine_) engine_->drag.erase(renderer, /*restore=*/false);
    menu_.release();
  }
  startActivityForResult(std::move(keyboard), [this, use = std::move(use)](const ActivityResult& result) {
    requestUpdate();
    if (result.isCancelled) return;
    const std::string& typed = std::get<KeyboardResult>(result.data).text;
    if (typed.find_first_not_of(' ') == std::string::npos) return;
    {
      RenderLock lock(*this);
      use(typed);
      contentChanged_ = true;
    }
    MapMarkers::save(markers_);
  });
}

void OfflineMapActivity::cancelDrag() {
  dragging_ = false;
  zooming_ = false;
  if (!engine_ || !engine_->drag.wanted()) return;
  engine_->drag.cancel();
  requestUpdate();
}

bool OfflineMapActivity::handleHomeGesture() {
  cancelDrag();
  if (!engine_) {
    leave();
  } else if (menu_.isOpen()) {
    menu_.close();
    requestUpdate();
  } else {
    openMenu(MenuSheet::Main);
  }
  return true;
}

bool OfflineMapActivity::handleLightPanelGesture() {
  if (!engine_) return false;
  return menu_.isOpen() || handleHomeGesture();
}

// Going back to the last content would open the map again when that is what it was.
void OfflineMapActivity::leave() {
  if (APP_STATE.lastContent == CrossPointState::Content::Map) {
    activityManager.goToLibrary();
  } else {
    onGoHome();
  }
}

void OfflineMapActivity::loop() {
  int barX = 0;
  int barY = 0;
  if (detailsOpen()) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      menu_.close();
      clearSelection();
      return;
    }
    if (mappedInput.wasScreenTapped(barX, barY)) {
      if (tapNameBar(barX, barY)) return;
      // Another place on the map above the details. Any other tap there closes them.
      if (barY < menu_.top() && selectAt(barX, barY)) {
        haptic_feedback::touchAction();
        return;
      }
    }
  }
  if (handleMenu()) return;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (engine_ && selected()) {
      clearSelection();
    } else {
      leave();
    }
    return;
  }
  if (!engine_) {
    int x = 0;
    int y = 0;
    navstrip::Place place;
    if (mappedInput.wasScreenTapped(x, y) && stripHits_.placeAt(x, y, place) && place != navstrip::Place::Map) {
      haptic_feedback::touchAction();
      activityManager.goToPlace(place);
    }
    return;
  }

  if (engine_->drag.expired()) {
    engine_->drag.cancel();  // and not what the finger is doing by now
    requestUpdate();
  }

  float pinch = 1.0f;
  if (mappedInput.wasTouchPairReleased(pinch)) {
    if (pinch > 1.0f) engine_->drag.keepPinch();
    if (pinch != 1.0f) zoomTo(currentView().step + (pinch > 1.0f ? -1 : 1));
    cancelDrag();  // last: the circles go with the old map, not in a frame of their own
    return;
  }
  int fingers[4] = {};
  if (mappedInput.isTouchPairHeld(fingers[0], fingers[1], fingers[2], fingers[3])) {
    if (!engine_->drag.pinching()) {
      if (engine_->drag.following()) {  // the circle of the first finger is there already, and stays where it is
        fingers[0] = dragStartX_;
        fingers[1] = dragStartY_;
      }
      dragging_ = zooming_ = false;
      engine_->drag.pinch(fingers[0], fingers[1], fingers[2], fingers[3]);
      requestUpdate(true);
    }
    if (mappedInput.touchPairAt(fingers[0], fingers[1], fingers[2], fingers[3])) {
      const bool first = engine_->drag.follow(0, fingers[0], fingers[1]);
      const bool second = engine_->drag.follow(1, fingers[2], fingers[3]);
      if (first || second) requestUpdate(true);
    }
    return;
  }
  if (engine_->drag.pinching()) cancelDrag();
  if (mappedInput.wasPressed(MappedInputManager::Button::NavNext)) {
    zoomTo(currentView().step - 1);
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::NavPrevious)) {
    zoomTo(currentView().step + 1);
    return;
  }
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    openMenu(MenuSheet::Main);
    return;
  }

  int x = 0;
  int y = 0;
  const Theme::ControlCenterLayout bar = zoomBar();
  const Rect& track = bar.track[0];
  if (zooming_) {
    const bool held = mappedInput.isScreenTouchHeld(x, y);
    if (held) zoomX_ = x;
    constexpr int LAST = MapZoom::COUNT - 1;  // closest is at the right
    const int step = std::clamp(LAST - ((zoomX_ - track.x) * LAST + track.width / 2) / track.width, 0, LAST);
    if (held) {
      dragline::moveTo(zoomPermille(step));
      return;
    }
    // The map is drawn once, when the finger lifts.
    zooming_ = false;
    zoomDragged_ = dragline::shown();
    if (step != currentView().step) {
      zoomTo(step);
    } else if (zoomDragged_) {
      requestUpdate();  // the line is dotted again
    }
    return;
  }
  if (mappedInput.wasScreenTouchPressed(x, y) && contains(track, x, y)) {
    haptic_feedback::touchAction();
    zooming_ = true;
    zoomX_ = x;
    dragline::begin(renderer, themeSliderTrack(renderer, track), zoomPermille(currentView().step));
    return;
  }
  // A short drag that already has its mark is no longer a tap.
  if (!engine_->drag.following() && mappedInput.wasScreenTapped(x, y)) {
    dragging_ = false;
    if (selected() && tapNameBar(x, y)) return;
    if (!contains(mapArea(), x, y)) {
      const int delta = contains(bar.plus[0], x, y) ? -1 : contains(bar.minus[0], x, y) ? 1 : 0;
      if (delta != 0) {
        haptic_feedback::touchAction();
        zoomTo(currentView().step + delta);
      }
      return;
    }
    haptic_feedback::touchAction();
    if (selectAt(x, y)) return;
    if (selected()) {
      clearSelection();
    } else {
      openMenu(MenuSheet::Main);
    }
    return;
  }
  if (mappedInput.wasScreenTouchPressed(x, y)) {
    dragging_ = contains(mapArea(), x, y);
    if (!dragging_) return;  // on + or -: a box that is still there goes with the next zoom
    cancelDrag();
    dragging_ = true;
    dragStartX_ = dragX_ = x;
    dragStartY_ = dragY_ = y;
  } else if (dragging_ && mappedInput.isScreenTouchHeld(x, y)) {
    dragX_ = x;
    dragY_ = y;
    MapDragMark& mark = engine_->drag;
    if (!mark.following() && (std::abs(x - dragStartX_) >= DRAG_MIN || std::abs(y - dragStartY_) >= DRAG_MIN)) {
      haptic_feedback::touchAction();
      mark.begin(dragStartX_, dragStartY_);
      requestUpdate(true);
    }
    if (mark.following() && mark.follow(0, x, y)) requestUpdate(true);
  } else if (dragging_) {
    // The finger is up. When something else took its release, there is no drag either.
    if (!mappedInput.wasScreenTouchReleased() || !engine_->drag.release(renderer, dragX_, dragY_)) {
      cancelDrag();
      return;
    }
    dragging_ = false;
    const View before = currentView();
    View view = before;
    const double scale = mercPerPx(view);
    view.mercX -= (dragX_ - dragStartX_) * scale;
    view.mercY += (dragY_ - dragStartY_) * scale;
    // After release(): render() takes the view first, so it never sees the new one without the arrow.
    moveTo(view);
    if (currentView() == before) cancelDrag();  // at the edge of the world
  }
}

std::string OfflineMapActivity::contentTitle() const {
  const int region = nearestRegion();
  return region >= 0 ? regions_[region].name : std::string();
}

Rect OfflineMapActivity::mapArea() const { return Rect(0, 0, renderer.getScreenWidth(), zoomBar().track[0].y); }

Theme::ControlCenterLayout OfflineMapActivity::zoomBar() const {
  int top = 0, right = 0, bottom = 0, left = 0;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  Theme::ControlCenterSpec spec;
  spec.slider[0] = true;
  spec.top = renderer.getScreenHeight() - std::max(0, bottom) - designToLogical(renderer, ZOOM_BAR);
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, spec, layout);
  return layout;
}

Rect OfflineMapActivity::scaleRect() const {
  const int pad = designToLogical(renderer, 4);
  const int height = renderer.getLineHeight(UI_CAPTION_FONT_ID) + 3 * pad;
  return Rect(0, mapArea().height - height, designToLogical(renderer, SCALE_MAX_WIDTH) + 2 * pad, height);
}

double OfflineMapActivity::mercPerPx(const View& view) const {
  double lat = 0.0;
  double lon = 0.0;
  MapProjection::mercToLonLat(view.mercX, view.mercY, lat, lon);
  return MapZoom::mercPerPx(view.step, lat);
}

void OfflineMapActivity::offsetOf(const double mercX, const double mercY, const View& view, int& x, int& y) const {
  const double scale = mercPerPx(view);
  // Far off the screen is enough for a marker of another area.
  const auto px = [scale](const double merc) { return static_cast<int>(std::clamp(merc / scale, -10000.0, 10000.0)); };
  x = px(mercX - view.mercX);
  y = -px(mercY - view.mercY);
}

Rect OfflineMapActivity::areaOf(const View& other, const View& view) const {
  int x = 0;
  int y = 0;
  offsetOf(other.mercX, other.mercY, view, x, y);
  const Rect area = mapArea();
  const double scale = mercPerPx(other) / mercPerPx(view);
  const int width = static_cast<int>(area.width * scale);
  const int height = static_cast<int>(area.height * scale);
  return Rect(area.x + (area.width - width) / 2 + x, area.y + (area.height - height) / 2 + y, width, height);
}

Rect OfflineMapActivity::markerRect(const MapMarker& marker, const View& view) const {
  double mercX = 0.0;
  double mercY = 0.0;
  MapProjection::lonLatToMerc(marker.lat, marker.lon, mercX, mercY);
  int x = 0;
  int y = 0;
  offsetOf(mercX, mercY, view, x, y);
  const Rect area = mapArea();
  const int size = designToLogical(renderer, MARKER_SIZE);
  return Rect(area.x + area.width / 2 + x - size / 2, area.y + area.height / 2 + y - size / 2, size, size);
}

bool OfflineMapActivity::selectAt(const int x, const int y) {
  const int reach = designToLogical(renderer, TOUCH) / 2;
  MapPlaceSource::Id nearest;
  int marker = -1;
  {
    // The render task has the engine otherwise. What counts is the map on the screen.
    RenderLock lock(*this);
    const int margin = std::max(0, reach - designToLogical(renderer, MARKER_SIZE) / 2);
    for (size_t i = 0; i < markers_.size() && marker < 0; ++i) {
      if (static_cast<int>(i) == selectedMarker_) continue;
      const Rect r = markerRect(markers_[i], drawnView_);
      if (contains(Rect(r.x - margin, r.y - margin, r.width + 2 * margin, r.height + 2 * margin), x, y)) {
        marker = static_cast<int>(i);
      }
    }
    if (marker < 0) {
      const auto distance = [](const int64_t dx, const int64_t dy) { return dx * dx + dy * dy; };
      const Rect finger = toPanel(Rect(x, y, reach, 0));
      const MapDrawnMarks::Mark* mark = nullptr;
      int64_t best = distance(finger.width, 0) + 1;
      const MapDrawnMarks& drawn = engine_->labels.drawn;
      for (int i = 0; i < drawn.count; ++i) {
        const int64_t d = distance(drawn.marks[i].x - finger.x, drawn.marks[i].y - finger.y);
        if (d >= best) continue;
        best = d;
        mark = &drawn.marks[i];
      }
      if (mark == nullptr) return false;
      // One symbol can stand for several places: the nearest one of its kind.
      MapPlaceSource& places = engine_->places;
      MapPointRef point;
      best = INT64_MAX;
      places.begin(engine_->shownPlaces);
      if (!places.beginMapPoints()) return false;
      while (places.nextMapPoint(point)) {
        if (point.kind != mark->kind || point.category != mark->category) continue;
        const int64_t d = distance(point.x - mark->x, point.y - mark->y);
        if (d >= best) continue;
        best = d;
        nearest = places.lastPlace();
      }
    }
  }
  if (marker >= 0) {
    selectMarker(marker);
  } else if (!nearest.valid() || !selectPlace(nearest)) {
    return false;
  }
  showSelection();
  openDetails();
  return true;
}

void OfflineMapActivity::selectMarker(const int index) {
  RenderLock lock(*this);
  place_.reset();
  selectedMarker_ = index;
  contentChanged_ = true;
}

bool OfflineMapActivity::selectPlace(const MapPlaceSource::Id& id) {
  RenderLock lock(*this);
  MapPlaceSource::Place place;
  if (!engine_->places.read(MapRegions::ROOT, id, place)) {
    LOG_ERR("MAP", "Could not read a place");
    return false;
  }
  place_ = std::move(place);
  selectedMarker_ = -1;
  contentChanged_ = true;
  return true;
}

void OfflineMapActivity::clearSelection() {
  if (!selected()) return;
  {
    RenderLock lock(*this);
    place_.reset();
    selectedMarker_ = -1;
    contentChanged_ = true;
  }
  requestUpdate();
}

// Moves the map when the name bar would cover the pin.
void OfflineMapActivity::showSelection() {
  View view = currentView();
  double mercX = 0.0;
  double mercY = 0.0;
  selectionMerc(mercX, mercY);
  int x = 0;
  int y = 0;
  offsetOf(mercX, mercY, view, x, y);
  const Rect bar = nameBar();
  const int lowest = bar.y + bar.height + designToLogical(renderer, PIN_SIZE + EDGE) - mapArea().height / 2;
  if (y < lowest) {
    view.mercY += (lowest - y) * mercPerPx(view);
    moveTo(view);
  }
  requestUpdate();
}

void OfflineMapActivity::selectionMerc(double& mercX, double& mercY) const {
  if (place_) {
    mercX = place_->mercX;
    mercY = place_->mercY;
  } else if (selectedMarker_ >= 0) {
    MapProjection::lonLatToMerc(markers_[selectedMarker_].lat, markers_[selectedMarker_].lon, mercX, mercY);
  }
}

std::string OfflineMapActivity::selectionTitle() const {
  if (selectedMarker_ >= 0) return markers_[selectedMarker_].name;
  if (!place_) return {};
  if (!place_->name.empty()) return place_->name;
  std::string key;
  std::string value;
  for (size_t at = 0; nextDetail(place_->details, at, key, value);) {
    if (key == "type") return value;
  }
  return I18N.get(kindName(*place_));
}

OfflineMapActivity::View OfflineMapActivity::shownView() const {
  View view = currentView();
  if (!detailsOpen()) return view;
  selectionMerc(view.mercX, view.mercY);
  const Rect bar = nameBar();
  // The pin stands above its place, so the two together go in the middle.
  const int middle = (bar.y + bar.height + menu_.top() + designToLogical(renderer, PIN_SIZE)) / 2;
  view.mercY -= (mapArea().height / 2 - middle) * mercPerPx(view);
  return view;
}

Rect OfflineMapActivity::nameBar() const {
  const int top = UITheme::getMetrics().topPadding + GUI.libraryHeaderHeight(renderer);
  return Rect(0, top, renderer.getScreenWidth(), readerSubHeaderHeight(renderer));
}

Rect OfflineMapActivity::detailsButton() const {
  const Rect bar = nameBar();
  const int size = designToLogical(renderer, 40);  // the 24 px icon in it ends at the 16 px padding
  return Rect(bar.x + bar.width - designToLogical(renderer, 8) - size, bar.y, size, size);
}

// The icon strip, the back arrow and the details, also while the details are open. True when the tap was up there.
bool OfflineMapActivity::tapNameBar(const int x, const int y) {
  const Rect bar = nameBar();
  if (y >= bar.y + bar.height) return false;
  Theme::LibraryHeaderLayout strip;
  {
    RenderLock lock(*this);
    strip = stripHits_;
  }
  navstrip::Place place;
  if (strip.placeAt(x, y, place)) {
    if (place == navstrip::Place::Map) return true;
    haptic_feedback::touchAction();
    menu_.leaveFor(place);
    return true;
  }
  const bool back = contains(readerBackRect(renderer, bar), x, y);
  if (!back && (detailsOpen() || !contains(detailsButton(), x, y))) return true;
  haptic_feedback::touchAction();
  if (back) {
    menu_.close();
    clearSelection();
  } else {
    openDetails();
  }
  return true;
}

Rect OfflineMapActivity::toPanel(const Rect& rect) const {
  const float scale = renderer.uiScale();
  const auto px = [scale](const int v) { return static_cast<int>(std::lround(v * scale)); };
  const int x = px(rect.x);
  const int y = px(rect.y);
  return Rect(x, y, px(rect.x + rect.width) - x, px(rect.y + rect.height) - y);
}

MapViewport::TileRange OfflineMapActivity::project(const View& view, MapProjection& projection) const {
  double lat = 0.0;
  double lon = 0.0;
  MapProjection::mercToLonLat(view.mercX, view.mercY, lat, lon);
  const Rect area = toPanel(mapArea());
  projection.reset(lat, lon, static_cast<int16_t>(area.x + area.width / 2),
                   static_cast<int16_t>(area.y + area.height / 2), 0,
                   MapZoom::mercPerPx(view.step, lat) / renderer.uiScale());
  return MapViewport::tileRangeFor(projection, MapViewport::zoomStepAt(MapZoom::at(view.step).rung).z,
                                   area.x + area.width, area.y + area.height);
}

void OfflineMapActivity::drawMap(const View& view) {
  Engine& e = *engine_;
  const Rect area = toPanel(mapArea());
  const MapViewport::TileRange range = project(view, e.projection);
  const MapZoom::Level& zoom = MapZoom::at(view.step);
  e.style = scaleMapStyle(mapStyleFor(MAP_LOOK, zoom.rung), renderer.uiScale());
  widenMapRoads(e.style, zoom.lineScale);
  // The style allows for a rider's glance at a small screen; this one is for reading.
  if (e.style.roadLabelMax > 0) e.style.roadLabelMax = MAX_STREET_NAMES;

  // What is drawn over the map, so that no name ends under it.
  Rect kept[3];
  int keptCount = 0;
  if (detailsOpen()) {
    kept[keptCount++] =
        toPanel(Rect(0, menu_.top(), renderer.getScreenWidth(), renderer.getScreenHeight() - menu_.top()));
  } else {
    kept[keptCount++] = toPanel(scaleRect());
  }
  if (selected()) {
    kept[keptCount++] = toPanel(Rect(0, 0, renderer.getScreenWidth(), nameBar().y + nameBar().height));
    kept[keptCount++] = toPanel(pinRect(view));
  }

  const GfxRenderer::PhysicalScope physical(renderer);
  MapCanvas canvas(renderer, area, e.text);
  for (int i = 0; i < keptCount; ++i) canvas.reserve(kept[i]);

  MapViewState state;
  state.markerX = static_cast<int16_t>(area.x + area.width / 2);
  state.markerY = static_cast<int16_t>(area.y + area.height / 2);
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
  config.rejectMarginPx = mapStyleMaxStrokePx(e.style);

  const MapPlaceLevels::Shown shown = MapPlaceLevels::at(view.step);
  MapPlaceSource::Config places;
  places.rootDir = MapRegions::ROOT;
  places.screenWidth = config.screenWidth;
  places.screenHeight = config.screenHeight;
  places.marginPx = MapPointMarks::reachPx(e.style);
  places.safetyCategories = shown.categories;
  places.safetyRankMax = shown.rankMax;
  if (e.style.pointsLandmarkEnabled) {
    places.landmarkCategories = (1u << kLandmarkCategoryCount) - 2;  // all but Unknown
    places.landmarkRankMax = e.style.pointLandmarkRankMax;
    places.landmarkNames = e.style.pointLabelPx > 0;
  }
  if (place_) places.leaveOut = place_->id;
  e.shownPlaces = places;
  e.places.begin(places);

  // A layer's checksum is only known to be wrong once its geometry has been drawn. Draw again without it.
  for (int attempt = 0; attempt < 2; ++attempt) {
    renderer.fillRect(area.x, area.y, area.width, area.height, false);
    e.source.begin(config);
    MapRenderer::render(canvas, e.source, state, e.style, nullptr, nullptr, nullptr, &e.labels, &e.places);
    if (e.source.corruptLayers() == 0) break;
    LOG_ERR("MAP", "%u damaged map layers", static_cast<unsigned>(e.source.corruptLayers()));
    config.knownBadLayers = e.source.failedLayerMask();
  }
  if (e.places.damagedParts() > 0) {
    LOG_ERR("MAP", "%u damaged parts of place files", static_cast<unsigned>(e.places.damagedParts()));
  }
  // Hatched: nothing on the card for this square.
  const uint32_t missing = e.source.unavailableMask();
  for (uint32_t i = 0; i < std::min(range.count(), MapViewport::kMaxTiles); ++i) {
    if ((missing & (1u << i)) != 0) MapHatch::drawTile(canvas, e.projection, range.z, range.colAt(i), range.rowAt(i));
  }
}

void OfflineMapActivity::drawMarkers(const View& view) const {
  const Rect area = mapArea();
  const int border = designToLogical(renderer, 2);
  const int radius = designToLogical(renderer, 5);
  const int dot = designToLogical(renderer, MARKER_DOT);
  // Backwards, so that the one a tap finds first is on top.
  for (int i = static_cast<int>(markers_.size()) - 1; i >= 0; --i) {
    const Rect r = markerRect(markers_[i], view);
    if (i == selectedMarker_ || r.x + r.width < area.x || r.x > area.x + area.width || r.y + r.height < area.y ||
        r.y > area.y + area.height) {
      continue;
    }
    // A white edge sets it apart from the map.
    renderer.fillRoundedRect(r.x - border, r.y - border, r.width + 2 * border, r.height + 2 * border, radius + border,
                             Color::White);
    renderer.fillRoundedRect(r.x, r.y, r.width, r.height, radius, Color::Black);
    renderer.fillRoundedRect(r.x + (r.width - dot) / 2, r.y + (r.height - dot) / 2, dot, dot, dot / 2, Color::White);
  }
}

// The teardrop of the selected place or marker, with its point on the place.
Rect OfflineMapActivity::pinRect(const View& view) const {
  double mercX = 0.0;
  double mercY = 0.0;
  selectionMerc(mercX, mercY);
  int x = 0;
  int y = 0;
  offsetOf(mercX, mercY, view, x, y);
  const Rect area = mapArea();
  const int size = designToLogical(renderer, PIN_SIZE);
  return Rect(area.x + area.width / 2 + x - size / 2, area.y + area.height / 2 + y - size * PIN_POINT / PIN_ART, size,
              size);
}

// The teardrop, with the place's sign in it.
void OfflineMapActivity::drawPin(const View& view) const {
  const Rect area = mapArea();
  const Rect pin = pinRect(view);
  if (pin.x + pin.width < area.x || pin.x > area.x + area.width || pin.y + pin.height < area.y ||
      pin.y > area.y + area.height) {
    return;
  }
  const int border = designToLogical(renderer, 2);
  const auto art = [&](const int dx, const int dy, const bool black) {
    drawMaskIcon(renderer, icon_k_map.ink, UI_ICON_SRC, UI_ICON_SRC, true, pin.x + dx, pin.y + dy, pin.width,
                 pin.height, black);
  };
  // A white edge sets the pin apart from the map.
  for (int dx = -border; dx <= border; dx += border) {
    for (int dy = -border; dy <= border; dy += border) art(dx, dy, false);
  }
  const int hole = pin.width * PIN_HOLE / PIN_ART;
  const int holeY = pin.y + pin.height * PIN_HOLE_Y / PIN_ART;
  const freeink::Icon* symbol =
      place_ && place_->kind == MapPointKind::Safety ? MapPointMarks::symbolOf(place_->category) : nullptr;
  renderer.fillRoundedRect(pin.x + (pin.width - hole) / 2, holeY - hole / 2, hole, hole, hole / 2,
                           symbol ? Color::Black : Color::White);
  art(0, 0, true);
  if (!symbol) return;
  // The symbol is a black circle with a white sign: its circle goes into the pin's black.
  const Rect middle = toPanel(Rect(pin.x + pin.width / 2, holeY, 0, 0));
  const GfxRenderer::PhysicalScope physical(renderer);
  const int left = middle.x - symbol->w / 2;
  const int top = middle.y - symbol->h / 2;
  renderer.fillRoundedRect(left + 2, top + 2, symbol->w - 4, symbol->h - 4, symbol->w / 2 - 2, Color::White);
  drawMaskIcon(renderer, symbol->bits, symbol->w, symbol->h, true, left, top, symbol->w, symbol->h);
}

void OfflineMapActivity::drawNameBar() {
  const auto& metrics = UITheme::getMetrics();
  const Rect bar = nameBar();
  const Rect info = detailsButton();
  renderer.fillRect(0, 0, bar.width, bar.y + bar.height, false);
  GUI.drawLibraryHeader(renderer, Rect{0, metrics.topPadding, bar.width, GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/false, navstrip::Place::Map, stripHits_);
  const Rect back = readerBackRect(renderer, bar);
  const int gap = designToLogical(renderer, 12);
  const int right = detailsOpen() ? bar.x + bar.width : info.x;
  const std::string title = renderer.truncatedText(UI_12_FONT_ID, selectionTitle().c_str(),
                                                   right - (back.x + back.width) - gap, EpdFontFamily::BOLD);
  readerSubHeader(renderer, bar, title.c_str());
  if (detailsOpen()) return;
  const int icon = designToLogical(renderer, INFO_ICON);
  drawMaskArt(renderer, icon_k_info, UI_ICON_SRC, info.x + (info.width - icon) / 2, info.y + (info.height - icon) / 2,
              icon);
}

void OfflineMapActivity::drawZoomBar(const int step) const {
  const Theme::ControlCenterLayout bar = zoomBar();
  const Rect& track = bar.track[0];
  const int width = renderer.getScreenWidth();
  renderer.fillRect(0, track.y, width, renderer.getScreenHeight() - track.y, false);
  themeDottedHLine(renderer, 0, track.y, width, std::max(1, designToLogical(renderer, 1)));
  const int icon = designToLogical(renderer, ZOOM_ICON);
  const auto sign = [&](const MaskArt& art, const Rect& r) {
    drawMaskArt(renderer, art, CC_ICON_SRC, r.x + (r.width - icon) / 2, r.y + (r.height - icon) / 2, icon);
  };
  sign(icon_cc_minus, bar.minus[0]);
  sign(icon_cc_plus, bar.plus[0]);
  char percent[8];
  snprintf(percent, sizeof(percent), "%d%%", zoomPermille(step) / 10);
  themeSlider(renderer, themeSliderTrack(renderer, track), UI_10_FONT_ID, tr(STR_ZOOM), percent, zoomPermille(step));
}

void OfflineMapActivity::drawScale(const View& view) const {
  const Rect scale = scaleRect();
  const int pad = designToLogical(renderer, 4);
  const double metresPerPx = MapZoom::at(view.step).mpp;  // per logical pixel
  const int metres = niceDistance(designToLogical(renderer, SCALE_MAX_WIDTH) * metresPerPx);
  const int bar = static_cast<int>(std::lround(metres / metresPerPx));
  char text[16];
  if (metres >= 1000) {
    snprintf(text, sizeof(text), "%d km", metres / 1000);
  } else {
    snprintf(text, sizeof(text), "%d m", metres);
  }
  renderer.fillRect(scale.x, scale.y, std::max(bar, renderer.getTextWidth(UI_CAPTION_FONT_ID, text)) + 2 * pad,
                    scale.height, false);
  renderer.drawText(UI_CAPTION_FONT_ID, scale.x + pad, scale.y + pad / 2, text);
  const int line = std::max(1, designToLogical(renderer, 2));
  const int y = scale.y + scale.height - pad;
  renderer.fillRect(scale.x + pad, y - line, bar, line);
  renderer.fillRect(scale.x + pad, y - 2 * pad, line, 2 * pad);
  renderer.fillRect(scale.x + pad + bar - line, y - 2 * pad, line, 2 * pad);
}

void OfflineMapActivity::render(RenderLock&&) {
  if (engine_) {
    const View view = shownView();  // before the drag, see loop()
    MapDragMark& mark = engine_->drag;
    const uint32_t arrow = mark.releasedDrag();
    const bool unchanged = view == drawnView_ && !contentChanged_;
    if (mark.wanted() && mapInFrame_ && frameVisit_ == activityManager.visit() && !menu_.isOpen()) {
      if (mark.draw(renderer)) {
        renderer.displayBufferQuick();
      } else {
        mark.turn(renderer);
      }
      if (unchanged) return;
    }
    const bool marked = mark.drawn();
    const bool mapStays = mark.erase(renderer, /*restore=*/unchanged) && unchanged;
    const bool dragged = zoomDragged_.exchange(false) && mapInFrame_ && frameVisit_ == activityManager.visit();
    if ((marked || dragged) && mapStays && !menu_.isOpen()) {
      renderer.displayBuffer();  // not a quick one: that leaves the grays under the mark white
      return;
    }
    const View before = drawnView_;
    const bool zoomed =
        view.step != before.step && mapInFrame_ && frameVisit_ == activityManager.visit() && !menu_.isOpen();
    if (!menu_.pageReady(mapStays)) {
      if (zoomed && !dragged) {  // after a drag, the filled line stays until the map is there
        drawZoomBar(view.step);  // at once, as the map takes longer
        renderer.displayBufferQuick();
      }
      const unsigned long start = millis();
      renderer.clearScreen();
      drawMap(view);
      drawMarkers(view);
      if (selected()) drawPin(view);
      if (!detailsOpen()) drawScale(view);
      drawZoomBar(view.step);
      if (selected()) drawNameBar();
      drawnView_ = view;
      contentChanged_ = false;
      LOG_INF("MAP", "Drew zoom step %d from %u tiles (%u missing) and %u places in %lu ms", view.step,
              static_cast<unsigned>(engine_->source.tilesOpened()),
              static_cast<unsigned>(engine_->source.tilesUnavailable()),
              static_cast<unsigned>(engine_->places.placesEmitted()), millis() - start);
    }
    menu_.finishFrame();
    mapInFrame_ = !menu_.isOpen();
    frameVisit_ = activityManager.visit();
    // The arrow has done its work, and the circle around its end stays for a moment. A drag that began while the map was drawn goes on over the new one.
    mark.finish(arrow);
    if (zoomed && view.step > before.step) {
      const Rect old = areaOf(before, view);
      mark.frame(old.x, old.y, old.x + old.width, old.y + old.height);
    } else if (zoomed) {
      int x = 0;
      int y = 0;
      offsetOf(before.mercX, before.mercY, view, x, y);
      const Rect area = mapArea();
      const int middleX = area.x + area.width / 2;
      const int middleY = area.y + area.height / 2;
      mark.grow(middleX, middleY, middleX + x, middleY + y, static_cast<float>(mercPerPx(before) / mercPerPx(view)),
                area.y + area.height);
    }
    mark.forgetPinch();
    if (mapInFrame_) mark.draw(renderer);
    menu_.show();
    return;
  }

  renderer.clearScreen();
  const auto& metrics = UITheme::getMetrics();
  GUI.drawLibraryHeader(renderer,
                        Rect{0, metrics.topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/true, navstrip::Place::Map, stripHits_);
  if (regions_.empty()) {
    drawMessageScreen(renderer, MessageIcon::SdCard, tr(STR_MAPS_EMPTY), tr(STR_MAPS_EMPTY_BODY), nullptr, true);
  } else {
    drawMessageScreen(renderer, MessageIcon::Error, tr(STR_MEMORY_ERROR), nullptr, nullptr, true);
  }
  renderer.displayBuffer();
}
