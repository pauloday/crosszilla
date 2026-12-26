#pragma once

#include <cstdint>
#include <string>

#include "activities/Activity.h"
#include "components/theme/Theme.h"
#include "timers/Timers.h"

// The clock: the stopwatch in the title row, then the time, the timers with a line from each to the minute it ends on a
// slider that runs down from now, and the keys that enter the length of the next timer or of the chosen one. A tap on
// the time puts it in the place of that length, to be set with the same keys.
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
  int clockMinute() const;  // of the day; -1 while no time is set
  int minutesLeft(const timers::Timer& timer) const;
  int shownState(const timers::Snapshot& timers) const;  // changes when the frame has to
  const timers::Timer* chosen(const timers::Snapshot& timers) const;
  int entryMinutes(const timers::Snapshot& timers) const;  // of the chosen or the next timer; 0 = none
  int typedMinutes() const;
  std::string entryText(const timers::Snapshot& timers) const;
  int span(const timers::Snapshot& timers) const;  // minutes on the slider
  int minuteY(int minute, int span) const;
  int firstRow(const timers::Snapshot& timers) const;

  Rect stopwatchText() const;
  Rect stripCell(int column) const;
  Rect timeCell() const;
  Rect rowCell(int row) const;
  Rect entryIcon() const;
  int keyX(int column) const;
  Rect keyCell(int column, int row) const;
  Rect footCell(int column) const;
  Rect track() const;
  Rect sliderTouch() const;
  Rect minusCell() const;
  Rect plusCell() const;

  bool dragSlider();
  void setMinutes(int minutes);
  int snapped(int minutes) const;
  void tap(int x, int y);
  void pressKey(char key);
  void pressEntryIcon();
  void tapFoot(int column);
  void setTime();
  void sync();
  void endSync();

  void drawStopwatch(const timers::Snapshot& timers);
  void drawStopwatchText(uint32_t seconds);
  void drawSlider(const timers::Snapshot& timers);
  void drawTimers(const timers::Snapshot& timers);
  void drawEntry(const timers::Snapshot& timers);
  void drawKeys();
  void drawFoot(const timers::Snapshot& timers);
  // From a row to a minute on the slider.
  void drawLink(int fromX, int fromY, int toY, int end, bool overOthers) const;
  void icon(const uint8_t* mask, int middleX, int middleY, int size);

  Theme::LibraryHeaderLayout header_;
  int minutes_ = timers::DEFAULT_MINUTES;
  timers::Alarm alarm_;
  uint16_t chosen_ = 0;
  int first_ = 0;  // the first row of a list that is too long

  // What the keys entered, "40", "130" or "1:30". While it is not typed the entry shows the value it has.
  std::string typed_;
  bool typing_ = false;
  int typedAt_ = -1;  // clockMinute()

  bool dragging_ = false;
  int dragSpan_ = 0;
  int dragFromY_ = 0;
  bool dragMoved_ = false;
  int dragged_ = 0;  // the minutes under the finger

  bool settingTime_ = false;
  bool pm_ = false;
  bool timeEdited_ = false;

  bool syncing_ = false;
  bool wifiWasOn_ = false;
  uint32_t syncFrom_ = 0;
  int drawnState_ = -1;
  uint32_t drawnSeconds_ = 0;
};
