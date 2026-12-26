#include "ClockActivity.h"

#include <GfxRenderer.h>
#include <HalPowerManager.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cmath>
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
constexpr int FONT = UI_10_FONT_ID;
constexpr int TITLE_FONT = UI_12_FONT_ID;
constexpr int TIME_FONT = UI_RESULT_FONT_ID;
constexpr int LABEL_FONT = UI_SMALL_FONT_ID;

// Design px.
constexpr int SIDE = 16;
constexpr int BODY_TOP = 105;
constexpr int NOW_Y = 136;
constexpr int LINE_BOTTOM = 430;
constexpr int LINE_X = 262;
constexpr int LABEL_X = 283;
constexpr int FIRST_ROW = 190;
constexpr int ROW = 40;
constexpr int ROWS = (LINE_BOTTOM - FIRST_ROW) / ROW + 1;
constexpr int END_RIGHT = 166;  // of the time a timer ends
constexpr int LEADER[3] = {176, 206, 248};
constexpr int LINE_WIDTH = 2;
constexpr int NOW_WIDTH = 4;
constexpr int DOT_STEP = 7;
constexpr int CHOSEN_DOT = 16;
constexpr int LABEL_ROOM = 34;  // from one label of the line to the next
constexpr int SETTINGS_TOP = 446;
constexpr int SLIDER_HEIGHT = 48;
constexpr int QUICK_TOP = SETTINGS_TOP + SLIDER_HEIGHT + 4;
constexpr int QUICK_HEIGHT = 42;
constexpr int FOOT_TOP = 542;
constexpr int FOOT_HEIGHT = 60;
constexpr int BUTTON_WIDTH = 152;
constexpr int RING = 38;

constexpr int QUICK[] = {5, 10, 25, 45};
constexpr int QUICK_COUNT = std::size(QUICK);
constexpr int ALARMS = 3;
constexpr int SLIDER_MINUTES = 60;
constexpr int LONG_STEP = 15;     // past an hour
constexpr int SPAN_AFTER = 6;     // minutes of the line below the last timer
constexpr int DAY = 24 * 60;
constexpr uint32_t SYNC_MAX_MS = 15000;

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

bool& alarmPart(timers::Alarm& alarm, const int index) {
  return index == 0 ? alarm.sound : index == 1 ? alarm.vibrate : alarm.flash;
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

int ClockActivity::sliderMinutes(const timers::Snapshot& timers) const {
  if (dragging_ == Slider::Timer) return dragged_;
  const timers::Timer* const timer = chosen(timers);
  return timer ? minutesLeft(*timer) : minutes_;
}

ClockActivity::Body ClockActivity::body(const timers::Snapshot& timers) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  Body body;
  for (int i = 0; i < timers.count; ++i) {
    Mark& mark = body.mark[body.count++];
    mark.id = timers.timer[i].id;
    mark.minutes = minutesLeft(timers.timer[i]);
  }
  if (!chosen(timers)) {
    int at = body.count++;
    for (; at > 0 && body.mark[at - 1].minutes > minutes_; --at) body.mark[at] = body.mark[at - 1];
    body.mark[at] = Mark{0, minutes_};
  }
  const int last = body.mark[body.count - 1].minutes;
  if (last + SPAN_AFTER > body.span) body.span = last + SPAN_AFTER;

  for (int i = 0; i < body.count; ++i) {
    body.mark[i].dot = D(NOW_Y) + D(LINE_BOTTOM - NOW_Y) * body.mark[i].minutes / body.span;
  }
  // Each row beside its dot, as far as there is room; what is too close goes down, and at the end of the line up.
  const int first = std::clamp(first_, 0, std::max(0, body.count - ROWS));
  const int shown = std::min(body.count, ROWS);
  for (int i = 0; i < shown; ++i) {
    const int least = i == 0 ? D(FIRST_ROW) : body.mark[first + i - 1].row + D(ROW);
    body.mark[first + i].row = std::max(least, body.mark[first + i].dot);
  }
  int most = D(LINE_BOTTOM);
  for (int i = shown - 1; i >= 0; --i, most -= D(ROW)) {
    int& row = body.mark[first + i].row;
    row = std::min(row, most);
    most = row;
  }
  return body;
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
  const int x = designToLogical(renderer, 48);
  return Rect(x, reset.y, reset.x - x, reset.height);
}

Rect ClockActivity::timeCell() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  return Rect(0, D(BODY_TOP + 4), D(142), D(58));
}

Rect ClockActivity::syncCell() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  if (settingTime_) return Rect(0, D(FOOT_TOP), D(142), D(FOOT_HEIGHT));
  return Rect(renderer.getScreenWidth() - D(57), D(BODY_TOP + 1), D(57), D(40));
}

Rect ClockActivity::sliderRow(const int row) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  return Rect(0, D(SETTINGS_TOP + 1 + row * SLIDER_HEIGHT), renderer.getScreenWidth(), D(SLIDER_HEIGHT));
}

Rect ClockActivity::quickCell(const int index) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  // Their middles lie between those of the first and the last icon of the strip.
  const int left = stripIconX(renderer, 0) + D(20);
  const int step = (stripIconX(renderer, navstrip::COUNT - 1) - D(20) - left) / (QUICK_COUNT - 1);
  return Rect(left + step * index - step / 2, D(QUICK_TOP), step, D(QUICK_HEIGHT));
}

Rect ClockActivity::alarmCell(const int index) const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  return Rect(D(6 + 57 * index), D(FOOT_TOP), D(57), D(FOOT_HEIGHT));
}

Rect ClockActivity::button() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  return Rect(renderer.getScreenWidth() - D(BUTTON_WIDTH), D(FOOT_TOP + 6), D(BUTTON_WIDTH), D(FOOT_HEIGHT - 12));
}

// --- input ---

void ClockActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    if (settingTime_) {
      settingTime_ = false;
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
    const int most = std::max(0, body(timers::snapshot()).count - ROWS);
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
    requestUpdate();
    return;
  }
  if (timers.stopwatchRuns && timers.stopwatch != drawnSeconds_) {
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
  const auto most = [](const Slider s) { return s == Slider::Hour ? 23 : s == Slider::Minute ? 59 : SLIDER_MINUTES; };
  const auto trackOf = [this](const Slider s) {
    Rect minus, track, plus;
    themeSliderCells(renderer, sliderRow(s == Slider::Minute ? 1 : 0), minus, track, plus);
    return track;
  };
  const auto valueAt = [&](const Slider s) {
    const Rect track = trackOf(s);
    const int value = ((x - track.x) * most(s) + track.width / 2) / std::max(1, track.width);
    return std::clamp(value, s == Slider::Timer ? 1 : 0, most(s));
  };
  if (dragging_ != Slider::None) {
    if (mappedInput.isScreenTouchHeld(x, y)) {
      dragged_ = valueAt(dragging_);
      dragline::moveTo(dragged_ * 1000 / most(dragging_));
      return true;
    }
    const Slider slider = dragging_;
    dragging_ = Slider::None;
    setSlider(slider, dragged_);
    return true;
  }
  if (!mappedInput.wasScreenTouchPressed(x, y)) return false;
  for (const Slider s : {Slider::Timer, Slider::Hour, Slider::Minute}) {
    if ((s == Slider::Timer) == settingTime_ || !contains(trackOf(s), x, y)) continue;
    const int before = s == Slider::Hour     ? hour_
                       : s == Slider::Minute ? minute_
                                             : std::min(sliderMinutes(timers::snapshot()), SLIDER_MINUTES);
    dragline::begin(renderer, themeSliderTrack(renderer, trackOf(s)), before * 1000 / most(s));
    dragged_ = valueAt(s);
    dragging_ = s;
    dragline::moveTo(dragged_ * 1000 / most(s));
    return true;
  }
  return false;
}

void ClockActivity::setSlider(const Slider slider, const int value) {
  const timers::Snapshot timers = timers::snapshot();
  const timers::Timer* const timer = chosen(timers);
  if (slider == Slider::Timer && timer) timers::change(timer->id, value, timer->alarm);
  {
    RenderLock lock(*this);
    if (slider == Slider::Hour) {
      hour_ = value;
    } else if (slider == Slider::Minute) {
      minute_ = value;
    } else if (!timer) {
      minutes_ = value;
    }
  }
  requestUpdate();
}

void ClockActivity::stepSlider(const Slider slider, const int direction) {
  if (slider == Slider::Hour) {
    setSlider(slider, (hour_ + direction + 24) % 24);
  } else if (slider == Slider::Minute) {
    setSlider(slider, (minute_ + direction + 60) % 60);
  } else {
    const int from = sliderMinutes(timers::snapshot());
    const bool isLong = direction > 0 ? from >= SLIDER_MINUTES : from > SLIDER_MINUTES;
    const int to = isLong ? std::max(SLIDER_MINUTES, from + direction * LONG_STEP) : from + direction;
    setSlider(slider, std::clamp(to, 1, timers::MAX_MINUTES));
  }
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
  if (contains(syncCell(), x, y)) {
    haptic_feedback::touchAction();
    sync();
    return;
  }
  if (contains(timeCell(), x, y)) {
    haptic_feedback::touchAction();
    const int now = std::max(0, clockMinute());
    RenderLock lock(*this);
    settingTime_ = !settingTime_;
    hour_ = now / 60;
    minute_ = now % 60;
    requestUpdate();
    return;
  }
  if (y >= designToLogical(renderer, SETTINGS_TOP)) {
    tapSettings(x, y);
    return;
  }
  if (settingTime_) return;
  const Body rows = body(timers);
  const int half = designToLogical(renderer, ROW) / 2;
  for (int i = 0; i < rows.count; ++i) {
    const Mark& mark = rows.mark[i];
    if (mark.id == 0 || mark.row == 0 || y < mark.row - half || y >= mark.row + half) continue;
    if (x >= designToLogical(renderer, LABEL_X)) return;
    haptic_feedback::touchAction();
    RenderLock lock(*this);
    chosen_ = chosen_ == mark.id ? 0 : mark.id;
    requestUpdate();
    return;
  }
}

void ClockActivity::tapSettings(const int x, const int y) {
  for (int row = 0; row < (settingTime_ ? 2 : 1); ++row) {
    Rect minus, track, plus;
    themeSliderCells(renderer, sliderRow(row), minus, track, plus);
    const int step = contains(minus, x, y) ? -1 : contains(plus, x, y) ? 1 : 0;
    if (step == 0) continue;
    haptic_feedback::touchAction();
    stepSlider(!settingTime_ ? Slider::Timer : row == 0 ? Slider::Hour : Slider::Minute, step);
    return;
  }
  const timers::Snapshot timers = timers::snapshot();
  const timers::Timer* const timer = chosen(timers);
  if (contains(button(), x, y)) {
    haptic_feedback::touchAction();
    if (settingTime_) {
      // Without a change the seconds stay right.
      if (hour_ * 60 + minute_ != clockMinute()) autoclock::setByHand(hour_, minute_);
    } else if (timer) {
      timers::stop(timer->id);
    } else {
      timers::setLast(minutes_, alarm_);
      timers::start(minutes_, alarm_);
    }
    RenderLock lock(*this);
    settingTime_ = false;
    chosen_ = 0;
    requestUpdate();
    return;
  }
  if (settingTime_) return;
  for (int i = 0; i < QUICK_COUNT; ++i) {
    if (!contains(quickCell(i), x, y)) continue;
    haptic_feedback::touchAction();
    setSlider(Slider::Timer, QUICK[i]);
    return;
  }
  for (int i = 0; i < ALARMS; ++i) {
    if (!contains(alarmCell(i), x, y)) continue;
    haptic_feedback::touchAction();
    timers::Alarm alarm = timer ? timer->alarm : alarm_;
    alarmPart(alarm, i) = !alarmPart(alarm, i);
    if (timer) {
      timers::setAlarm(timer->id, alarm);
    } else {
      RenderLock lock(*this);
      alarm_ = alarm;
    }
    requestUpdate();
    return;
  }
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
  renderer.drawText(TITLE_FONT, rect.x, rect.y + (rect.height - renderer.getLineHeight(TITLE_FONT)) / 2, text, true,
                    BOLD);
  drawnSeconds_ = seconds;
}

void ClockActivity::drawStopwatch(const timers::Snapshot& timers) {
  const Rect reset = stripCell(3);
  const Rect toggle = stripCell(4);
  const int middle = reset.y + reset.height / 2;
  const char* const status = statusline::text();
  if (status) {
    const Rect slot(designToLogical(renderer, SIDE), reset.y, reset.x - designToLogical(renderer, SIDE), reset.height);
    statusline::drawText(renderer, slot, FONT, status, statusline::tone());
    statusline::markDrawn();
  } else if (timers.stopwatchUsed()) {
    icon(icon_k_stopwatch.ink, stripIconX(renderer, 0), middle);
    drawStopwatchText(timers.stopwatch);
  } else {
    renderer.drawText(TITLE_FONT, designToLogical(renderer, SIDE), middle - renderer.getLineHeight(TITLE_FONT) / 2,
                      tr(STR_STOPWATCH), true, BOLD);
  }
  if (timers.stopwatchUsed()) {
    icon(icon_k_x.ink, stripIconX(renderer, 3), middle);
    inputfeedback::target(renderer, reset);
  }
  icon(timers.stopwatchRuns ? icon_k_pause.ink : icon_k_play.dark, stripIconX(renderer, 4), middle);
  inputfeedback::target(renderer, toggle);
}

void ClockActivity::drawLine(const timers::Snapshot& timers) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const auto disc = [this](const int x, const int y, const int size, const Color color) {
    renderer.fillRoundedRect(x - size / 2, y - size / 2, size, size, size / 2, color);
  };
  const int now = clockMinute();
  const Body rows = body(timers);
  const int lineX = D(LINE_X);
  const int top = D(NOW_Y);
  const int bottom = D(LINE_BOTTOM);
  const int dot = D(DOT_SMALL);

  char text[24];
  if (settingTime_) {
    snprintf(text, sizeof(text), "%d:%02d", (hour_ + 11) % 12 + 1, minute_);
  } else if (!timers::formatClock(text, sizeof(text), 0)) {
    snprintf(text, sizeof(text), "-:--");
  }
  const Rect time = timeCell();
  const int timeWidth = renderer.getTextWidth(TIME_FONT, text, BOLD);
  renderer.drawText(TIME_FONT, D(14), top - renderer.getLineHeight(TIME_FONT) / 2, text, true, BOLD);
  if (settingTime_) {
    const int width = timeWidth + D(8);
    themeUnderline(renderer, Rect(D(14) - D(4), time.y, width, time.height), timeWidth);
  }
  inputfeedback::target(renderer, time);
  const int thick = D(NOW_WIDTH);
  const int from = std::max(D(142), D(14) + timeWidth + D(12));
  renderer.fillRoundedRect(from, top - thick / 2, lineX + dot - from, thick, thick / 2, Color::Black);

  if (!settingTime_) {
    const Rect sync = syncCell();
    icon(icon_k_refresh.ink, stripIconX(renderer, navstrip::COUNT - 1), sync.y + sync.height / 2, 20);
    inputfeedback::target(renderer, sync);
  }

  // The line, solid up to the first timer.
  const int solid = timers.count > 0 ? top + (bottom - top) * minutesLeft(timers.timer[0]) / rows.span : top;
  if (solid > top) renderer.fillRect(lineX - dot / 2, top, dot, solid - top, true);
  for (int y = top + D(DOT_STEP); y <= bottom; y += D(DOT_STEP)) {
    if (y > solid) disc(lineX, y, dot, Color::Black);
  }

  // The marks of the clock on it, as many as have room.
  int step = 15;
  for (const int next : {30, 60, 120, 240, 480}) {
    if (rows.span > 75 ? step < 30 || (bottom - top) * step / rows.span < D(LABEL_ROOM)
                       : (bottom - top) * step / rows.span < D(LABEL_ROOM)) {
      step = next;
    }
  }
  const int start = std::max(0, now);
  for (int at = (start / step + 1) * step; at - start <= rows.span; at += step) {
    const int y = top + (bottom - top) * (at - start) / rows.span;
    const int half = renderer.getLineHeight(LABEL_FONT) / 2;
    disc(lineX, y, D(DOT_MEDIUM), Color::Black);
    if (y - half < syncCell().y + syncCell().height && !settingTime_) continue;
    if (now < 0) {
      timers::formatMinutes(text, sizeof(text), at);
    } else {
      snprintf(text, sizeof(text), "%d:%02d", (at / 60 + 11) % 12 + 1, at % 60);
    }
    renderer.drawText(LABEL_FONT, D(LABEL_X), y - half, text, true, at % 60 == 0 ? BOLD : REGULAR);
  }

  for (int i = 0; i < rows.count; ++i) {
    const Mark& mark = rows.mark[i];
    const bool isChosen = mark.id != 0 && mark.id == chosen_;
    if (mark.row > 0) {
      const int y = mark.row - renderer.getLineHeight(FONT) / 2;
      int x = D(SIDE);
      if (isChosen) x += themeRowDot(renderer, x, mark.row);
      timers::formatMinutes(text, sizeof(text), mark.minutes);
      renderer.drawText(FONT, x, y, text, true, BOLD);
      int leader = x + renderer.getTextWidth(FONT, text, BOLD) + D(10);
      if (now >= 0) {
        const int end = (now + mark.minutes) % DAY;
        snprintf(text, sizeof(text), "%d:%02d", (end / 60 + 11) % 12 + 1, end % 60);
        renderer.drawText(FONT, D(END_RIGHT) - renderer.getTextWidth(FONT, text), y, text);
        leader = D(LEADER[0]);
      }
      const int px[4] = {leader, D(LEADER[1]), D(LEADER[2]), lineX};
      const int py[4] = {mark.row, mark.row, mark.dot, mark.dot};
      const int width = D(LINE_WIDTH);
      if (mark.id != 0) {
        for (int k = 0; k < 3; ++k) {
          renderer.drawLine(px[k], py[k] - width / 2, px[k + 1], py[k + 1] - width / 2, width, true);
        }
      } else {
        float left = 0;  // to the next dot
        for (int k = 0; k < 3; ++k) {
          const float length = std::hypot(px[k + 1] - px[k], py[k + 1] - py[k]);
          float along = left;
          for (; along < length; along += D(DOT_STEP)) {
            disc(px[k] + static_cast<int>((px[k + 1] - px[k]) * along / length),
                 py[k] + static_cast<int>((py[k + 1] - py[k]) * along / length), dot, Color::Black);
          }
          left = along - length;
        }
      }
      if (mark.id != 0) {
        inputfeedback::target(renderer, Rect(0, mark.row - D(ROW) / 2, D(LEADER[0]), D(ROW)));
      }
    }
    if (mark.id != 0) disc(lineX, mark.dot, D(isChosen ? CHOSEN_DOT : DOT_LARGE), Color::Black);
  }
  // On top: it can lie on a timer.
  for (int i = 0; i < rows.count; ++i) {
    if (rows.mark[i].id != 0) continue;
    disc(lineX, rows.mark[i].dot, D(CHOSEN_DOT), Color::Black);
    disc(lineX, rows.mark[i].dot, D(CHOSEN_DOT) - 2 * dot, Color::White);
  }
}

void ClockActivity::drawSlider(const int row, const char* left, const char* right, const int permille) {
  Rect minus, track, plus;
  themeSliderCells(renderer, sliderRow(row), minus, track, plus);
  themeSlider(renderer, themeSliderTrack(renderer, track), FONT, left, right, permille);
  icon(icon_cc_minus.ink, minus.x + minus.width / 2, minus.y + minus.height / 2);
  icon(icon_cc_plus.ink, plus.x + plus.width / 2, plus.y + plus.height / 2);
  inputfeedback::target(renderer, minus);
  inputfeedback::target(renderer, plus);
}

void ClockActivity::drawSettings(const timers::Snapshot& timers) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const timers::Timer* const timer = chosen(timers);
  const int minutes = sliderMinutes(timers);
  char left[24];
  char right[16] = "";
  timers::formatMinutes(left, sizeof(left), minutes);
  timers::formatClock(right, sizeof(right), timer ? timer->left : minutes * 60);
  drawSlider(0, left, right, std::min(minutes, SLIDER_MINUTES) * 1000 / SLIDER_MINUTES);

  for (int i = 0; i < QUICK_COUNT; ++i) {
    const Rect cell = quickCell(i);
    char text[8];
    snprintf(text, sizeof(text), "%d", QUICK[i]);
    themeTextButton(renderer, cell, text, TITLE_FONT);
    if (QUICK[i] == minutes) themeUnderline(renderer, cell, renderer.getTextWidth(TITLE_FONT, text, BOLD));
    inputfeedback::target(renderer, cell);
  }

  timers::Alarm alarm = timer ? timer->alarm : alarm_;
  const uint8_t* const icons[ALARMS] = {icon_k_speaker.ink, icon_k_vibrate.ink, icon_cc_sun.ink};
  for (int i = 0; i < ALARMS; ++i) {
    const Rect cell = alarmCell(i);
    const int x = cell.x + cell.width / 2;
    const int y = cell.y + cell.height / 2;
    icon(icons[i], x, y);
    if (alarmPart(alarm, i)) {
      const int size = D(RING);
      renderer.drawRoundedRect(x - size / 2, y - size / 2, size, size, D(5) / 2, size / 2, true);
    }
  }
  const char* const label = timer ? tr(STR_TIMER_STOP) : tr(STR_TIMER_START);
  themeTextButton(renderer, button(), label, TITLE_FONT);
  themeUnderline(renderer, button(), renderer.getTextWidth(TITLE_FONT, label, BOLD));
  inputfeedback::target(renderer, button());
}

void ClockActivity::drawTimeSettings() {
  char text[16];
  snprintf(text, sizeof(text), hour_ < 12 ? tr(STR_CLOCK_AM_FORMAT) : tr(STR_CLOCK_PM_FORMAT), (hour_ + 11) % 12 + 1);
  drawSlider(0, tr(STR_CLOCK_HOUR), text, hour_ * 1000 / 23);
  snprintf(text, sizeof(text), "%d", minute_);
  drawSlider(1, tr(STR_CLOCK_MINUTE), text, minute_ * 1000 / 59);

  const Rect sync = syncCell();
  const int middle = sync.y + sync.height / 2;
  icon(icon_k_refresh.ink, stripIconX(renderer, 0), middle, 20);
  renderer.drawText(FONT, designToLogical(renderer, 48), middle - renderer.getLineHeight(FONT) / 2, tr(STR_CLOCK_SYNC),
                    true, BOLD);
  inputfeedback::target(renderer, sync);
  themeTextButton(renderer, button(), tr(STR_DONE), TITLE_FONT);
  themeUnderline(renderer, button(), renderer.getTextWidth(TITLE_FONT, tr(STR_DONE), BOLD));
  inputfeedback::target(renderer, button());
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
  drawLine(timers);
  themeDottedHLine(renderer, 0, D(SETTINGS_TOP), width, D(1));
  if (settingTime_) {
    drawTimeSettings();
  } else {
    drawSettings(timers);
  }
  renderer.displayBuffer();
}
