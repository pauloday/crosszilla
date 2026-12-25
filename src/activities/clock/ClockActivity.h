#pragma once

#include <cstdint>

#include "activities/Activity.h"
#include "components/theme/Theme.h"
#include "timers/Timers.h"

// The clock: the stopwatch in the title row, then the time and a line from now to the last timer with a row for each,
// and at the foot the settings of the next timer or of the chosen one. A tap on the time puts what sets it there.
class ClockActivity final : public Activity {
 public:
  ClockActivity(GfxRenderer& renderer, MappedInputManager& mappedInput) : Activity("Clock", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  navstrip::Place place() const override { return navstrip::Place::Clock; }
  const char* wifiUse() const override;
  // Someone looks at a running stopwatch without touching the screen.
  bool preventAutoSleep() override { return syncing_ || timers::snapshot().stopwatchRuns; }

 private:
  // One row and its place on the line.
  struct Mark {
    uint16_t id = 0;  // 0 = the timer that Start would add
    int minutes = 0;  // from now
    int row = 0;      // the middle of its row; 0 = scrolled away
    int dot = 0;
  };
  static constexpr int MAX_MARKS = timers::MAX + 1;
  struct Body {
    Mark mark[MAX_MARKS];
    int count = 0;
    int span = 60;  // minutes of the line
  };
  enum class Slider : uint8_t { None, Timer, Hour, Minute };

  int clockMinute() const;  // of the day; -1 while no time is set
  int minutesLeft(const timers::Timer& timer) const;
  Body body(const timers::Snapshot& timers) const;
  int shownState(const timers::Snapshot& timers) const;  // changes when the frame has to
  const timers::Timer* chosen(const timers::Snapshot& timers) const;
  int sliderMinutes(const timers::Snapshot& timers) const;

  Rect stopwatchText() const;
  Rect stripCell(int column) const;
  Rect sliderRow(int row) const;
  Rect quickCell(int index) const;
  Rect alarmCell(int index) const;
  Rect button() const;
  Rect syncCell() const;
  Rect timeCell() const;

  bool dragSlider();
  void setSlider(Slider slider, int value);
  void stepSlider(Slider slider, int direction);
  void tap(int x, int y);
  void tapSettings(int x, int y);
  void sync();
  void endSync();

  void drawStopwatch(const timers::Snapshot& timers);
  void drawStopwatchText(uint32_t seconds);
  void drawLine(const timers::Snapshot& timers);
  void drawSlider(int row, const char* left, const char* right, int permille);
  void drawSettings(const timers::Snapshot& timers);
  void drawTimeSettings();
  void icon(const uint8_t* mask, int middleX, int middleY, int size = 24);

  Theme::LibraryHeaderLayout header_;
  int minutes_ = timers::DEFAULT_MINUTES;
  timers::Alarm alarm_;
  uint16_t chosen_ = 0;
  int first_ = 0;  // the first row of a list that is too long
  Slider dragging_ = Slider::None;
  int dragged_ = 0;  // the value under the finger
  bool settingTime_ = false;
  int hour_ = 0;
  int minute_ = 0;
  bool syncing_ = false;
  bool wifiWasOn_ = false;
  uint32_t syncFrom_ = 0;
  int drawnState_ = -1;
  uint32_t drawnSeconds_ = 0;
};
