# UI feedback: how it works and what is left

The only target is the Metalio E-Ink 4 Plus (ESP32-S31), environment `metalio_eink4_plus`. The gray and its
colors were changed after a device test and have to be looked at again.

## What is implemented

### Standalone project

- `platformio.ini` configures only `metalio_eink4_plus`; desktop, simulator, Android, and other board targets are not part of this project.
- Project identity and update settings are local. An empty `release_url` disables update checks before Wi-Fi setup or parser allocation.
- Build products stay in this directory's `.pio/` and `.cache/` directories.
- Required application, SDK, EPDiy, and Lucide sources are included with attribution and revision pins. See [Vendored module pins](submodules.md) and [Attribution](../ATTRIBUTION.md).

### Interaction feedback

- While the finger is on a control, it has a gray outline, 3 design px wide, along the inside of its exact touch area. When
  the finger lifts and the action starts, the whole area turns gray and stays gray until the action is finished: that
  means "the input was received and is being worked on". Each of the two is one quick frame. A white
  control turns light gray (level 5) with its text and icon in black, a black one dark gray (level 10) with them in white.
  `inputfeedback::show()` in `src/components/InputFeedback.cpp` does it.
  Both have the same gray: the frame that fills the control drives the outline again as well (`redrivePressGray()` in
  `EpdiyDriver.cpp`), because a gray that is left alone darkens while the panel is scanned.
- The panel redraws as little as it can (`EpdiyDriver.cpp`). A press changes only the pixels of its control
  (`GfxRenderer::displayPress()`) and does not hold up the action; where the panel cannot draw it alone, there is no
  gray, never a whole frame for it. Grays that replace ink are pushed straight to their level, which takes 16 phases
  instead of 27; images with larger gray areas keep the exact table. Every frame scans all rows of the panel: with a
  scan of only the changed ones, page turns did not show.
  A menu that opens, changes or closes over a page (`GfxRenderer::displayMenu()`) pushes every gray straight to its
  level and takes 11 phases; only level 3 is exact, and takes 17.
- A frame that found the panel without power is drawn again as it was, not as a clear of the whole screen. The processor
  goes back to full speed before the panel's power comes up (`loop()`): a clock change in between can break the power-up.
  It stays at full speed while a finger is down, however long, because the panel cannot be fed at the low one.
- FreeInkUI controls get this from `UiAppHost`. Everything else registers its rect with `inputfeedback::target()` while
  it draws, after drawing the control: the icon strip, header buttons, segments and breadcrumbs, the library, wide list buttons, the keyboard's
  header keys, quick settings, floating buttons, and the audio, note, tap target and screen offset screens. Letter keys
  keep their own faster path. Tracks that follow the finger (scrubbing, sliders, maps) are left out, and so
  is the page beside a menu, where a tap closes the menu (`UiAppHost::quietAction`).
- A slider (light, font size, margins, volume, map zoom) is drawn once, when the finger lifts. Until then its dotted line
  fills in from the knob to where the knob will be after the lift, and it stays so until the frame with the new value.
  A slider calls `dragline::begin()` (`src/components/DragLine.cpp`) when the finger lands on its track and
  `dragline::moveTo()` while it is down, and asks for a frame when it lifts; `ActivityManager` does the rest.
  A frame can still be drawn during a drag, and it moves the knob: `themeSlider()` reports where, and the line starts there.
- The icon strip, the quick settings, the settings screen and the menu tiles are grids from edge to edge: cells
  (`themeCell()`) without lines between them. So are the tiles of the files, audio and player
  screens, and the bars of tabs at the bottom of the library and wiki and in the book details. A cell that is on or selected has a black
  line under its icon or text (`themeUnderline()`), as has the chosen option of a picker or a text setting. In the icon
  strip a triangle from the top edge of the screen points down at the open place instead (`placePointer()`). The sliders
  (light, font size, margins, volume) are like a radio dial: a line of dots, 3 design px each, with a 12 design px knob on it at
  their value and a 4 design px needle up from the knob; the text under the needle is white (`themeSlider()`).
- A switch is a black circle, at the right end of a solid line when it is on and at the left end of a dotted one when it
  is off, as the line of a slider is dotted until a drag fills it (`readerToggle()`).
- The quick settings are, below the icon strip: a row with a bulb, the cool light (a snowflake), the link (a chain), the
  warm light (a flame), invert and the battery, then a slider for each light that is on (`QuickSettings`). The bulb turns both
  lights on, linked, with one slider and a brightness of their own; when any light is on, it turns all off. What was
  tapped has a solid ring and what is on through it a dotted one: with the bulb on, the lights have dotted rings and dots
  join them; with a light on by itself, the bulb has the dotted ring. A tap on a light while they are linked first
  brings back what each was before the link, on or off and how bright, and then turns that light on or off. The link
  links them as the bulb does, or only brings that back. The light button or a double tap on Home turns both off and
  brings back what was on. Invert has a solid ring while the screen is inverted. These buttons show no
  press, as the light or the screen changes at once. Auto warmth keeps the brightness of the brighter light and sets the other; a switch or slider pauses it
  until its next step.
- The battery lies on its side with the percentage inside, white over the filled part; a bolt is before it while it
  charges. It has one place, at the right of the row under the icon strip (`themeBattery()`): in the quick settings,
  on the files and audio screens, in their lists and in the player.
- While the radio is on, the quick settings have a line under the sliders: what uses it (an open screen for Wi-Fi, the
  headphones, or the page turner), when it goes off by itself, and an X that ends it (`RadioUse`). Only one of the three
  runs at a time, so there is one line at most, and none when the radio is off. The X closes the screen that uses Wi-Fi;
  the page turner stays off until a book is opened. A menu over a book, map or article leaves the line out when there
  is no room for it above the sheet.
- Texts, switches, the battery, arrows and the minus and plus of a slider start 16 design px from the side of the screen,
  and so do the 24 px boxes of the other icons. An icon that is narrower than its box is moved to fit
  (`themeSliderCells()`, `readerBackRect()`). On a landscape screen two light sliders stand side by side.
- The menu over a book, map or wiki article has from top to bottom: the icon strip, the quick settings, the
  page, its tiles, a line with the progress, and the title below that. A title that is too long for one line goes on
  below it. The book and the wiki article always have a progress bar at the very bottom, in the same style: the thickness
  set in the reader's status bar settings is for both. The text settings sheets, which need the page
  above them, have no strip.
  A sleeping reader that keeps the page has its title and "Off" in the same place, white on black.
- List rows have no box. Icons alone have no border. Sheets do not dim the page behind them; a line
  along their edge sets them apart.
- A quick frame could draw only black and white, so a gray press on white paper did not show on the panel.
  `EpdiyDriver.cpp` now draws the press gray in it as well. The calibration table reaches that gray through black, which
  showed as a black flash, so the quick frame has its own way: one to three pushes from whatever is on the glass straight
  toward the gray. Their number (`kQuickGrayLightPushes`, `kQuickGrayDarkPushes`) is an estimate that only the device can confirm.
  Every quick frame ends with a phase that drives nothing (`kQuickPhases`): a frame that ends on a push leaves the pixels
  charged, and the whole screen turns grayer.
  The keyboard leaves that phase out so that typing is not slower (`setQuickSettles()`). The normal frame that it draws
  about a second after the last key ends with one, and so does the next screen's first frame.
- The map ends above a bar with the zoom slider, in the style of the light sliders (`themeSlider()`). The map is drawn
  once, when the finger lifts; after a tap on the slider the knob moves first, in a quick
  frame of its own. After a drag the filled line of the slider stays until the new map is there.
- A map drag draws a circle where the finger landed. On release a straight arrow goes from it to the finger, with a
  circle around its end too, until the moved map is drawn. On the moved map the circle stays around the end for a
  moment, over the place that was grabbed. All of it is dots, in the darker gray that a
  quick frame can draw, with white around them against dark parts of the map.
  Nothing follows the finger, but a small arrow in the first circle turns to point at it. The quick frames that turn it
  cannot put back grays, so the map in that circle is black and white until the next whole frame. Letting go inside the
  circle leaves the map where it was. A pinch has the same circle and arrow where each finger landed. It begins when a
  second finger lands, also during a drag, which it ends. The map zooms when both fingers are up. After zooming out, in
  any way, a dotted box shows for a moment what filled the screen before. After a pinch that zooms in, its circles stay
  for a moment over the same places on the map, as much larger as the map. This is `MapDragMark`, separate from the
  global feedback token.

### The rules of a press

`src/components/FeedbackState.h` holds them, apart from the drawing:

- One press at a time. A newer press replaces an older one, and an old token cannot end a newer press.
- Frames wait while the finger is down. A frame that waited is always drawn afterwards.
- A press ends at the end of the loop pass in which the finger is gone. The action of a tap runs in that pass, however
  long it takes. A swipe, a long press, a second finger or a cancelled action cannot leave gray behind.
- A frame drawn while the action still runs (its progress, `requestUpdateAndWait()`) puts the gray back on the control if
  the screen still shows it (`redrawn()`). The render task gives a tap up to 300 ms to finish first, so that a short
  action takes one frame.
- When the action opens another screen, the gray stays until that screen is drawn.
- The render lock cannot be taken twice by one task: the device then stops for good. The simulator does not show it.
- Work that goes on after the pass calls `hold()`, and `complete(token)` when it is finished: the Wi-Fi tile until the
  network is connected or cannot be (at most 20 s), and the podcast and audiobook search.
- Before a frame is drawn, the pixels under the gray are put back, for screens that redraw only a part.

## Remaining work

1. **Device test**, with the checklist below. Hardware is the only place where the gray and its speed show.
2. **Design review on the device**: the grids, list spacing, gray contrast, both orientations.
3. **Map buttons**: the + and − of the zoom slider and the name bar act on touch but have no press gray. Painting over the map needs
   `mapInFrame_` in `OfflineMapActivity` to be cleared, or the next drag starts from a wrong picture.
4. **Code review and the owner's acceptance.** The four independent reviews of the earlier handoff were not done.
5. **Vendored modules**: convert them to submodules when the project wants that; see [Vendored module pins](submodules.md).

## Checks done without a device

| Check | Result |
| --- | --- |
| Firmware build | Passed before the map drag change was merged: app image 6,400,288 of 6,553,600 bytes, RAM 120,576 of 327,680. `Build firmware` on GitHub builds every pull request. |
| Press rules | 11 host tests, including every sequence of seven input steps: none leaves gray or loses a frame. |
| Panel driver | The SDK's EPDiy policy test passed, with added cases for the press gray from every level. |
| SDK patch | Applies forward to the pinned sources and in reverse to `freeink-sdk/`. |

The host tests are not part of this repository. They are in the git history, in the commit "refactor: make the
standalone firmware the project root" (`test/input_feedback`, `test/freeink_sdk`).

## Device acceptance checklist

- Touch-down gives visible feedback in the exact action area before slow work finishes.
- The grey area remains for pending work and clears after success, failure, cancellation, and navigation.
- No sequence leaves stuck grey or permanently blocks rendering, including long press, multi-touch, direct control-to-control movement, and late async completion.
- Targets are large enough, rounded controls look intentional, and both orientations work.
- Map dragging and scrubbing remain continuous, and the dotted drag circles and arrow are easy to see over the map, and leave no ghost after the map moves (also in night mode).
- Real network, library, and download actions clear their feedback only when the work actually finishes.
