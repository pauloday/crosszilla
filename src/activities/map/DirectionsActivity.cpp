#include "DirectionsActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "HapticFeedback.h"
#include "MapZoom.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "activities/ActivityManager.h"
#include "components/DragLine.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "components/icons/turnIcons.h"
#include "components/icons/uiIcons.h"
#include "directions/SavedTrips.h"
#include "fontIds.h"
#include "util/Distance.h"

using directions::Mode;
using directions::Point;
using directions::Step;
using directions::Turn;

namespace {
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr auto REGULAR = EpdFontFamily::REGULAR;
constexpr int LARGE_FONT = UI_LENGTH_FONT_ID;
constexpr int ROAD_FONT = UI_12_FONT_ID;  // and where that is too wide the next
constexpr int ROW_FONT = UI_HEADING_FONT_ID;
constexpr int SMALL_FONT = UI_10_FONT_ID;

// Design px.
constexpr int BAR = 104;  // over the map
constexpr int BAR_ICON = 46;
constexpr int BAR_ICON_X = 36;
constexpr int BAR_TEXT = 74;
constexpr int SIDE = 15;
constexpr int FOOT = 552;
constexpr int FOOT_ICON = 24;
constexpr int CHECK = 40;
constexpr int LOOKS = 3;          // the icons of the foot
constexpr int CHECK_COLUMN = 4;   // the check takes this column of the icon strip and the one after it
constexpr int SLIDER_TOP = 142;
constexpr int SLIDER_BOTTOM = 516;
constexpr int ARROW_GAP = 20;
constexpr int ARROW = 22;
constexpr int SLIDER_COLUMN = 5;  // of the icon strip, over the map
constexpr int LIST_COLUMN = 4;    // and in the list, where the distances are at its right
constexpr int DOT_LINE = 2;       // around the dot of a turn to come
constexpr int STUB = 22;
constexpr int STUB_WIDTH = 4;
constexpr int LABEL_GAP = 16;
constexpr int LABEL_ROOM = 16;
constexpr int DRAG_LEAST = 12;
constexpr int ROWS_TOP = 114;
constexpr int ROWS = 7;
constexpr int ROW = 62;
constexpr int ROW_ICON_X = 26;
constexpr int ROW_TEXT = 48;
constexpr int ROW_TEXT_END = 224;
constexpr int ROW_TITLE_Y = 22;
constexpr int ROW_DETAIL_Y = 44;
constexpr int TURN_Y = 330;    // the turn on the map
constexpr int TURN_RING = 25;       // around it
constexpr int TURN_RING_LINE = 4;
constexpr int WAY_MARGIN = 24;
constexpr int PIN = 42;

// Of the map of one turn: as close as shows the way to it, within these.
constexpr int CLOSEST = 1;
constexpr int WIDEST = 3;
// The way to a turn is what counts for up, and not the last bend of it.
constexpr double APPROACH = 60.0;  // metres

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

std::string format(const char* const pattern, const char* const a, const char* const b = "") {
  char text[192];
  snprintf(text, sizeof(text), pattern, a, b);
  return text;
}

// "2:33", as the clock has it.
std::string timeText(const int minutes) {
  char text[16];
  snprintf(text, sizeof(text), "%d:%02d", (minutes / 60 + 11) % 12 + 1, minutes % 60);
  return text;
}

std::string distanceText(const double metres) {
  char text[24];
  distance::format(text, sizeof(text), metres);
  return text;
}

std::string lengthText(const int seconds) {
  char text[24];
  distance::formatTime(text, sizeof(text), seconds);
  return text;
}

std::string number(const char* const pattern, const int value, const char* const more = "") {
  char text[96];
  snprintf(text, sizeof(text), pattern, value, more);
  return text;
}

const char* turnWords(const Turn turn) {
  switch (turn) {
    case Turn::Start:
      return tr(STR_TURN_START);
    case Turn::Straight:
      return tr(STR_TURN_STRAIGHT);
    case Turn::Left:
      return tr(STR_TURN_LEFT);
    case Turn::Right:
      return tr(STR_TURN_RIGHT);
    case Turn::SlightLeft:
      return tr(STR_TURN_SLIGHT_LEFT);
    case Turn::SlightRight:
      return tr(STR_TURN_SLIGHT_RIGHT);
    case Turn::SharpLeft:
      return tr(STR_TURN_SHARP_LEFT);
    case Turn::SharpRight:
      return tr(STR_TURN_SHARP_RIGHT);
    case Turn::KeepLeft:
      return tr(STR_TURN_KEEP_LEFT);
    case Turn::KeepRight:
      return tr(STR_TURN_KEEP_RIGHT);
    case Turn::Back:
      return tr(STR_TURN_BACK);
    case Turn::Merge:
      return tr(STR_TURN_MERGE);
    case Turn::ExitLeft:
      return tr(STR_TURN_EXIT_LEFT);
    case Turn::ExitRight:
      return tr(STR_TURN_EXIT_RIGHT);
    case Turn::Roundabout:
      return tr(STR_TURN_ROUNDABOUT);
    case Turn::Stairs:
      return tr(STR_TURN_STAIRS);
    case Turn::Elevator:
      return tr(STR_TURN_ELEVATOR);
    case Turn::Board:
      return tr(STR_TURN_BOARD);
    case Turn::GetOff:
      return tr(STR_TURN_GET_OFF);
    case Turn::Arrive:
      return tr(STR_TURN_ARRIVE);
    case Turn::None:
      break;
  }
  return "";
}

// In the middle of a sentence.
std::string lowered(std::string text) {
  if (!text.empty() && text[0] >= 'A' && text[0] <= 'Z') text[0] += 'a' - 'A';
  return text;
}

double mercOf(const int32_t tenths) { return tenths / 10.0; }
}  // namespace

// Solid from the last turn crossed off, as that is the way one is on, and dots before it.
class DirectionsActivity::Line final : public IMapRouteSource {
 public:
  Line(const directions::Trip& trip, const int next, const MapProjection& projection)
      : points_(trip.points), projection_(projection) {
    if (next > 1) turn_ = trip.steps[next - 1].first;
  }
  bool beginRoute() override { return begin(turn_, points_.size()); }
  bool beginPassed() override { return begin(0, std::min(turn_ + 1, points_.size())); }
  bool nextRoutePoint(int32_t& x, int32_t& y) override {
    if (at_ >= end_) return false;
    projection_.projectMercWide(mercOf(points_[at_].x), mercOf(points_[at_].y), x, y);
    ++at_;
    return true;
  }

 private:
  bool begin(const size_t from, const size_t to) {
    at_ = from;
    end_ = to;
    return to > from + 1;
  }
  const std::vector<Point>& points_;
  const MapProjection& projection_;
  size_t turn_ = 0;
  size_t at_ = 0;
  size_t end_ = 0;
};

void DirectionsActivity::onEnter() {
  Activity::onEnter();
  good_ = directions::open(file_, trip_, done_);
  if (good_ && trip_.hasMap()) {
    map_ = makeUniqueNoThrow<MapPainter>();
    if (!map_) LOG_ERR("DIR", "OOM: map (%u bytes)", static_cast<unsigned>(sizeof(MapPainter)));
  }
  if (!map_) look_ = Look::List;
  requestUpdate();
}

void DirectionsActivity::onExit() {
  map_.reset();
  Activity::onExit();
}

void DirectionsActivity::saveState(const JsonObject state) const {
  state["look"] = static_cast<int>(look_);
  state["shown"] = shown_;
}

bool DirectionsActivity::restoreState(const JsonObjectConst state) {
  if (!good_) return false;
  RenderLock lock(*this);
  const int look = state["look"] | 0;
  if (map_ && look >= 0 && look <= static_cast<int>(Look::List)) look_ = static_cast<Look>(look);
  const int shown = state["shown"] | -1;
  shown_ = shown < count() ? shown : -1;
  return true;
}

std::string DirectionsActivity::contentTitle() const { return good_ ? heading() : std::string(); }

int DirectionsActivity::next() const { return std::min(done_, count() - 1); }

int DirectionsActivity::shown() const { return shown_ >= 0 ? shown_ : next(); }

int DirectionsActivity::pages() const { return (count() + ROWS - 1) / ROWS; }

int DirectionsActivity::page() const { return page_ >= 0 ? page_ : shown() / ROWS; }

// --- input ---

void DirectionsActivity::leave() { finish(); }

bool DirectionsActivity::handleHomeGesture() {
  if (!map_) return false;
  show(look_ == Look::List ? Look::Turn : Look::List);
  return true;
}

void DirectionsActivity::show(const Look look) {
  if (look == look_) return;
  RenderLock lock(*this);
  look_ = look;
  page_ = -1;
  requestUpdate();
}

void DirectionsActivity::showStep(const int step) {
  RenderLock lock(*this);
  const int to = std::clamp(step, 0, count() - 1);
  shown_ = to == next() ? -1 : to;
  page_ = -1;
  requestUpdate();
}

void DirectionsActivity::setDone(const int done) {
  {
    RenderLock lock(*this);
    done_ = std::clamp(done, 0, count());
    shown_ = -1;
    page_ = -1;
  }
  directions::setDone(done_);
  requestUpdate();
}

void DirectionsActivity::press() {
  if (away()) {
    showStep(next());
  } else if (!finished()) {
    setDone(done_ + 1);
  }
}

void DirectionsActivity::turnPage(const int by) {
  const int to = std::clamp(page() + by, 0, pages() - 1);
  if (to == page()) return;
  RenderLock lock(*this);
  page_ = to;
  requestUpdate();
}

void DirectionsActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    leave();
    return;
  }
  if (!good_) return;
  if (mappedInput.wasPressed(MappedInputManager::Button::NavNext)) {
    press();
    return;
  }
  if (mappedInput.wasPressed(MappedInputManager::Button::NavPrevious)) {
    if (away()) {
      press();
    } else if (done_ > 0) {
      setDone(done_ - 1);
    }
    return;
  }
  if (dragSlider()) return;
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    tap(x, y);
    return;
  }
  if (look_ != Look::List) return;
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Left) turnPage(1);
  if (swipe == MappedInputManager::SwipeDir::Down || swipe == MappedInputManager::SwipeDir::Right) turnPage(-1);
}

bool DirectionsActivity::dragSlider() {
  int x = 0;
  int y = 0;
  const auto follow = [&] {
    dragged_ = nearest(y);
    dragline::moveTo(static_cast<int>(trip_.along(dragged_) * 1000));
  };
  if (dragging_) {
    if (mappedInput.isScreenTouchHeld(x, y)) {
      follow();
      return true;
    }
    dragging_ = false;
    showStep(dragged_);
    return true;
  }
  if (!mappedInput.wasScreenTouchPressed(x, y) || !contains(sliderTouch(), x, y)) return false;
  haptic_feedback::touchAction();
  dragline::begin(renderer, track(), static_cast<int>(trip_.along(shown()) * 1000));
  follow();
  dragging_ = true;
  return true;
}

void DirectionsActivity::tap(const int x, const int y) {
  for (int i = 0; i <= LOOKS; ++i) {
    if (!contains(footCell(i), x, y)) continue;
    if (i == LOOKS) {
      haptic_feedback::touchAction();
      press();
    } else if (map_) {
      haptic_feedback::touchAction();
      // The whole way is a look at the map too: its icon goes there and back.
      constexpr Look LOOK[LOOKS] = {Look::Turn, Look::List, Look::Way};
      show(LOOK[i] == look_ && look_ == Look::Way ? Look::Turn : LOOK[i]);
    }
    return;
  }
  for (const bool down : {false, true}) {
    if (!contains(arrowCell(down), x, y)) continue;
    haptic_feedback::touchAction();
    if (look_ == Look::List) {
      turnPage(down ? 1 : -1);
    } else {
      showStep(shown() + (down ? 1 : -1));
    }
    return;
  }
  if (look_ != Look::List) return;
  for (int row = 0; row < ROWS; ++row) {
    const int step = page() * ROWS + row;
    if (step >= count() || !contains(rowCell(row), x, y)) continue;
    haptic_feedback::touchAction();
    if (x < designToLogical(renderer, ROW_TEXT - 4) || !map_) {
      // The ones before it are behind one too.
      setDone(step < done_ ? step : step + 1);
    } else {
      showStep(step);
      show(Look::Turn);
    }
    return;
  }
}

// --- where it is ---

int DirectionsActivity::lineX() const {
  return stripIconX(renderer, look_ == Look::List ? LIST_COLUMN : SLIDER_COLUMN);
}

Rect DirectionsActivity::track() const {
  const int dot = designToLogical(renderer, DOT_SMALL);
  const int top = designToLogical(renderer, SLIDER_TOP);
  const int half = designToLogical(renderer, 26);
  return Rect(lineX() - half, top - dot / 2, 2 * half, designToLogical(renderer, SLIDER_BOTTOM) - top + dot);
}

int DirectionsActivity::trackY(const double along) const {
  const int top = designToLogical(renderer, SLIDER_TOP);
  return top + static_cast<int>(std::lround((designToLogical(renderer, SLIDER_BOTTOM) - top) * along));
}

int DirectionsActivity::nearest(const int y) const {
  int best = 0;
  for (int i = 1; i < count(); ++i) {
    if (std::abs(trackY(trip_.along(i)) - y) < std::abs(trackY(trip_.along(best)) - y)) best = i;
  }
  return best;
}

Rect DirectionsActivity::sliderTouch() const {
  const int left = stripColumnX(renderer, look_ == Look::List ? LIST_COLUMN : SLIDER_COLUMN);
  const int top = arrowCell(false).y + arrowCell(false).height;
  return Rect(left, top, renderer.getScreenWidth() - left, arrowCell(true).y - top);
}

Rect DirectionsActivity::arrowCell(const bool down) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int left = stripColumnX(renderer, look_ == Look::List ? LIST_COLUMN : SLIDER_COLUMN);
  const int width = stripColumnX(renderer, look_ == Look::List ? LIST_COLUMN + 1 : SLIDER_COLUMN + 1) - left;
  // They end where the line begins, so each reaches over the edge of what is beside it.
  const int height = D(40);
  return Rect(left, down ? D(FOOT) - height : D(SLIDER_TOP - 2) - height + D(4), width, height);
}

Rect DirectionsActivity::footCell(const int column) const {
  const int top = designToLogical(renderer, FOOT);
  const int left = stripColumnX(renderer, column == LOOKS ? CHECK_COLUMN : column);
  const int right = column == LOOKS ? renderer.getScreenWidth() : stripColumnX(renderer, column + 1);
  return Rect(left, top, right - left, renderer.getScreenHeight() - top);
}

Rect DirectionsActivity::rowCell(const int row) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  return Rect(0, D(ROWS_TOP + row * ROW), D(ROW_TEXT_END), D(ROW));
}

Rect DirectionsActivity::mapArea() const {
  const int top = designToLogical(renderer, BAR + 1);
  return Rect(0, top, stripColumnX(renderer, SLIDER_COLUMN), designToLogical(renderer, FOOT) - top);
}

// --- what a step says ---

const PackedMask& DirectionsActivity::icon(const Step& step) const {
  switch (step.turn) {
    case Turn::Left:
    case Turn::SharpLeft:
      return icon_turn_left;
    case Turn::Right:
    case Turn::SharpRight:
      return icon_turn_right;
    case Turn::SlightLeft:
    case Turn::KeepLeft:
    case Turn::ExitLeft:
      return icon_turn_slight_left;
    case Turn::SlightRight:
    case Turn::KeepRight:
    case Turn::ExitRight:
      return icon_turn_slight_right;
    case Turn::Back:
      return icon_turn_back;
    case Turn::Roundabout:
      return icon_turn_roundabout;
    case Turn::Board:
      return step.mode == Mode::Train ? icon_turn_train : step.mode == Mode::Ferry ? icon_turn_ferry : icon_turn_bus;
    case Turn::GetOff:
      return icon_turn_get_off;
    case Turn::Arrive:
      return icon_turn_arrive;
    case Turn::Straight:
    case Turn::Merge:
    case Turn::Stairs:
    case Turn::Elevator:
      return icon_turn_straight;
    case Turn::None:
    case Turn::Start:
      break;
  }
  return icon_turn_start;
}

std::string DirectionsActivity::words(const Step& step) const {
  if (step.turn == Turn::Board) {
    return step.toward.empty() ? step.text : format(tr(STR_DIRECTIONS_TOWARD_FORMAT), step.toward.c_str());
  }
  if (step.turn == Turn::GetOff && !step.place.empty()) return step.place;
  if (step.turn == Turn::Arrive && !trip_.to.empty()) return trip_.to;
  if (step.turn == Turn::None || step.road.empty()) return step.text.empty() ? turnWords(step.turn) : step.text;
  return format(tr(STR_DIRECTIONS_ON_FORMAT), turnWords(step.turn), step.road.c_str());
}

std::string DirectionsActivity::title(const Step& step) const {
  if (step.turn == Turn::Board && !step.route.empty()) {
    if (step.toward.empty()) return step.route;
    return format(tr(STR_DIRECTIONS_LINE_FORMAT), step.route.c_str(), step.toward.c_str());
  }
  return step.road.empty() || step.turn == Turn::Arrive ? words(step) : step.road;
}

// "Then right after 0.6 mi", for the line under a turn.
std::string DirectionsActivity::then(const int step) const {
  const Step& here = trip_.steps[step];
  if (here.turn == Turn::Board) {
    if (here.stops < 1) return {};
    if (here.off < 0) return number(tr(STR_DIRECTIONS_RIDE_FORMAT), here.stops);
    return number(tr(STR_DIRECTIONS_RIDE_OFF_FORMAT), here.stops, timeText(here.off).c_str());
  }
  if (step + 1 >= count()) return {};
  const Step& after = trip_.steps[step + 1];
  std::string what;
  if (after.turn == Turn::Board && !after.route.empty()) {
    what = after.at < 0 ? after.route
                        : format(tr(STR_DIRECTIONS_AT_FORMAT), after.route.c_str(), timeText(after.at).c_str());
    return format(tr(STR_DIRECTIONS_THEN_FORMAT), what.c_str());
  }
  // A start after a ride: "walk northeast".
  what = lowered(after.turn == Turn::Start && !after.text.empty() ? after.text : turnWords(after.turn));
  if (what.empty()) return {};
  if (here.metres < 0) return format(tr(STR_DIRECTIONS_THEN_FORMAT), what.c_str());
  return format(tr(STR_DIRECTIONS_THEN_AFTER_FORMAT), what.c_str(), distanceText(here.metres).c_str());
}

// From the turn crossed off last, which is what one knows of where one is.
std::string DirectionsActivity::toGo() const {
  if (finished()) return {};
  const Step& from = trip_.steps[std::max(0, done_ - 1)];
  const double metres = trip_.metres - from.metresTo;
  const double seconds = trip_.seconds - from.secondsTo;
  // A ride is not always as long as it says, or does not say it.
  const std::string far = metres > 0 && !trip_.rides ? distanceText(metres) : "";
  const std::string time = seconds > 0 ? lengthText(static_cast<int>(seconds)) : "";
  if (far.empty() && time.empty()) return {};
  return format(tr(STR_DIRECTIONS_LEFT_FORMAT),
                far.empty() || time.empty() ? (far + time).c_str()
                                            : format(tr(STR_DIRECTIONS_AND_FORMAT), far.c_str(), time.c_str()).c_str());
}

std::string DirectionsActivity::heading() const {
  return trip_.to.empty() ? trip_.name : format(tr(STR_DIRECTIONS_TO_FORMAT), trip_.to.c_str());
}

// --- drawing ---

void DirectionsActivity::drawIcon(const PackedMask& mask, const int middleX, const int middleY, const int size) const {
  const int s = designToLogical(renderer, size);
  drawPackedMask(renderer, mask, middleX - s / 2, middleY - s / 2, s, s);
}

// What to do at the shown turn, over the map.
void DirectionsActivity::drawBar() {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int width = renderer.getScreenWidth();
  const int room = width - D(BAR_TEXT) - D(SIDE);
  const int at = shown();
  const Step& step = trip_.steps[at];

  renderer.fillRect(0, 0, width, D(BAR), false);
  drawIcon(icon(step), D(BAR_ICON_X), D(40), BAR_ICON);

  std::string large;
  if (step.turn == Turn::Board && !step.route.empty()) {
    large = step.at < 0 ? step.route
                        : format(tr(STR_DIRECTIONS_AT_FORMAT), step.route.c_str(), timeText(step.at).c_str());
  } else if (step.turn == Turn::GetOff) {
    large = step.at < 0 ? turnWords(step.turn)
                        : format(tr(STR_DIRECTIONS_AT_FORMAT), turnWords(step.turn), timeText(step.at).c_str());
  } else if (at > 0 && trip_.steps[at - 1].metres >= 0) {
    large = format(tr(STR_DIRECTIONS_AFTER_FORMAT), distanceText(trip_.steps[at - 1].metres).c_str());
  }
  std::string main = words(step);
  if (at == 0 && large.empty() && !step.road.empty() && step.turn != Turn::None) {
    large = turnWords(step.turn);
    main = step.road;
  }
  std::string small[2];
  int lines = 0;
  if (step.turn == Turn::Board && !step.place.empty()) small[lines++] = step.place;
  const std::string last = look_ == Look::Way ? toGo() : then(at);
  if (!last.empty()) small[lines++] = last;

  const auto text = [&](const int font, const int middle, const std::string& what, const EpdFontFamily::Style style) {
    renderer.drawText(font, D(BAR_TEXT), D(middle) - renderer.getLineHeight(font) / 2,
                      renderer.truncatedText(font, what.c_str(), room, style).c_str(), true, style);
  };
  if (!large.empty()) text(LARGE_FONT, 23, large, BOLD);
  const int mainY = large.empty() ? 23 : 51;
  const auto fits = [&](const int font) { return renderer.getTextWidth(font, main.c_str(), BOLD) <= room; };
  // A sentence takes the room that is left.
  const int most = large.empty() ? 3 - lines + 1 : 2 - std::min(lines, 1);
  if (fits(ROAD_FONT)) {
    text(ROAD_FONT, mainY, main, BOLD);
  } else if (fits(ROW_FONT) || most < 2) {
    text(ROW_FONT, mainY, main, BOLD);
  } else {
    int y = mainY;
    for (const std::string& line : renderer.wrappedText(ROW_FONT, main.c_str(), room, most, BOLD)) {
      text(ROW_FONT, y, line, BOLD);
      y += 20;
    }
  }
  if (lines == 1) text(SMALL_FONT, 80, small[0], REGULAR);
  if (lines == 2) {
    text(SMALL_FONT, 73, small[0], REGULAR);
    text(SMALL_FONT, 91, small[1], REGULAR);
  }
  themeDottedHLine(renderer, 0, D(BAR), width, D(1));
}

void DirectionsActivity::drawSlider() {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int x = lineX();
  const int knobY = trackY(trip_.along(shown()));
  if (look_ != Look::List) {
    const Rect map = mapArea();
    renderer.fillRect(map.width, map.y, renderer.getScreenWidth() - map.width, map.height, false);
  }
  themeDots(renderer, themeSliderLine(renderer, track()));
  // As far as it is crossed off.
  const int width = D(DOT_SMALL);
  const int top = trackY(0);
  const int doneY = trackY(trip_.along(next()));
  renderer.fillRect(x - width / 2, top, width, doneY - top, true);
  const auto dot = [&](const int y, const int size, const Color color) {
    renderer.fillRoundedRect(x - size / 2, y - size / 2, size, size, size / 2, color);
  };
  for (int i = 0; i < count(); ++i) {
    const int y = trackY(trip_.along(i));
    dot(y, D(DOT_MEDIUM), Color::Black);
    if (i >= done_) dot(y, D(DOT_MEDIUM - 2 * DOT_LINE), Color::White);
  }
  dot(knobY, D(DOT_LARGE), Color::Black);
  dragline::knobDrawn(renderer, track(), static_cast<int>(trip_.along(shown()) * 1000));

  const bool list = look_ == Look::List;
  const bool before = list ? page() > 0 : shown() > 0;
  const bool after = list ? page() + 1 < pages() : shown() + 1 < count();
  const auto arrow = [&](const MaskArt& art, const int y) {
    const int size = D(ARROW);
    drawMaskArt(renderer, art, UI_ICON_SRC, x - size / 2, y - size / 2, size);
  };
  if (before) arrow(icon_k_chevron_up, D(SLIDER_TOP - ARROW_GAP));
  if (after) arrow(icon_k_chevron_down, D(SLIDER_BOTTOM + ARROW_GAP));
  if (before) inputfeedback::target(renderer, arrowCell(false));
  if (after) inputfeedback::target(renderer, arrowCell(true));
}

// The distances beside the slider of the list, or for a ride the times.
void DirectionsActivity::drawLabels() {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int x = lineX();
  const double whole = trip_.steps.back().metresTo;
  if (!trip_.rides && whole <= 0) return;
  const auto label = [&](const int left, const int y, const std::string& text, const EpdFontFamily::Style style) {
    renderer.drawText(SMALL_FONT, left, y - renderer.getLineHeight(SMALL_FONT) / 2, text.c_str(), true, style);
  };
  const Step& step = trip_.steps[shown()];
  const int knobY = trackY(trip_.along(shown()));
  const int stub = D(STUB_WIDTH);
  renderer.fillRoundedRect(x, knobY - stub / 2, D(STUB), stub, stub / 2, Color::Black);
  const auto clock = [this](const Step& one) {
    return timeText(one.at >= 0 ? one.at : trip_.leave + static_cast<int>(one.secondsTo / 60));
  };
  const bool clocked = trip_.rides && trip_.leave >= 0;
  label(x + D(STUB + 4), knobY,
        clocked        ? clock(step)
        : trip_.rides ? lengthText(static_cast<int>(step.secondsTo))
        : step.metresTo > 0 ? distanceText(step.metresTo)
                            : "0",
        BOLD);
  const int room = D(LABEL_ROOM);
  if (trip_.rides) {
    if (!clocked) return;
    int lastY = -room;
    for (int i = 0; i < count(); ++i) {
      const Step& one = trip_.steps[i];
      if (one.at < 0 && i > 0 && i + 1 < count()) continue;
      const int y = trackY(trip_.along(i));
      if (std::abs(y - knobY) < room || y - lastY < room) continue;
      label(x + D(LABEL_GAP), y, clock(one), REGULAR);
      lastY = y;
    }
    return;
  }
  double every = 0;
  for (const double miles : {0.1, 0.2, 0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0, 200.0, 500.0}) {
    every = miles * distance::METRES_PER_MILE;
    if (D(SLIDER_BOTTOM - SLIDER_TOP) * every / whole >= 2 * room) break;
  }
  for (int i = 1; i * every <= whole; ++i) {
    const int y = trackY(i * every / whole);
    if (std::abs(y - knobY) >= room * 5 / 4) label(x + D(LABEL_GAP), y, distanceText(i * every), REGULAR);
  }
}

void DirectionsActivity::drawRows() {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int room = D(ROW_TEXT_END - ROW_TEXT);
  for (int row = 0; row < ROWS; ++row) {
    const int at = page() * ROWS + row;
    if (at >= count()) break;
    const Step& step = trip_.steps[at];
    const Rect cell = rowCell(row);
    const bool done = at < done_;
    const auto style = done ? REGULAR : BOLD;
    const int iconY = cell.y + D(ROW / 2 - 2);
    if (done) {
      const int size = D(FOOT_ICON);
      drawMaskArt(renderer, icon_k_square_check, UI_ICON_SRC, D(ROW_ICON_X) - size / 2, iconY - size / 2, size);
    } else {
      drawIcon(icon(step), D(ROW_ICON_X), iconY, FOOT_ICON);
    }

    std::string detail;
    if (step.turn == Turn::Board) {
      if (step.stops > 0) detail = number(tr(STR_DIRECTIONS_STOPS_FORMAT), step.stops);
      if (step.seconds > 0) detail += (detail.empty() ? "" : ", ") + lengthText(step.seconds);
    } else if (step.turn == Turn::GetOff && !step.place.empty()) {
      detail = turnWords(step.turn);
    } else if (step.metres > 0) {
      detail = distanceText(step.metres);
    }
    const auto line = [&](const int font, const int middle, const std::string& text,
                          const EpdFontFamily::Style lineStyle) {
      const int y = cell.y + D(middle);
      renderer.drawText(font, D(ROW_TEXT), y - renderer.getLineHeight(font) / 2, text.c_str(), true, lineStyle);
      return D(ROW_TEXT) + renderer.getTextWidth(font, text.c_str(), lineStyle);
    };
    const std::string name = title(step);
    int end = 0;
    int endY = ROW_DETAIL_Y;
    if (detail.empty() && renderer.getTextWidth(ROW_FONT, name.c_str(), style) > room) {
      // A sentence in two lines, or in three smaller ones.
      std::vector<std::string> parts = renderer.wrappedText(ROW_FONT, name.c_str(), room, 3, style);
      const bool small = parts.size() > 2;
      if (small) parts = renderer.wrappedText(SMALL_FONT, name.c_str(), room, 3, style);
      int middle = small && parts.size() > 2 ? ROW_TITLE_Y - 10 : ROW_TITLE_Y;
      const int apart = small ? 18 : ROW_DETAIL_Y - ROW_TITLE_Y;
      for (const std::string& part : parts) {
        end = line(small ? SMALL_FONT : ROW_FONT, middle, part, style);
        endY = middle;
        middle += apart;
      }
    } else {
      end = line(ROW_FONT, ROW_TITLE_Y, renderer.truncatedText(ROW_FONT, name.c_str(), room, style), style);
      if (detail.empty()) {
        endY = ROW_TITLE_Y;
      } else {
        end = line(SMALL_FONT, ROW_DETAIL_Y, detail, REGULAR);
      }
    }
    themeSliderLink(renderer, end + D(8), cell.y + D(endY + 3), trackY(trip_.along(at)), lineX(),
                    D(DOT_LARGE / 2 + 2), /*overOthers=*/false);
    inputfeedback::target(renderer, cell);
  }
}

void DirectionsActivity::drawFoot() {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int width = renderer.getScreenWidth();
  const int top = D(FOOT);
  const int middle = top + (renderer.getScreenHeight() - top) / 2;
  renderer.fillRect(0, top, width, renderer.getScreenHeight() - top, false);
  themeDottedHLine(renderer, 0, top, width, D(1));
  if (map_) {
    const MaskArt* const art[LOOKS] = {&icon_k_map, &icon_k_list, &icon_k_route};
    const bool on[LOOKS] = {look_ != Look::List, look_ == Look::List, look_ == Look::Way};
    const int size = D(FOOT_ICON);
    for (int i = 0; i < LOOKS; ++i) {
      const Rect box(stripIconX(renderer, i) - size / 2, middle - size / 2, size, size);
      drawMaskArt(renderer, *art[i], UI_ICON_SRC, box.x, box.y, size);
      if (on[i]) themeRing(renderer, box);
      inputfeedback::circle(renderer, box);
      inputfeedback::target(renderer, footCell(i));
    }
  }
  if (!away() && finished()) return;  // nothing is left to cross off
  const Rect check = footCell(LOOKS);
  // The dots of the lines between rows, upright.
  for (int y = top; y < renderer.getScreenHeight(); y += D(3)) renderer.fillRect(check.x, y, D(1), D(1), true);
  const int x = check.x + check.width / 2;
  if (away()) {
    drawIcon(icon_turn_return, x, middle, 30);
  } else {
    const int size = D(CHECK);
    drawMaskArt(renderer, icon_k_check, UI_ICON_SRC, x - size / 2, middle - size / 2, size);
  }
  inputfeedback::target(renderer, check);
}

MapPainter::View DirectionsActivity::view(int& anchorX, int& anchorY) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const Rect area = mapArea();
  MapPainter::View view;
  double lat = 0;
  double lon = 0;
  const auto& points = trip_.points;
  if (look_ == Look::Way) {
    int32_t left = points[0].x, right = left, bottom = points[0].y, top = bottom;
    for (const Point& point : points) {
      left = std::min(left, point.x);
      right = std::max(right, point.x);
      bottom = std::min(bottom, point.y);
      top = std::max(top, point.y);
    }
    view.mercX = (mercOf(left) + mercOf(right)) / 2;
    view.mercY = (mercOf(bottom) + mercOf(top)) / 2;
    MapProjection::mercToLonLat(view.mercX, view.mercY, lat, lon);
    // The pin needs room above its point.
    const double wide = mercOf(right) - mercOf(left);
    const double high = mercOf(top) - mercOf(bottom);
    const int width = area.width - 2 * D(WAY_MARGIN);
    const int height = area.height - 2 * D(WAY_MARGIN) - D(PIN);
    const auto fits = [&](const int step) {
      const double scale = MapZoom::mercPerPx(step, lat);
      return wide / scale <= width && high / scale <= height;
    };
    while (view.step + 1 < MapZoom::COUNT && !fits(view.step)) ++view.step;
    anchorX = area.x + area.width / 2;
    anchorY = area.y + (area.height + D(PIN)) / 2;
    const bool whole = fits(view.step);
    // Mercator stretches towards the poles, so the widest levels would need more tiles than can be drawn there.
    MapProjection projection;
    const Rect panel = mapPanelRect(renderer, area);
    const int start = view.step;
    while (view.step > 0 && MapPainter::project(renderer, panel, panel.x + panel.width / 2,
                                                panel.y + panel.height / 2, view, projection)
                                    .count() > MapViewport::kMaxTiles) {
      --view.step;
    }
    if (whole && view.step == start) return view;
    // Too long for the map: the part around the turn.
  }

  const int at = shown();
  const Step& step = trip_.steps[at];
  const Point where = step.placed ? step.where : points[0];
  view.mercX = mercOf(where.x);
  view.mercY = mercOf(where.y);
  anchorX = area.x + area.width / 2;
  anchorY = D(TURN_Y);
  if (look_ == Look::Way) return view;

  MapProjection::mercToLonLat(view.mercX, view.mercY, lat, lon);
  const double scale = std::cos(lat * M_PI / 180.0);  // metres on the ground for one of Mercator
  // Up is the way one comes from the turn before, or at the start the way one goes.
  const auto away = [&](const Point& point) {
    return std::hypot(mercOf(point.x) - view.mercX, mercOf(point.y) - view.mercY) * scale;
  };
  double east = 0;
  double north = 0;
  const Step& leg = trip_.steps[at > 0 ? at - 1 : 0];
  if (leg.points > 1) {
    for (size_t i = 1; i < leg.points; ++i) {
      const Point& point = points[at > 0 ? leg.first + leg.points - 1 - i : leg.first + i];
      const double side = at > 0 ? 1 : -1;
      east = side * (view.mercX - mercOf(point.x));
      north = side * (view.mercY - mercOf(point.y));
      if (away(point) >= APPROACH) break;
    }
  }
  if (east != 0 || north != 0) {
    const int sixteenths = static_cast<int>(std::lround(std::atan2(east, north) * 8 / M_PI));
    view.heading = static_cast<uint8_t>((sixteenths + 16) % 16);
  }
  const double length = leg.points > 1 ? away(points[at > 0 ? leg.first : leg.first + leg.points - 1]) : 0;
  const int below = area.y + area.height - anchorY - D(WAY_MARGIN);
  view.step = CLOSEST;
  while (view.step < WIDEST && length > MapZoom::at(view.step).mpp * below) ++view.step;
  return view;
}

void DirectionsActivity::drawMap() {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const unsigned long start = millis();
  const Rect area = mapArea();
  int anchorX = 0;
  int anchorY = 0;
  const MapPainter::View shownView = view(anchorX, anchorY);
  const Rect anchor = mapPanelRect(renderer, Rect(anchorX, anchorY, 0, 0));
  const Rect panel = mapPanelRect(renderer, area);
  MapPainter::project(renderer, panel, anchor.x, anchor.y, shownView, map_->projection);
  const auto place = [&](const Point& point) {
    int32_t x = 0;
    int32_t y = 0;
    map_->projection.projectMercWide(mercOf(point.x), mercOf(point.y), x, y);
    const float scale = renderer.uiScale();
    return Rect(static_cast<int>(x / scale), static_cast<int>(y / scale), 0, 0);
  };
  const Step& step = trip_.steps[shown()];
  const int size = look_ == Look::Way ? D(TURN_RING) * 2 / 3 : D(TURN_RING);
  const Rect turn = place(step.placed ? step.where : trip_.points[0]);
  const Rect ring(turn.x - size / 2, turn.y - size / 2, size, size);
  const Rect to = place(trip_.points.back());
  const Rect pin = mapPinRect(renderer, to.x, to.y);

  Line line(trip_, next(), map_->projection);
  map_->draw(renderer, panel, anchor.x, anchor.y, shownView,
             {mapPanelRect(renderer, ring), mapPanelRect(renderer, pin)}, nullptr, &line);

  const auto disc = [&](const int across, const Color color) {
    renderer.fillRoundedRect(turn.x - across / 2, turn.y - across / 2, across, across, across / 2, color);
  };
  if (contains(area, turn.x, turn.y)) {
    disc(size, Color::White);
    disc(size - D(4), Color::Black);
    disc(size - D(4) - 2 * D(TURN_RING_LINE - 1), Color::White);
  }
  // Its edges can be over the bar and the slider, which are drawn after it.
  if (contains(area, to.x, to.y)) drawMapPin(renderer, pin);
  LOG_INF("DIR", "Drew turn %d at zoom step %d, heading %u, in %lu ms", shown(), shownView.step, shownView.heading,
          millis() - start);
}

void DirectionsActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getMetrics();
  const auto header = [&](const char* title) {
    GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, title,
                   nullptr, /*backButton=*/true, /*battery=*/true);
  };
  if (!good_) {
    renderer.clearScreen();
    header(tr(STR_DIRECTIONS));
    drawMessageScreen(renderer, MessageIcon::Error, tr(STR_DIRECTIONS_BROKEN), nullptr, true);
    renderer.displayBuffer();
    return;
  }
  if (look_ == Look::List) {
    mapVisit_ = 0;
    renderer.clearScreen();
    header(heading().c_str());
    drawRows();
    drawSlider();
    drawLabels();
    drawFoot();
    renderer.displayBuffer();
    return;
  }
  if (mapVisit_ == activityManager.visit()) {
    // The words at once, as the map takes longer.
    drawBar();
    drawSlider();
    drawFoot();
    renderer.displayBufferQuick();
  }
  renderer.clearScreen();
  drawMap();
  drawBar();
  drawSlider();
  drawFoot();
  mapVisit_ = activityManager.visit();
  renderer.displayBuffer();
}
