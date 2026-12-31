#include "Sim.h"

#include <GfxRenderer.h>
#include <Logging.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "Arduino.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"

// The program is the firmware with stand-in hardware. It has no window: test/ui/screenshot.py writes one command per line
// to its standard input and waits for the answer, "ok" or "error <why>", on its standard output. The log of the firmware
// goes to standard error. Commands run between two passes of loop(), so that they never meet a half-done one.

void setup();
void loop();

extern GfxRenderer renderer;  // main.cpp

// The memory that a restart keeps: see RTC_NOINIT_ATTR.
#ifdef __APPLE__
extern char RTC_START[] __asm("section$start$__DATA$rtc_noinit");
extern char RTC_END[] __asm("section$end$__DATA$rtc_noinit");
#else
extern char RTC_START[] __asm("__start_rtc_noinit");
extern char RTC_END[] __asm("__stop_rtc_noinit");
#endif

namespace {

std::atomic<unsigned long> lastFrameMs{0};
time_t wallClock = 0;
FILE* answers = nullptr;
char** arguments = nullptr;

std::string variable(const char* name, const char* otherwise = "") {
  const char* value = getenv(name);
  return value ? value : otherwise;
}

// The time stands still meanwhile, and the other tasks with it.
void nextCommand(std::string& line) {
  SimClock::get().stopped = true;
  line.clear();
  char c;
  while (read(STDIN_FILENO, &c, 1) == 1) {
    if (c == '\n') {
      SimClock::get().stopped = false;
      return;
    }
    line.push_back(c);
  }
  _exit(0);  // the script is gone
}

void answer(const std::string& text) {
  fprintf(answers, "%s\n", text.c_str());
  fflush(answers);
}

bool keyNamed(const std::string& name, sim::Key& key) {
  static constexpr const char* const NAMES[] = {"prev", "next", "home", "boot", "power"};
  for (size_t i = 0; i < std::size(NAMES); ++i) {
    if (name != NAMES[i]) continue;
    key = static_cast<sim::Key>(i);
    return true;
  }
  return false;
}

bool placeNamed(const std::string& name, navstrip::Place& place) {
  static constexpr const char* const NAMES[] = {"settings", "files", "map", "wiki", "audio", "books", "clock"};
  static_assert(std::size(NAMES) == navstrip::PLACES);
  for (size_t i = 0; i < std::size(NAMES); ++i) {
    if (name != NAMES[i]) continue;
    place = static_cast<navstrip::Place>(i);
    return true;
  }
  return false;
}

[[noreturn]] void startAgain() {
  execvp(arguments[0], arguments);
  perror("cannot start again");
  _exit(1);
}

// What works whether the reader is on or off. False: not one of these.
bool outsideCommand(const std::string& name, std::istringstream& in) {
  if (name == "shot") {
    std::string path;
    std::getline(in >> std::ws, path);
    answer(sim::savePicture(path) ? "ok" : "error cannot write " + path);
  } else if (name == "clock") {
    long long now = 0;
    in >> now;
    wallClock = static_cast<time_t>(now);
    setenv("UISIM_CLOCK", std::to_string(now).c_str(), 1);
    answer("ok");
  } else if (name == "battery" || name == "usb") {
    std::string value;
    in >> value;
    setenv(name == "usb" ? "UISIM_USB" : "UISIM_BATTERY", value.c_str(), 1);
    answer("ok");
  } else if (name == "quit") {
    answer("ok");
    _exit(0);
  } else {
    return false;
  }
  return true;
}

// A gesture or a wait takes more than one pass. The answer comes at its end.
struct Running {
  enum class What { Nothing, Hold, Drag, Key, Idle, Wait } what = What::Nothing;
  unsigned long startedAt = 0;
  unsigned long duration = 0;
  unsigned long limit = 0;
  float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
  sim::Key key = sim::Key::Home;
} running;
unsigned long lastBusyMs = 0;

void start(const Running::What what, const unsigned long duration) {
  running.what = what;
  running.startedAt = millis();
  running.duration = duration;
}

void finish(const std::string& text = "ok") {
  running.what = Running::What::Nothing;
  answer(text);
}

void goOn() {
  const unsigned long now = millis();
  const unsigned long passed = now - running.startedAt;
  switch (running.what) {
    case Running::What::Nothing:
      return;
    case Running::What::Drag: {
      const float part = running.duration ? std::min(1.0f, float(passed) / float(running.duration)) : 1.0f;
      sim::touchMove(std::lerp(running.x1, running.x2, part), std::lerp(running.y1, running.y2, part));
      [[fallthrough]];
    }
    case Running::What::Hold:
      if (passed < running.duration) return;
      sim::touchUp();
      return finish();
    case Running::What::Wait:
      if (passed >= running.duration) finish();
      return;
    case Running::What::Key:
      if (passed < running.duration) return;
      sim::keyUp(running.key);
      return finish();
    case Running::What::Idle: {
      const unsigned long quietSince = std::max({running.startedAt, lastBusyMs, lastFrameMs.load()});
      // peek(): the render task holds the lock while it draws.
      if (RenderLock::peek()) lastBusyMs = now;
      else if (now > quietSince && now - quietSince >= running.duration) return finish();
      if (passed >= running.limit) finish("error the screen did not come to rest");
      return;
    }
  }
}

void obey(const std::string& line) {
  std::istringstream in(line);
  std::string name;
  in >> name;
  if (outsideCommand(name, in)) return;
  if (name == "tap" || name == "swipe") {
    const bool swipe = name == "swipe";
    unsigned long duration = 0;
    in >> running.x1 >> running.y1;
    if (swipe) in >> running.x2 >> running.y2;
    if (!(in >> duration)) return answer("error bad " + name);
    sim::touchDown(running.x1, running.y1);
    start(swipe ? Running::What::Drag : Running::What::Hold, duration);
  } else if (name == "press" || name == "move") {
    float x = 0, y = 0;
    if (!(in >> x >> y)) return answer("error bad " + name);
    name == "press" ? sim::touchDown(x, y) : sim::touchMove(x, y);
    answer("ok");
  } else if (name == "lift") {
    sim::touchUp();
    answer("ok");
  } else if (name == "key") {
    std::string key;
    unsigned long duration = 0;
    if (!(in >> key >> duration) || !keyNamed(key, running.key)) return answer("error no such key");
    sim::keyDown(running.key);
    start(Running::What::Key, duration);
  } else if (name == "idle") {
    unsigned long quiet = 0;
    in >> quiet >> running.limit;
    start(Running::What::Idle, quiet);
  } else if (name == "wait") {
    unsigned long duration = 0;
    in >> duration;
    start(Running::What::Wait, duration);
  } else if (name == "open") {
    std::string where;
    std::getline(in >> std::ws, where);
    navstrip::Place place;
    if (!where.empty() && where.front() == '/') {
      activityManager.goToReader(where);
    } else if (placeNamed(where, place)) {
      activityManager.goToPlace(place);
    } else {
      return answer("error no such place: " + where);
    }
    answer("ok");
  } else if (name == "turned") {  // is the screen wider than high?
    const auto turn = renderer.getOrientation();
    const bool upright = turn == GfxRenderer::Portrait || turn == GfxRenderer::PortraitInverted;
    answer(upright ? "ok 0" : "ok 1");
  } else {
    answer("error no such command: " + name);
  }
}

}  // namespace

namespace sim {

const std::string& cardFolder() {
  static const std::string path = variable("UISIM_CARD", "card");
  return path;
}

const std::string& flashFolder() {
  static const std::string path = variable("UISIM_FLASH", "flash");
  return path;
}

int batteryPercent() { return atoi(variable("UISIM_BATTERY", "80").c_str()); }
bool usbConnected() { return variable("UISIM_USB") == "1"; }
bool wokenByKey() { return variable("UISIM_WOKEN") == "1"; }
void framePainted() { lastFrameMs = millis(); }

void sleepUntilKey() {
  // The reader can fall asleep in the middle of a held key or a wait.
  if (running.what != Running::What::Nothing) finish();
  std::string line;
  for (;;) {
    nextCommand(line);
    std::istringstream in(line);
    std::string name;
    in >> name;
    if (outsideCommand(name, in)) continue;
    if (name == "key") {
      // Waking is a fresh start, as on the device. What the outside is like is in the environment.
      setenv("UISIM_WOKEN", "1", 1);
      answer("ok");
      startAgain();
    }
    answer(name == "idle" || name == "wait" ? "ok" : name == "turned" ? "ok 0" : "error the reader is off");
  }
}

void restart() {
  std::ofstream(flashFolder() + "/rtc", std::ios::binary).write(RTC_START, RTC_END - RTC_START);
  unsetenv("UISIM_WOKEN");
  // The command that led here has no answer yet, unless it was one that is answered at once.
  if (running.what != Running::What::Nothing) finish();
  startAgain();
}

}  // namespace sim

// The clock stands still, so that the same steps always give the same pictures. The command "clock" sets it. These take the
// place of the C library's functions in the whole program.
extern "C" time_t time(time_t* out) noexcept {
  if (!wallClock) wallClock = static_cast<time_t>(atoll(variable("UISIM_CLOCK", "1768471680").c_str()));
  if (out) *out = wallClock;
  return wallClock;
}

extern "C" int settimeofday(const timeval* tv, const struct timezone*) noexcept {
  if (tv) wallClock = tv->tv_sec;
  return 0;
}

int main(int, char** argv) {
  arguments = argv;
  // Whatever prints to standard output must not get between the answers.
  const char* kept = getenv("UISIM_ANSWERS");
  const int out = kept ? atoi(kept) : dup(STDOUT_FILENO);
  setenv("UISIM_ANSWERS", std::to_string(out).c_str(), 1);
  answers = fdopen(out, "w");
  dup2(STDERR_FILENO, STDOUT_FILENO);
  setvbuf(stdout, nullptr, _IOLBF, 0);

  const std::string rtc = sim::flashFolder() + "/rtc";
  std::ifstream(rtc, std::ios::binary).read(RTC_START, RTC_END - RTC_START);
  unlink(rtc.c_str());

  setup();
  std::string line;
  for (;;) {
    sim::beginPass();
    if (running.what == Running::What::Nothing) {
      nextCommand(line);
      obey(line);
    } else {
      goOn();
    }
    const unsigned long startedAt = millis();
    loop();
    // A long pass was work, and what it changed is not on the panel yet.
    if (millis() - startedAt > 100) lastBusyMs = millis();
    delay(1);
  }
}
