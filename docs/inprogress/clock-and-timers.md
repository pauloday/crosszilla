# Clock, timers and stopwatch

Work in progress. This directory holds the approved design, so that anyone can finish the work. Delete it when the
feature is done and `docs/usage.md` and `docs/ui-feedback.md` describe it.

All sizes are design px (342 x 608), see `designToLogical()`.

## Status

- [x] Timers and stopwatch service, alert, sleep, clock icon: merged in PR 50
- [x] Second design of the clock screen and the clock icon, below
- [x] Simulator check (not in it: sound, vibration, sync over Wi-Fi)
- [ ] A check by a human on the device: sound, vibration, flash, sleep, battery cost, the drag of the slider

Built differently from the pictures: the times beside the slider are all 16, the ones of timers semibold.

## Clock screen

![Clock screen](clock-screen.png)

It opens with a tap on the clock icon.

- **Stopwatch**, in the row under the icon strip: its time ("0:00", size 28), play or pause under the speaker, and reset
  (X) left of it while it is used. No laps.
- **The time**, size 58. A tap sets it, see below.
- **Timers**: the time left ("0:28", size 28), three rows of 46, more scroll. A fine dotted line goes from each to the
  minute it ends on the slider.
- **Slider**: runs down from now, under the speaker, with minus above and plus below it. It covers 62 minutes, or 4 more
  than the longest timer. Every ten minutes of the clock is beside it, and in bold the ends of the timers. The knob
  points right to the end of the timer that is entered.
- **Entry**: play, then the length that is entered, on a dotted line. It is linked to the knob, and the lines it crosses
  have gaps there. The two last of three or four digits are the minutes; ":" is there for who prefers it.
- **Keys**, always there: the columns are under the first and the fourth icon of the strip, and between them.
- **Sound, vibrate, flash** in the same columns. A ring means on. Each timer has its own.
- **A tap on a timer** moves it to the entry, and play becomes stop. What is entered changes it at once. A tap on its
  empty place leaves it. Timers have no pause.
- **Setting the time**: it moves to the entry in its big size, and the timers move up. The two arrows in place of play
  get it over Wi-Fi. Below the keys are am, pm (a dot above the one that is set) and Done.

## Clock icon

![Clock icon](clock-icon.png)

It replaces the battery on every screen that shows it, the light row included.

- A circle 38 wide, as wide as the rings of the light row, centered on the book column. Its border is 2 wide and solid
  from the bottom to the battery level, like a cup.
- 12, 3, 6 and 9 are always there: drops 4.8 wide with a round back at the border and the point toward the middle. The
  other hours are lines on the solid border, and dots of 3 where it is empty.
- Hour hand 7.2 long and 2.3 wide, minute hand 10.6 long and 1.6 wide.
- A bolt left of it while charging.
- A dot of 8 on the border at the minute the next timer ends, in its last hour only. The hours that it
  would touch are left out.
- While no time is set the battery stays as it is, also while a timer runs.
- Tap it, clock or battery, to open the clock screen. There it is a battery with the percent in it.

### Running stopwatch in the icon strip

While the stopwatch runs, its time with seconds ("3:42", "12:05", "1:03:42") is above the icon of the open
screen, in place of the ring around it: size 13 bold, centered on the icon, baseline at y 14.

## Timer alert

![Timer alert](timer-alert.png)

A white bar at the bottom of any screen, y 496 to 608, with a dotted hairline above it.

- "25 minutes are up" (size 20, bold), the time since then ("+0:42"), and Stop at the right.
- Below that a slider like the one for brightness, 0 to 30 min, labelled "More time" at zero.
- Dragging it fills the line up to the finger. Lifting the finger shows the time ("10 min") and Stop becomes Start.
  Nothing starts again before Start is tapped.
- A touch on the bar ends the sound and the vibration. The bar stays until Stop or Start is tapped.
- The page above it still works.
- Sound, vibrate and flash follow the settings of the timer. Flash inverts the screen.

## Sleep

The board powers off in sleep (`HalPowerManager::startDeepSleep()`) and no timer can wake it. While a timer runs the
device stays on and only the screen sleeps, like `src/activities/audio/AudioSleep`. The battery cost is not measured.

## Open questions

- How a timer shows while no time is set.

Decided while building, to be judged on the device:

- On a screen with a keyboard the bar is right above the keys.
- The alarm pauses audio that plays, and it goes on after the alarm.
- The noise ends by itself after 5 minutes, the flash after 1 minute.

## Where things are

The new code: `src/timers/` (service and alarm sound), `src/activities/clock/`, `src/components/ClockFace`,
`src/components/TimerAlert`. What it was built on:

| What | Where |
| --- | --- |
| Icon strip, place ring, battery cell | `src/components/theme/StatusBar.cpp`: `stripRow`, `placeMark`, `batteryLabel`, `stripAction` |
| Battery outside `stripRow` | `src/activities/reader/ReaderToolbarUi.cpp`, `src/activities/util/FrontlightPanelActivity.cpp` |
| Sliders, rings, text buttons | `src/components/theme/ControlCenter.cpp`: `themeSlider`, `themeRing`, `dottedRing`, `ringCell`, `themeTextButton` |
| Dragging a slider | `src/components/DragLine.h`: `begin`, `moveTo` |
| Drawing over any screen | `src/activities/ActivityManager.cpp`: after `currentActivity->render()` in `renderTaskLoop()` |
| Touches before any screen | same file, `loop()`, before the strip taps |
| Quick redraw of a rectangle, for the seconds | `GfxRenderer::displayPress()` |
| Work that goes on over all screens | `src/util/BackgroundService.h` (6 places, 3 used) |
| Time, zone, sync | `src/util/AutoClock.h`, `lib/hal/HalClock.h`, `src/network/WifiSwitch.h` |
| Vibration | `src/HapticFeedback.h`, `lib/hal/HalHaptics.h` |
| Sound | `src/audio/AudioOutput.h`, `src/audio/AudioPlayer.h` |
| Sleep | `src/main.cpp`: `enterDeepSleep()` and the auto-sleep in `loop()` |
| Icons | `assets/ui/icons/`, made into `src/components/icons/` by a script in `scripts/`. Vibrate is new |

Store a timer as the UTC time it ends, not as time left, so that it is right after a restart. A change of the clock
(by hand or by sync) has to move the running timers and the stopwatch by the same amount.
