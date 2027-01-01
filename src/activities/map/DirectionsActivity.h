#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "MapPainter.h"
#include "activities/Activity.h"
#include "directions/RouteFile.h"

struct PackedMask;

// One way to a place, turn by turn: the next turn over a map that is turned so that the way goes up, the whole way on
// the map, or all turns as a list. At the right of each the way is a slider that runs down, with a dot for every turn
// and the knob on the next one. The check at the foot crosses that one off. The slider, its arrows and the rows also
// show the others, which crosses nothing off: the check is then an arrow back to the next turn.
class DirectionsActivity final : public Activity {
 public:
  DirectionsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string file)
      : Activity("Directions", renderer, mappedInput), file_(std::move(file)) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  navstrip::Place place() const override { return navstrip::Place::Map; }
  bool handleHomeGesture() override;
  std::string contentTitle() const override;
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;

 private:
  enum class Look : uint8_t { Turn, Way, List };
  // The way as the map draws it.
  class Line;

  int count() const { return static_cast<int>(trip_.steps.size()); }
  int next() const;     // the first one that is not crossed off, or the last one
  int shown() const;    // the one the knob is on
  bool away() const { return shown_ >= 0 && shown_ != next(); }
  bool finished() const { return done_ >= count(); }
  int page() const;
  int pages() const;

  void leave();
  void show(Look look);
  void showStep(int step);  // also the page it is on
  void setDone(int done);
  void press();  // the check
  void turnPage(int by);
  void tap(int x, int y);
  bool dragSlider();

  // Logical px.
  int lineX() const;
  Rect track() const;
  int trackY(double along) const;
  int nearest(int y) const;  // the step at a height of the slider
  Rect sliderTouch() const;
  Rect arrowCell(bool down) const;
  Rect footCell(int column) const;  // of the three looks, and then the check
  Rect rowCell(int row) const;
  Rect mapArea() const;

  // What a step says.
  const PackedMask& icon(const directions::Step& step) const;
  std::string words(const directions::Step& step) const;  // "Left on State Street"
  std::string title(const directions::Step& step) const;  // "State Street"
  std::string then(int step) const;
  std::string toGo() const;
  std::string heading() const;

  void drawIcon(const PackedMask& mask, int middleX, int middleY, int size) const;
  void drawBar();
  void drawSlider();
  void drawLabels();
  void drawRows();
  void drawFoot();
  void drawMap();
  MapPainter::View view(int& anchorX, int& anchorY) const;

  const std::string file_;
  directions::Trip trip_;
  bool good_ = false;
  std::unique_ptr<MapPainter> map_;
  int done_ = 0;    // crossed off
  int shown_ = -1;  // looked at; -1: the next one
  int page_ = -1;   // of the list; -1: the one the shown step is on
  Look look_ = Look::Turn;

  bool dragging_ = false;
  int dragged_ = 0;
  uint32_t mapVisit_ = 0;  // render task: the map of this screen visit is in the frame
};
