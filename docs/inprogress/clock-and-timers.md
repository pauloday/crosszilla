# Clock, timers and stopwatch

Work in progress. This directory holds the approved design, so that anyone can finish the work. Delete it when the
feature is done and `docs/usage.md` and `docs/ui-feedback.md` describe it.

All sizes are design px (342 x 608), see `designToLogical()`.

## Status

- [x] Design approved, except setting the time by hand (see [Open questions](#open-questions))
- [x] Timers and stopwatch service, kept over a restart
- [x] Clock screen
- [x] Clock icon in place of the battery, stopwatch time in the icon strip
- [x] Timer alert: bar, sound, vibration, flash
- [x] Setting the time by hand, sync over Wi-Fi
- [x] Only the screen sleeps while a timer runs
- [x] Simulator check (not in it: sound, vibration, sync over Wi-Fi)
- [ ] A check by a human on the device: sound, vibration, flash, sleep, battery cost

Built differently from the pictures: the big time is 42, the size of the result font of the calculator, so that no other
font size has to be loaded. Plus goes in steps of 15 past an hour. A charge of 100 has no percent sign.

## Clock screen

![Clock screen](clock-screen.png)

The day is a line. It opens with a tap on the clock icon.

### Header row: the stopwatch

The row under the icon strip, y 57 to 105, with a dotted hairline below it.

- Stopped at zero: the title "Stopwatch" at x 16, size 20 bold, and play in column 5, where other screens have record
  or plus.
- Running: the stopwatch icon at x 28.5, the elapsed time at x 48 ("3:42"), reset (X) in column 4, pause in column 5.
- Paused: the same, with play instead of pause.
- No laps.

### Body: the line

y 105 to 446.

- The time, size 48, x 14, baseline 154. A thick "now" line goes from it to the vertical line at x 262, at y 136.
- The sync icon at the top right (about x 317, y 123) gets the time over Wi-Fi.
- The vertical line is dotted and linear in time: now at y 136, its end at y 430. It covers the time to the last timer
  plus 6 minutes, and at least 60 minutes.
- Marks at each half hour, or each 15 minutes when the line covers 75 minutes or less. Whole hours are bold.
- The line is solid from now to the first timer.
- Each timer is a large dot on the line. Its row on the left has the time left ("3 min", bold, x 16) and the time it
  ends (right-aligned at x 166). A leader line joins the row and the dot (x 176, 206, 248, 262).
- Rows are at least 40 apart. When timers end close together the rows fan out and the dots stay where they are. About
  seven rows fit; more scroll.
- An open circle with a dotted leader is the timer that Start would add. It follows the slider.
- Tap a row to select it: a dot and an indent, and a bigger dot on the line. The settings below then change that timer
  and Start becomes Stop. Tap it again to deselect it.

### Settings, always visible

y 446 to 608.

- A slider like the one for brightness: minus, the length ("25 min"), the time it ends, plus. It covers 0 to 60 min.
  Plus goes on past an hour.
- Quick times 5, 10, 25 and 45. The one that is set is underlined.
- Sound, vibrate and flash at x 34.5, 91.5 and 148.5: a ring means on. Each timer has its own.
- Start, at about x 266, bold and underlined.

## Clock icon

![Clock icon](clock-icon.png)

It replaces the battery on every screen that shows it, the light row included.

- A circle 38 wide, as wide as the rings of the light row (`LIGHT_RING`), centered on the book column.
- Black fills it from the bottom to the battery level, like a cup. No outline. The empty part has a dotted border:
  20 dots of 3 at radius 17.5 (`dottedRing`), without those closer than 3 to the level.
- Hour hand 7.2 long and 3 wide, minute hand 12 long and 2.2 wide. They change color at the battery level.
- A bolt left of it while charging.
- With a timer: a wedge of the opposite color, radius 14.5, from the minute hand to the minute the timer ends. Its first
  edge takes the place of the minute hand. The hour hand changes color inside it, and all of it changes at the battery
  level. It shows the next timer to end, in its last hour only.
- While no time is set the battery stays as it was before this change, also while a timer runs (how a timer shows
  without a time is not decided yet).
- Tap it, clock or battery, to open the clock screen.
- On the clock screen it is a battery with the percent in it instead, 34 x 23 plus the cap. No place dot.

### Running stopwatch in the icon strip

While the stopwatch runs, its time with seconds ("3:42", "12:05", "1:03:42") takes the place of the dot above the icon
of the open screen: size 13 bold, centered on the icon, baseline at y 14.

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

- Setting the time by hand is a proposal, the last picture of the clock screen: tap the time to underline it, and the
  settings become an hour slider, a minute slider, Sync and Done. Not approved yet.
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
| Icon strip, place dot, battery cell | `src/components/theme/StatusBar.cpp`: `stripRow`, `placeDot`, `batteryLabel`, `stripAction` |
| Battery outside `stripRow` | `src/activities/reader/ReaderToolbarUi.cpp`, `src/activities/util/FrontlightPanelActivity.cpp` |
| Sliders, rings, text buttons | `src/components/theme/ControlCenter.cpp`: `themeSlider`, `dottedRing`, `ringCell`, `themeTextButton` |
| Dragging a slider | `src/components/DragLine.h`: `begin`, `moveTo` |
| Drawing over any screen | `src/activities/ActivityManager.cpp`: after `currentActivity->render()` in `renderTaskLoop()` |
| Touches before any screen | same file, `loop()`, before the strip taps |
| Quick redraw of a rectangle, for the seconds | `GfxRenderer::displayPress()` |
| Work that goes on over all screens | `src/util/BackgroundService.h` (6 places, 3 used) |
| Time, zone, sync | `src/util/AutoClock.h`, `lib/hal/HalClock.h`, `src/network/WifiSwitch.h` |
| Vibration | `src/HapticFeedback.h`, `lib/hal/HalHaptics.h` |
| Sound | `src/audio/AudioOutput.h`, `src/audio/AudioPlayer.h` |
| Sleep | `src/main.cpp`: `enterDeepSleep()` and the auto-sleep in `loop()` |
| Icons | `assets/ui/icons/`, made into `src/components/icons/` by a script in `scripts/`. Vibrate and stopwatch are new |

Store a timer as the UTC time it ends, not as time left, so that it is right after a restart. A change of the clock
(by hand or by sync) has to move the running timers and the stopwatch by the same amount.
