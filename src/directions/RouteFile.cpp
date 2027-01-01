#include "RouteFile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "activities/map/MapProjection.h"

namespace directions {

namespace {
constexpr int DAY = 24 * 60;
constexpr size_t MAX_STEPS = 2000;
constexpr size_t MAX_POINTS = 60000;

std::string_view trimmed(std::string_view text) {
  const auto blank = [](const char c) { return static_cast<unsigned char>(c) <= ' '; };
  while (!text.empty() && blank(text.front())) text.remove_prefix(1);
  while (!text.empty() && blank(text.back())) text.remove_suffix(1);
  return text;
}

struct TurnName {
  const char* name;
  Turn turn;
};
constexpr TurnName TURNS[] = {
    {"start", Turn::Start},
    {"straight", Turn::Straight},
    {"left", Turn::Left},
    {"right", Turn::Right},
    {"slight-left", Turn::SlightLeft},
    {"slight-right", Turn::SlightRight},
    {"sharp-left", Turn::SharpLeft},
    {"sharp-right", Turn::SharpRight},
    {"keep-left", Turn::KeepLeft},
    {"keep-right", Turn::KeepRight},
    {"u-turn", Turn::Back},
    {"merge", Turn::Merge},
    {"exit-left", Turn::ExitLeft},
    {"exit-right", Turn::ExitRight},
    {"roundabout", Turn::Roundabout},
    {"stairs", Turn::Stairs},
    {"elevator", Turn::Elevator},
    {"escalator", Turn::Stairs},
    {"board", Turn::Board},
    {"ferry", Turn::Board},
    {"get-off", Turn::GetOff},
    {"arrive", Turn::Arrive},
};

Mode modeOf(const std::string_view name) {
  if (name == "bike") return Mode::Bike;
  if (name == "drive") return Mode::Drive;
  if (name == "bus") return Mode::Bus;
  if (name == "tram" || name == "train") return Mode::Train;
  if (name == "ferry") return Mode::Ferry;
  return Mode::Walk;
}

bool isRide(const Mode mode) { return mode == Mode::Bus || mode == Mode::Train || mode == Mode::Ferry; }

// A whole number that is not negative, or -1.
int number(const std::string_view value) {
  const std::string text(value.substr(0, 12));
  char* end = nullptr;
  const double read = strtod(text.c_str(), &end);
  return end != text.c_str() && read >= 0 && read < 1e8 ? static_cast<int>(std::lround(read)) : -1;
}

// "43.07,-89.39": moves `at` behind it.
bool readPoint(const std::string& text, size_t& at, Point& out) {
  const char* const start = text.c_str() + at;
  char* end = nullptr;
  const double lat = strtod(start, &end);
  if (end == start || *end != ',') return false;
  const char* const second = end + 1;
  const double lon = strtod(second, &end);
  // The map ends at 85 degrees.
  if (end == second || !(std::fabs(lat) <= 85.0) || !(std::fabs(lon) <= 180.0)) return false;
  at = end - text.c_str();
  double x = 0;
  double y = 0;
  MapProjection::lonLatToMerc(lat, lon, x, y);
  out = {static_cast<int32_t>(std::lround(x * 10)), static_cast<int32_t>(std::lround(y * 10))};
  return true;
}

// "43.07630,-89.39970 Memorial Union": what is behind the place, or all of it.
std::string label(const std::string& value) {
  size_t at = 0;
  Point point;
  return readPoint(value, at, point) ? std::string(trimmed(std::string_view(value).substr(at))) : value;
}

// A leg, which its steps do not repeat.
struct Leg {
  Mode mode = Mode::Walk;
  std::string route;
  std::string toward;
  int metres = -1;
  int seconds = -1;
  int leave = -1;
  int arrive = -1;
  size_t firstStep = 0;
};

class Reader {
 public:
  explicit Reader(Trip& trip) : trip_(trip) {}

  void line(const std::string_view raw) {
    const std::string_view text = trimmed(raw);
    if (text.empty() || text[0] == '#' || text[0] == ';') return;
    if (text[0] == '[') {
      begin(text);
      return;
    }
    const size_t equals = text.find('=');
    if (equals == std::string_view::npos) return;
    const std::string_view key = trimmed(text.substr(0, equals));
    const std::string value(trimmed(text.substr(equals + 1)));
    if (value.empty()) return;
    if (part_ == Part::Trip) {
      tripKey(key, value);
    } else if (part_ == Part::Leg) {
      legKey(key, value);
    } else if (part_ == Part::Step) {
      stepKey(key, value);
    }
  }

  void end() {
    endLeg();
    auto& steps = trip_.steps;
    // The end of a walk to a bus says no more than the bus does.
    for (size_t i = steps.size(); i-- > 1;) {
      if (steps[i - 1].turn == Turn::Arrive) steps.erase(steps.begin() + (i - 1));
    }
    workOut();
  }

 private:
  enum class Part : uint8_t { None, Trip, Leg, Step };

  void begin(const std::string_view text) {
    if (text == "[trip]") {
      part_ = Part::Trip;
    } else if (text == "[leg]") {
      endLeg();
      leg_ = Leg();
      leg_.firstStep = trip_.steps.size();
      part_ = Part::Leg;
    } else if (text == "[step]" && trip_.steps.size() < MAX_STEPS) {
      part_ = Part::Step;
      Step step;
      step.mode = leg_.mode;
      step.first = trip_.points.size();
      trip_.steps.push_back(std::move(step));
    } else {
      part_ = Part::None;
    }
  }

  // "2026-06-02 14:33 -05:00", as the clock there shows it: in minutes from the midnight before the trip began.
  int time(const std::string& value) {
    int year = 0;
    int month = 0;
    int day = 0;
    int hour = 0;
    int minute = 0;
    if (std::sscanf(value.c_str(), "%d-%d-%d %d:%d", &year, &month, &day, &hour, &minute) != 5) return -1;
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return -1;
    int at = hour * 60 + minute;
    // A trip is never as long as two days, so an earlier time of day is that of the next one.
    while (at < lastTime_) at += DAY;
    lastTime_ = at;
    return at;
  }

  void tripKey(const std::string_view key, const std::string& value) {
    if (key == "name") {
      trip_.name = value;
    } else if (key == "from") {
      trip_.from = label(value);
    } else if (key == "to") {
      trip_.to = label(value);
    } else if (key == "leave") {
      trip_.leave = time(value);
    }
  }

  void legKey(const std::string_view key, const std::string& value) {
    if (key == "mode") {
      leg_.mode = modeOf(value);
    } else if (key == "route") {
      leg_.route = value;
    } else if (key == "toward") {
      leg_.toward = value;
    } else if (key == "distance") {
      leg_.metres = number(value);
    } else if (key == "time") {
      leg_.seconds = number(value);
    } else if (key == "leave") {
      leg_.leave = time(value);
    } else if (key == "arrive") {
      // The steps of the leg come after it in the file and before it in time.
      const int before = lastTime_;
      leg_.arrive = time(value);
      lastTime_ = before;
    }
  }

  void stepKey(const std::string_view key, const std::string& value) {
    Step& step = trip_.steps.back();
    if (key == "turn") {
      for (const TurnName& one : TURNS) {
        if (value == one.name) step.turn = one.turn;
      }
    } else if (key == "road") {
      step.road = value;
    } else if (key == "text") {
      step.text = value;
    } else if (key == "place") {
      step.place = value;
    } else if (key == "distance") {
      step.metres = number(value);
    } else if (key == "time") {
      step.seconds = number(value);
    } else if (key == "stops") {
      step.stops = number(value);
    } else if (key == "at") {
      step.at = time(value);
    } else if (key == "line") {
      Point point;
      for (size_t at = 0; trip_.points.size() < MAX_POINTS && readPoint(value, at, point);) {
        // A line that goes on starts where the one before it ended.
        const bool again = step.points > 0 && trip_.points.back().x == point.x && trip_.points.back().y == point.y;
        if (again) continue;
        trip_.points.push_back(point);
        ++step.points;
      }
    }
  }

  void endLeg() {
    auto& steps = trip_.steps;
    const size_t count = steps.size();
    for (size_t i = leg_.firstStep; i < count; ++i) {
      Step& step = steps[i];
      if (step.turn == Turn::Board) {
        step.route = leg_.route;
        step.toward = leg_.toward;
        if (step.at < 0) step.at = leg_.leave;
        step.off = leg_.arrive;
        if (step.metres < 0) step.metres = leg_.metres;
        if (step.seconds < 0) step.seconds = leg_.seconds;
        if (step.seconds < 0 && step.at >= 0 && step.off >= step.at) step.seconds = (step.off - step.at) * 60;
      } else if (step.turn == Turn::GetOff && step.at < 0) {
        step.at = leg_.arrive;
      }
    }
    if (count > leg_.firstStep) {
      const double length = leg_.metres;
      if (isRide(leg_.mode)) {
        if (!trip_.rides) trip_.mode = leg_.mode;
        trip_.rides = true;
      } else if (!trip_.rides && (leg_.firstStep == 0 || length > longest_)) {
        trip_.mode = leg_.mode;
        longest_ = length;
      }
    }
    leg_.firstStep = count;
  }

  void workOut() {
    Step* before = nullptr;
    double metres = 0;
    double seconds = 0;
    for (Step& step : trip_.steps) {
      if (trip_.leave < 0 && step.at >= 0) trip_.leave = step.at - static_cast<int>(seconds / 60);
      // A wait for a bus is part of the way.
      if (step.at >= 0) seconds = std::max(seconds, (step.at - trip_.leave) * 60.0);
      step.metresTo = metres;
      step.secondsTo = seconds;
      metres += std::max(0, step.metres);
      seconds += std::max(0, step.seconds);
      if (step.points > 0) {
        step.where = trip_.points[step.first];
        step.placed = true;
      } else if (before && before->placed) {
        step.where = before->points > 0 ? trip_.points[before->first + before->points - 1] : before->where;
        step.placed = true;
      }
      before = &step;
    }
    trip_.metres = metres;
    trip_.seconds = seconds;
  }

  Trip& trip_;
  Part part_ = Part::None;
  Leg leg_;
  int lastTime_ = -1;
  double longest_ = -1;
};
}  // namespace

double Trip::along(const size_t step) const {
  const size_t last = steps.size() - 1;
  if (step >= last) return last == 0 ? 0 : 1;
  const double whole = rides ? steps[last].secondsTo : steps[last].metresTo;
  if (whole <= 0) return static_cast<double>(step) / last;
  return (rides ? steps[step].secondsTo : steps[step].metresTo) / whole;
}

bool parse(std::string_view text, Trip& trip) {
  trip = Trip();
  if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
  Reader reader(trip);
  while (!text.empty()) {
    const size_t end = std::min(text.find_first_of("\r\n"), text.size());
    reader.line(text.substr(0, end));
    text.remove_prefix(std::min(end + 1, text.size()));
  }
  reader.end();
  return !trip.steps.empty();
}

}  // namespace directions
