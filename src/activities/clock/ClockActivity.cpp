#include "ClockActivity.h"

#include <GfxRenderer.h>
#include <HalPowerManager.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <iterator>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "activities/ActivityManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/DragLine.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/uiIcons.h"
#include "fontIds.h"
#include "network/WifiSwitch.h"
#include "util/AutoClock.h"

namespace {
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr auto REGULAR = EpdFontFamily::REGULAR;
constexpr int STATUS_FONT = UI_10_FONT_ID;
constexpr int TITLE_FONT = UI_12_FONT_ID;
constexpr int TIME_FONT = UI_TIME_FONT_ID;
constexpr int LENGTH_FONT = UI_LENGTH_FONT_ID;
constexpr int KEY_FONT = UI_DIGIT_FONT_ID;
constexpr int LABEL_FONT = UI_HEADING_FONT_ID;

// Design px.
constexpr int SIDE = 15;
constexpr int BODY_TOP = 105;
constexpr int TIME_Y = 144;  // its middle
constexpr int LEFT_WIDTH = 228;  // of what is beside the slider

constexpr int ROWS = 3;
constexpr int ROW = 46;
constexpr int FIRST_ROW = 204;
constexpr int FIRST_ROW_SETTING = 134;  // while the time is not above them
constexpr int ROW_LINK = 86;

constexpr int ENTRY_Y = 346;
constexpr int ENTRY_TIME_Y = 338;
constexpr int ENTRY_X = 47;
constexpr int ENTRY_LINK = 130;
constexpr int ENTRY_LINE = 368;
constexpr int ENTRY_LINE_WIDTH = 190;

constexpr int KEYS_TOP = 374;
constexpr int KEY_HEIGHT = 45;
constexpr int FOOT_TOP = 554;
constexpr int FOOT_Y = 576;   // of the rings, which keep off the bottom of the screen as they do off its side
constexpr int WORDS_Y = 582;  // in their place, below the dot of am and pm
constexpr int RING = 38;
constexpr int COLUMNS = 3;
constexpr char KEYS[][COLUMNS] = {{'1', '2', '3'}, {'4', '5', '6'}, {'7', '8', '9'}, {':', '0', '<'}};

constexpr int SLIDER_COLUMN = 4;  // of the icon strip
constexpr int SLIDER_TOP = 146;
constexpr int SLIDER_BOTTOM = 566;
constexpr int MINUS_Y = 124;
constexpr int PLUS_Y = 588;
constexpr int LABEL_GAP = 16;   // from the line to a time beside it
constexpr int LABEL_ROOM = 16;  // from one of them to the next
constexpr int STUB = 27;        // of the knob, to its time
constexpr int STUB_WIDTH = 4;
constexpr int LINK_BEND = 220;
constexpr int LINK_END = 12;  // from the slider
constexpr int LINK_HALO = 7;
constexpr int DRAG_LEAST = 12;  // a finger that moves less is a tap

constexpr int SPAN = 62;
constexpr int SPAN_AFTER = 4;  // minutes below the last timer of a longer slider
constexpr int SNAP = 5;        // minutes, of a tap on the slider
constexpr int DAY = 24 * 60;
constexpr uint32_t SYNC_MAX_MS = 15000;

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

bool& alarmPart(timers::Alarm& alarm, const int index) {
  return index == 0 ? alarm.sound : index == 1 ? alarm.vibrate : alarm.flash;
}

// "0:28"
void formatLength(char* const out, const int size, const int minutes) {
  snprintf(out, size, "%d:%02d", minutes / 60, minutes % 60);
}

// The time `minutes` from `now`, or without a time only how long it is.
void formatEnd(char* const out, const int size, const int now, const int minutes) {
  if (now < 0) {
    formatLength(out, size, minutes);
    return;
  }
  const int at = (now + minutes) % DAY;
  snprintf(out, size, "%d:%02d", (at / 60 + 11) % 12 + 1, at % 60);
}

// Hours and minutes of what is typed. Without a colon the last two of three or four digits are the minutes.
void parse(const std::string& typed, int& hours, int& minutes) {
  const size_t colon = typed.find(':');
  if (colon == std::string::npos) {
    const int number = atoi(typed.c_str());
    hours = number / 100;
    minutes = number % 100;
  } else {
    hours = atoi(typed.c_str());
    minutes = atoi(typed.c_str() + colon + 1);
  }
}
}  // namespace

void ClockActivity::onEnter() {
  Activity::onEnter();
  minutes_ = timers::lastMinutes();
  alarm_ = timers::lastAlarm();
  requestUpdate();
}

void ClockActivity::onExit() {
  timers::setLast(minutes_, alarm_);
  if (syncing_) endSync();
  Activity::onExit();
}

const char* ClockActivity::wifiUse() const { return syncing_ ? tr(STR_CLOCK_SYNC) : nullptr; }

// --- what is shown ---

int ClockActivity::clockMinute() const {
  struct tm t;
  return autoclock::now(t) ? t.tm_hour * 60 + t.tm_min : -1;
}

// As the clock shows it: from the minute it is now to the minute in which the timer ends.
int ClockActivity::minutesLeft(const timers::Timer& timer) const {
  struct tm t;
  const int seconds = autoclock::now(t) ? t.tm_sec : 59;
  return std::max(1, static_cast<int>(timer.left + seconds) / 60);
}

const timers::Timer* ClockActivity::chosen(const timers::Snapshot& timers) const {
  for (int i = 0; i < timers.count; ++i) {
    if (timers.timer[i].id == chosen_) return &timers.timer[i];
  }
  return nullptr;
}

int ClockActivity::typedMinutes() const {
  int hours, minutes;
  parse(typed_, hours, minutes);
  return hours * 60 + minutes;
}

int ClockActivity::entryMinutes(const timers::Snapshot& timers) const {
  if (typing_ && !settingTime_) return typedMinutes();
  const timers::Timer* const timer = chosen(timers);
  return timer ? minutesLeft(*timer) : minutes_;
}

std::string ClockActivity::entryText(const timers::Snapshot& timers) const {
  if (settingTime_) {
    if (typed_.size() < 3 || typed_.find(':') != std::string::npos) return typed_;
    return typed_.substr(0, typed_.size() - 2) + ":" + typed_.substr(typed_.size() - 2);
  }
  if (typing_ && typed_.find(':') != std::string::npos) return typed_;
  char text[16];
  if (typing_) {
    int hours, minutes;
    parse(typed_, hours, minutes);
    snprintf(text, sizeof(text), "%d:%02d", hours, minutes);
  } else {
    formatLength(text, sizeof(text), entryMinutes(timers));
  }
  return text;
}

int ClockActivity::span(const timers::Snapshot& timers) const {
  if (dragging_) return dragSpan_;
  int last = settingTime_ ? 0 : entryMinutes(timers);
  for (int i = 0; i < timers.count; ++i) last = std::max(last, minutesLeft(timers.timer[i]));
  return last + SPAN_AFTER > SPAN + 2 ? last + SPAN_AFTER : SPAN;
}

int ClockActivity::minuteY(const int minute, const int span) const {
  const int top = designToLogical(renderer, SLIDER_TOP);
  return top + (designToLogical(renderer, SLIDER_BOTTOM) - top) * minute / span;
}

int ClockActivity::firstRow(const timers::Snapshot& timers) const {
  return std::clamp(first_, 0, std::max(0, timers.count - ROWS));
}

int ClockActivity::shownState(const timers::Snapshot& timers) const {
  int state = clockMinute() + 1;
  for (int i = 0; i < timers.count; ++i) state = state * 31 + timers.timer[i].id * DAY + minutesLeft(timers.timer[i]);
  return state * 4 + (timers.stopwatchRuns ? 2 : 0) + (timers.stopwatchUsed() ? 1 : 0);
}

// --- where it is ---

Rect ClockActivity::stripCell(const int column) const {
  const int x = stripColumnX(renderer, column);
  return Rect(x, stripHeaderHeight(renderer), stripColumnX(renderer, column + 1) - x,
              designToLogical(renderer, BODY_TOP) - stripHeaderHeight(renderer));
}

Rect ClockActivity::stopwatchText() const {
  const Rect reset = stripCell(3);
  return Rect(0, reset.y, reset.x, reset.height);
}

Rect ClockActivity::timeCell() const {
  if (settingTime_) return Rect();
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  return Rect(0, D(BODY_TOP + 2), D(LEFT_WIDTH), D(2 * (TIME_Y - BODY_TOP - 2)));
}

Rect ClockActivity::rowCell(const int row) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  return Rect(0, D((settingTime_ ? FIRST_ROW_SETTING : FIRST_ROW) + row * ROW - ROW / 2), D(LINK_BEND), D(ROW));
}

// Play or stop, and for the time what gets it from the network.
Rect ClockActivity::entryIcon() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int half = 22;
  return Rect(0, D((settingTime_ ? ENTRY_TIME_Y : ENTRY_Y) - half), D(ENTRY_X - 1), D(2 * half));
}

// The first and the last column are under icons of the strip.
int ClockActivity::keyX(const int column) const {
  const int left = stripIconX(renderer, 0);
  return left + (stripIconX(renderer, COLUMNS) - left) * column / (COLUMNS - 1);
}

Rect ClockActivity::keyCell(const int column, const int row) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int left = column == 0 ? 0 : (keyX(column - 1) + keyX(column)) / 2;
  const int right = column == COLUMNS - 1 ? D(LEFT_WIDTH) : (keyX(column) + keyX(column + 1)) / 2;
  return Rect(left, D(KEYS_TOP + row * KEY_HEIGHT), right - left, D(KEY_HEIGHT));
}

Rect ClockActivity::footCell(const int column) const {
  const Rect key = keyCell(column, 0);
  const int top = designToLogical(renderer, FOOT_TOP);
  return Rect(key.x, top, key.width, renderer.getScreenHeight() - top);
}

Rect ClockActivity::track() const {
  const Rect cell = stripCell(SLIDER_COLUMN);
  const int dot = designToLogical(renderer, DOT_SMALL);
  const int top = designToLogical(renderer, SLIDER_TOP);
  // Its line is in the middle, under the icon.
  const int half = stripIconX(renderer, SLIDER_COLUMN) - cell.x;
  return Rect(cell.x, top - dot / 2, 2 * half, designToLogical(renderer, SLIDER_BOTTOM) - top + dot);
}

Rect ClockActivity::sliderTouch() const {
  const int left = designToLogical(renderer, LEFT_WIDTH);
  const int top = minusCell().y + minusCell().height;
  return Rect(left, top, renderer.getScreenWidth() - left, plusCell().y - top);
}

Rect ClockActivity::minusCell() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  return Rect(D(LEFT_WIDTH), D(BODY_TOP), D(57), D(40));
}

Rect ClockActivity::plusCell() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int top = D(PLUS_Y - 20);
  return Rect(D(LEFT_WIDTH), top, D(57), renderer.getScreenHeight() - top);
}

// --- input ---

void ClockActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (settingTime_) {
      RenderLock lock(*this);
      settingTime_ = false;
      typing_ = false;
      requestUpdate();
    } else {
      activityManager.goHome();
    }
    return;
  }
  if (syncing_ && (!autoclock::syncing() || millis() - syncFrom_ >= SYNC_MAX_MS)) {
    const bool arrived = !autoclock::syncing();
    endSync();
    if (!arrived) statusline::set(tr(STR_CLOCK_NOT_SYNCED), statusline::Tone::Note, 4000);
    requestUpdate();
  }
  if (statusline::expiredSinceDrawn()) requestUpdate();
  if (dragSlider()) return;
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    tap(x, y);
    return;
  }
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Up || swipe == MappedInputManager::SwipeDir::Down) {
    const int most = std::max(0, timers::snapshot().count - ROWS);
    const int step = swipe == MappedInputManager::SwipeDir::Up ? ROWS - 1 : 1 - ROWS;
    const int to = std::clamp(first_ + step, 0, most);
    if (to != first_) {
      first_ = to;
      requestUpdate();
    }
    return;
  }

  const timers::Snapshot timers = timers::snapshot();
  if (shownState(timers) != drawnState_) {
    drawnState_ = shownState(timers);
    // The chosen timer has moved on from what was typed.
    if (chosen_ != 0 && typing_ && !settingTime_ && typedAt_ != clockMinute()) {
      RenderLock lock(*this);
      typing_ = false;
    }
    requestUpdate();
    return;
  }
  if (timers.stopwatchRuns && timers.stopwatch != drawnSeconds_ && !statusline::text()) {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock() || !renderer.hasFrameBuffer() || !renderer.grayLevelsCurrent()) return;
    HalPowerManager::Lock powerLock;
    if (!renderer.beginGrayFrame()) return;
    drawStopwatchText(timers.stopwatch);
    const Rect rect = stopwatchText();
    renderer.displayPress(rect.x, rect.y, rect.width, rect.height);
    renderer.powerDownSoon();
    renderer.endGrayFrame();
  }
}

bool ClockActivity::dragSlider() {
  int x = 0;
  int y = 0;
  const auto follow = [&] {
    const Rect line = track();
    dragged_ = std::clamp(((y - line.y) * dragSpan_ + line.height / 2) / line.height, 1, dragSpan_);
    dragline::moveTo(dragged_ * 1000 / dragSpan_);
  };
  if (dragging_) {
    if (mappedInput.isScreenTouchHeld(x, y)) {
      follow();
      if (std::abs(y - dragFromY_) >= designToLogical(renderer, DRAG_LEAST)) dragMoved_ = true;
      return true;
    }
    dragging_ = false;
    setMinutes(dragMoved_ ? dragged_ : snapped(dragged_));
    return true;
  }
  if (settingTime_ || !mappedInput.wasScreenTouchPressed(x, y) || !contains(sliderTouch(), x, y)) return false;
  const timers::Snapshot timers = timers::snapshot();
  dragSpan_ = span(timers);
  dragFromY_ = y;
  dragMoved_ = false;
  dragline::begin(renderer, track(), entryMinutes(timers) * 1000 / dragSpan_);
  follow();
  dragging_ = true;
  return true;
}

// To an end at a full five minutes: a finger is not more exact than that.
int ClockActivity::snapped(const int minutes) const {
  const int now = std::max(0, clockMinute());
  const int to = (now + minutes + SNAP / 2) / SNAP * SNAP - now;
  return to > 0 ? to : to + SNAP;
}

void ClockActivity::setMinutes(const int minutes) {
  const timers::Snapshot timers = timers::snapshot();
  const timers::Timer* const timer = chosen(timers);
  if (timer) timers::change(timer->id, minutes, timer->alarm);
  RenderLock lock(*this);
  if (!timer) minutes_ = minutes;
  typing_ = false;
  requestUpdate();
}

void ClockActivity::tap(const int x, const int y) {
  Theme::LibraryHeaderLayout header;
  {
    RenderLock lock(*this);
    header = header_;
  }
  navstrip::Place place;
  if (header.placeAt(x, y, place)) {
    haptic_feedback::touchAction();
    // The battery, where the clock is on the other screens: back to where that was.
    if (place == navstrip::Place::Clock) {
      activityManager.goHome();
    } else {
      activityManager.goToPlace(place);
    }
    return;
  }
  const timers::Snapshot timers = timers::snapshot();
  if (contains(stripCell(4), x, y)) {
    haptic_feedback::touchAction();
    timers::toggleStopwatch();
    requestUpdate();
    return;
  }
  if (timers.stopwatchUsed() && contains(stripCell(3), x, y)) {
    haptic_feedback::touchAction();
    timers::resetStopwatch();
    requestUpdate();
    return;
  }
  if (contains(entryIcon(), x, y)) {
    haptic_feedback::touchAction();
    pressEntryIcon();
    return;
  }
  for (int column = 0; column < COLUMNS; ++column) {
    for (int row = 0; row < static_cast<int>(std::size(KEYS)); ++row) {
      if (!contains(keyCell(column, row), x, y)) continue;
      haptic_feedback::touchAction();
      pressKey(KEYS[row][column]);
      return;
    }
    if (contains(footCell(column), x, y)) {
      haptic_feedback::touchAction();
      tapFoot(column);
      return;
    }
  }
  if (settingTime_) return;
  const int step = contains(minusCell(), x, y) ? -1 : contains(plusCell(), x, y) ? 1 : 0;
  if (step != 0) {
    haptic_feedback::touchAction();
    setMinutes(std::clamp(entryMinutes(timers) + step, 1, timers::MAX_MINUTES));
    return;
  }
  if (contains(timeCell(), x, y)) {
    haptic_feedback::touchAction();
    const int now = clockMinute();
    char text[16] = "";
    if (now >= 0) formatEnd(text, sizeof(text), now, 0);
    RenderLock lock(*this);
    settingTime_ = true;
    typed_ = text;
    typing_ = false;
    timeEdited_ = false;
    pm_ = now >= DAY / 2;
    requestUpdate();
    return;
  }
  for (int row = 0; row < ROWS; ++row) {
    const int index = firstRow(timers) + row;
    if (index >= timers.count || !contains(rowCell(row), x, y)) continue;
    haptic_feedback::touchAction();
    RenderLock lock(*this);
    const uint16_t id = timers.timer[index].id;
    chosen_ = chosen_ == id ? 0 : id;
    typing_ = false;
    requestUpdate();
    return;
  }
}

void ClockActivity::pressKey(const char key) {
  const timers::Snapshot timers = timers::snapshot();
  std::string next;
  if (typing_ || (settingTime_ && key == '<')) {
    next = typed_;
  } else if (key == '<') {
    const int minutes = entryMinutes(timers);
    next = std::to_string(minutes / 60 * 100 + minutes % 60);
  }
  const size_t colon = next.find(':');
  if (key == '<') {
    if (!next.empty()) next.pop_back();
  } else if (key == ':') {
    if (next.empty() || next.size() > 2 || colon != std::string::npos) return;
    next += key;
  } else {
    if (colon == std::string::npos ? next.size() == 4 : next.size() - colon > 2) return;
    next += key;
  }

  int hours, minutes;
  parse(next, hours, minutes);
  if (settingTime_) {
    // Of a time that is not complete yet only what is there is checked.
    const bool hasHour = next.size() > 2 || next.find(':') != std::string::npos;
    if (key != '<' && hasHour && (hours < 1 || hours > 12 || minutes > 59)) return;
  } else if (hours * 60 + minutes > timers::MAX_MINUTES) {
    return;
  }
  const int length = hours * 60 + minutes;
  const timers::Timer* const timer = settingTime_ ? nullptr : chosen(timers);
  if (timer && length > 0) timers::change(timer->id, length, timer->alarm);
  RenderLock lock(*this);
  typed_ = std::move(next);
  typing_ = true;
  typedAt_ = clockMinute();
  if (settingTime_) {
    timeEdited_ = true;
  } else if (!timer && length > 0) {
    minutes_ = length;
  }
  requestUpdate();
}

void ClockActivity::pressEntryIcon() {
  if (settingTime_) {
    sync();
    return;
  }
  const timers::Snapshot timers = timers::snapshot();
  if (const timers::Timer* const timer = chosen(timers)) {
    timers::stop(timer->id);
  } else if (entryMinutes(timers) > 0) {
    timers::setLast(minutes_, alarm_);
    timers::start(minutes_, alarm_);
  } else {
    return;
  }
  RenderLock lock(*this);
  chosen_ = 0;
  typing_ = false;
  requestUpdate();
}

void ClockActivity::tapFoot(const int column) {
  if (settingTime_) {
    if (column == COLUMNS - 1) setTime();
    RenderLock lock(*this);
    if (column == COLUMNS - 1) {
      settingTime_ = false;
      typing_ = false;
    } else if (pm_ != (column == 1)) {
      pm_ = column == 1;
      timeEdited_ = true;
    }
    requestUpdate();
    return;
  }
  const timers::Snapshot timers = timers::snapshot();
  const timers::Timer* const timer = chosen(timers);
  timers::Alarm alarm = timer ? timer->alarm : alarm_;
  alarmPart(alarm, column) = !alarmPart(alarm, column);
  if (timer) {
    timers::setAlarm(timer->id, alarm);
  } else {
    RenderLock lock(*this);
    alarm_ = alarm;
  }
  requestUpdate();
}

void ClockActivity::setTime() {
  // Without a change the seconds stay right.
  if (!timeEdited_) return;
  int hours, minutes;
  parse(typed_, hours, minutes);
  if (hours == 0) std::swap(hours, minutes);  // only the hour is typed
  if (hours < 1 || hours > 12) return;
  autoclock::setByHand(hours % 12 + (pm_ ? 12 : 0), minutes);
}

void ClockActivity::sync() {
  if (syncing_) return;
  wifiWasOn_ = wifiswitch::isOn();
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    LOG_ERR("CLOCK", "OOM: Wi-Fi selection");
    return;
  }
  // Joining a network asks for the time (autoclock::onWifiJoined).
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    settingTime_ = false;
    typing_ = false;
    syncing_ = true;
    syncFrom_ = millis();
    if (result.isCancelled) {
      endSync();
    } else {
      statusline::set(tr(STR_CLOCK_SYNCING), statusline::Tone::Working);
    }
    requestUpdate();
  });
}

void ClockActivity::endSync() {
  syncing_ = false;
  statusline::clear();
  if (!wifiWasOn_) wifiswitch::turnOff();
}

// --- drawing ---

void ClockActivity::icon(const uint8_t* const mask, const int middleX, const int middleY, const int size) {
  const int s = designToLogical(renderer, size);
  drawMaskIcon(renderer, mask, UI_ICON_SRC, UI_ICON_SRC, /*inkIsZero=*/true, middleX - s / 2, middleY - s / 2, s, s);
}

void ClockActivity::drawStopwatchText(const uint32_t seconds) {
  const Rect rect = stopwatchText();
  char text[16];
  timers::formatSeconds(text, sizeof(text), seconds);
  themeCell(renderer, rect);
  renderer.drawText(LENGTH_FONT, designToLogical(renderer, SIDE),
                    rect.y + (rect.height - renderer.getLineHeight(LENGTH_FONT)) / 2, text, true, BOLD);
  drawnSeconds_ = seconds;
}

void ClockActivity::drawStopwatch(const timers::Snapshot& timers) {
  const Rect reset = stripCell(3);
  const Rect toggle = stripCell(4);
  const int middle = reset.y + reset.height / 2;
  const char* const status = statusline::text();
  if (status) {
    const int left = designToLogical(renderer, SIDE);
    statusline::drawText(renderer, Rect(left, reset.y, reset.x - left, reset.height), STATUS_FONT, status,
                         statusline::tone());
    statusline::markDrawn();
  } else {
    drawStopwatchText(timers.stopwatch);
  }
  if (timers.stopwatchUsed()) {
    icon(icon_k_x.ink, stripIconX(renderer, 3), middle, 24);
    inputfeedback::target(renderer, reset);
  }
  icon(timers.stopwatchRuns ? icon_k_pause.ink : icon_k_play.dark, stripIconX(renderer, 4), middle, 24);
  inputfeedback::target(renderer, toggle);
}

void ClockActivity::drawLink(const int fromX, const int fromY, const int toY, const int end,
                             const bool overOthers) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int sliderX = stripIconX(renderer, SLIDER_COLUMN);
  int x[4] = {fromX, std::max(fromX, D(LINK_BEND)), sliderX - D(LINK_END), sliderX - D(end)};
  int y[4] = {fromY, fromY, toY, toY};
  // `place` for each point of it, `step` apart.
  const auto walk = [&](const float step, const auto& place) {
    float at = 0;
    for (int i = 0; i < 3; ++i) {
      const float dx = x[i + 1] - x[i];
      const float dy = y[i + 1] - y[i];
      const float length = std::hypot(dx, dy);
      for (; at < length; at += step) place(x[i] + dx * at / length, y[i] + dy * at / length);
      at -= length;
    }
  };
  if (overOthers) {
    // What it crosses has a gap there.
    const int halo = D(LINK_HALO);
    walk(halo / 4.0f, [&](const float px, const float py) {
      if (px > x[2]) return;
      renderer.fillRoundedRect(static_cast<int>(px) - halo / 2, static_cast<int>(py) - halo / 2, halo, halo, halo / 2,
                               Color::White);
    });
  }
  // The dots of the lines between rows (themeDottedHLine), in panel pixels as there: a logical unit is not a whole
  // number of them.
  for (int i = 0; i < 4; ++i) {
    int width = D(1);
    int height = width;
    renderer.physicalRect(x[i], y[i], width, height);
  }
  const int dot = std::max(1, static_cast<int>(std::lround(2.0f * renderer.uiScale() / REFERENCE_UI_SCALE)));
  const GfxRenderer::PhysicalScope physical(renderer);
  walk(3.0f * dot, [&](const float px, const float py) {
    renderer.fillRect(static_cast<int>(std::lround(px)), static_cast<int>(std::lround(py)), dot, dot, true);
  });
}

void ClockActivity::drawSlider(const timers::Snapshot& timers) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int lineX = stripIconX(renderer, SLIDER_COLUMN);
  const Rect rect = track();
  const int minutes = span(timers);
  const int now = clockMinute();
  const int room = D(LABEL_ROOM);
  char text[16];
  const auto label = [&](const int x, const int y, const EpdFontFamily::Style style) {
    renderer.drawText(LABEL_FONT, x, y - renderer.getLineHeight(LABEL_FONT) / 2, text, true, style);
  };

  themeDots(renderer, themeSliderLine(renderer, rect));
  icon(icon_cc_minus.ink, lineX, D(MINUS_Y), 18);
  icon(icon_cc_plus.ink, lineX, D(PLUS_Y), 18);

  const int entry = settingTime_ ? 0 : entryMinutes(timers);
  int taken[timers::MAX + 1];
  int count = 0;
  const auto isTaken = [&](const int y) {
    return std::any_of(taken, taken + count, [&](const int other) { return std::abs(other - y) < room; });
  };
  if (entry > 0) {
    const int y = minuteY(entry, minutes);
    const int knob = D(DOT_LARGE);
    const int stub = D(STUB_WIDTH);
    renderer.fillRoundedRect(lineX - knob / 2, y - knob / 2, knob, knob, knob / 2, Color::Black);
    renderer.fillRoundedRect(lineX, y - stub / 2, D(STUB), stub, stub / 2, Color::Black);
    formatEnd(text, sizeof(text), now, entry);
    label(lineX + D(STUB + 5), y, BOLD);
    taken[count++] = y;
    dragline::knobDrawn(renderer, rect, entry * 1000 / minutes);
  }
  // The end of each timer, beside the place it has when that is taken.
  for (int i = 0; i < timers.count; ++i) {
    const timers::Timer& timer = timers.timer[i];
    const int left = minutesLeft(timer);
    if ((timer.id == chosen_ && !settingTime_) || left == entry) continue;
    int y = minuteY(left, minutes);
    if (entry > 0 && std::abs(y - taken[0]) < room) y = left < entry ? taken[0] - room : taken[0] + room;
    while (isTaken(y)) ++y;
    if (y > D(SLIDER_BOTTOM) + room / 2) continue;
    formatEnd(text, sizeof(text), now, left);
    label(lineX + D(LABEL_GAP), y, BOLD);
    taken[count++] = y;
  }
  // Every ten minutes of the clock, as far as there is room.
  int step = 10;
  for (const int next : {20, 30, 60, 120, 240}) {
    if (D(SLIDER_BOTTOM - SLIDER_TOP) * step / minutes < room * 3 / 2) step = next;
  }
  const int from = std::max(0, now);
  for (int at = (from / step + 1) * step; at - from <= minutes; at += step) {
    const int y = minuteY(at - from, minutes);
    if (isTaken(y)) continue;
    formatEnd(text, sizeof(text), now, at - from);
    label(lineX + D(LABEL_GAP), y, REGULAR);
  }

  if (settingTime_) return;
  inputfeedback::target(renderer, minusCell());
  inputfeedback::target(renderer, plusCell());
}

void ClockActivity::drawTimers(const timers::Snapshot& timers) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int minutes = span(timers);
  char text[16];
  for (int row = 0; row < ROWS; ++row) {
    const int index = firstRow(timers) + row;
    if (index >= timers.count) break;
    const Rect cell = rowCell(row);
    if (!settingTime_) inputfeedback::target(renderer, cell);
    const timers::Timer& timer = timers.timer[index];
    if (timer.id == chosen_ && !settingTime_) continue;  // it is in the entry
    const int left = minutesLeft(timer);
    const int middle = cell.y + cell.height / 2;
    formatLength(text, sizeof(text), left);
    renderer.drawText(LENGTH_FONT, D(SIDE), middle - renderer.getLineHeight(LENGTH_FONT) / 2, text, true, BOLD);
    const int end = D(SIDE) + renderer.getTextWidth(LENGTH_FONT, text, BOLD);
    drawLink(std::max(D(ROW_LINK), end + D(8)), middle, minuteY(left, minutes), 3, /*overOthers=*/false);
  }
  const int entry = settingTime_ ? 0 : entryMinutes(timers);
  if (entry == 0) return;
  const int end = D(ENTRY_X) + renderer.getTextWidth(LENGTH_FONT, entryText(timers).c_str(), BOLD);
  drawLink(std::max(D(ENTRY_LINK), end + D(12)), D(ENTRY_Y), minuteY(entry, minutes), 6, /*overOthers=*/true);
}

void ClockActivity::drawEntry(const timers::Snapshot& timers) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const Rect cell = entryIcon();
  const int iconX = stripIconX(renderer, 0) - D(1);
  const int middle = cell.y + cell.height / 2;
  if (settingTime_) {
    icon(icon_k_refresh.ink, iconX, middle, 24);
  } else if (chosen(timers)) {
    const int size = D(14);
    renderer.fillRoundedRect(iconX - size / 2, middle - size / 2, size, size, D(2), Color::Black);
  } else {
    icon(icon_k_play.dark, iconX, middle, 27);
  }
  inputfeedback::target(renderer, cell);

  const int font = settingTime_ ? TIME_FONT : LENGTH_FONT;
  const std::string text = entryText(timers);
  renderer.drawText(font, D(ENTRY_X), middle - renderer.getLineHeight(font) / 2, text.c_str(), true, BOLD);
  const int caret = D(settingTime_ ? 46 : 26);
  renderer.fillRect(D(ENTRY_X + 4) + renderer.getTextWidth(font, text.c_str(), BOLD), middle - caret / 2, D(2), caret,
                    true);
  const int dot = D(DOT_SMALL);
  themeDots(renderer, Rect(D(SIDE), D(ENTRY_LINE) - dot / 2, D(ENTRY_LINE_WIDTH), dot));
}

void ClockActivity::drawKeys() {
  for (int row = 0; row < static_cast<int>(std::size(KEYS)); ++row) {
    for (int column = 0; column < COLUMNS; ++column) {
      const Rect cell = keyCell(column, row);
      const int middle = cell.y + cell.height / 2;
      const char text[2] = {KEYS[row][column], '\0'};
      if (text[0] == '<') {
        icon(icon_k_backspace.ink, keyX(column), middle, 27);
      } else {
        renderer.drawText(KEY_FONT, keyX(column) - renderer.getTextWidth(KEY_FONT, text) / 2,
                          middle - renderer.getLineHeight(KEY_FONT) / 2, text);
      }
      inputfeedback::target(renderer, cell);
    }
  }
}

void ClockActivity::drawFoot(const timers::Snapshot& timers) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const int middle = D(settingTime_ ? WORDS_Y : FOOT_Y);
  for (int i = 0; i < COLUMNS; ++i) inputfeedback::target(renderer, footCell(i));
  if (settingTime_) {
    const char* const words[COLUMNS] = {tr(STR_CLOCK_AM), tr(STR_CLOCK_PM), tr(STR_DONE)};
    for (int i = 0; i < COLUMNS; ++i) {
      renderer.drawText(TITLE_FONT, keyX(i) - renderer.getTextWidth(TITLE_FONT, words[i], BOLD) / 2,
                        middle - renderer.getLineHeight(TITLE_FONT) / 2, words[i], true, BOLD);
    }
    const int dot = D(DOT_MEDIUM);
    renderer.fillRoundedRect(keyX(pm_ ? 1 : 0) - dot / 2, D(FOOT_TOP + 9) - dot / 2, dot, dot, dot / 2, Color::Black);
    return;
  }
  const timers::Timer* const timer = chosen(timers);
  timers::Alarm alarm = timer ? timer->alarm : alarm_;
  const uint8_t* const icons[COLUMNS] = {icon_k_speaker.ink, icon_k_vibrate.ink, icon_cc_sun.ink};
  for (int i = 0; i < COLUMNS; ++i) {
    icon(icons[i], keyX(i), middle, 22);
    if (!alarmPart(alarm, i)) continue;
    const int size = D(RING);
    renderer.drawRoundedRect(keyX(i) - size / 2, middle - size / 2, size, size, D(5) / 2, size / 2, true);
  }
}

void ClockActivity::render(RenderLock&&) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const timers::Snapshot timers = timers::snapshot();
  if (!chosen(timers)) chosen_ = 0;
  drawnState_ = shownState(timers);
  renderer.clearScreen();
  const int width = renderer.getScreenWidth();
  GUI.drawLibraryHeader(renderer, Rect{0, UITheme::getMetrics().topPadding, width, GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/false, navstrip::Place::Clock, header_, /*battery=*/true);
  drawStopwatch(timers);
  themeDottedHLine(renderer, 0, D(BODY_TOP), width, D(1));
  if (!settingTime_) {
    char text[16];
    if (!timers::formatClock(text, sizeof(text), 0)) snprintf(text, sizeof(text), "-:--");
    renderer.drawText(TIME_FONT, D(SIDE - 2), D(TIME_Y) - renderer.getLineHeight(TIME_FONT) / 2, text, true, BOLD);
    inputfeedback::target(renderer, timeCell());
  }
  drawTimers(timers);
  drawSlider(timers);
  drawEntry(timers);
  drawKeys();
  drawFoot(timers);
  renderer.displayBuffer();
}
