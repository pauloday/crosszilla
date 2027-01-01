# UI feedback: how it works and what is left

The only target is the Metalio E-Ink 4 Plus (ESP32-S31), environment `metalio_eink4_plus`. The press
was changed after a device test and has to be looked at again.

## What is implemented

### Standalone project

- `platformio.ini` configures only `metalio_eink4_plus`; desktop, Android, and other board targets are not part of this project. `test/ui/` runs the screens on a computer for [screenshots](screenshots.md) only.
- Project identity and update settings are local. An empty `release_url` disables update checks before Wi-Fi setup or parser allocation.
- Build products stay in this directory's `.pio/` and `.cache/` directories.
- Required application, SDK, EPDiy, and Lucide sources are included with attribution and revision pins. See [Vendored module pins](submodules.md) and [Attribution](../ATTRIBUTION.md).

### Interaction feedback

- While the finger is on a control, it has a right angle in each corner, just inside its touch area, 3 design px thick.
  When the finger lifts and the action starts, a dot is added inside each angle, as far inside it as it can be
  without white between them, and both stay until the action is finished: that means "the input was received and is being worked on". They are black, or white on a black control, and each of the two
  takes one quick frame. `inputfeedback::show()` in `src/components/InputFeedback.cpp` does it. There is no gray in it:
  large gray areas come out uneven on the panel.
- A finger that leaves its control, by more than 20 design px, cancels the tap and the long press, also when it comes back
  (`MappedInputManager::cancelTap()`). The contact can still be a swipe. The angles go with the frame that the swipe asks
  for, or after 200 ms with a quick frame of their own. The same happens on a control when the finger moves so far that its
  lift would be no tap.
- The panel redraws as little as it can (`EpdiyDriver.cpp`). A press changes only the pixels of its control
  (`GfxRenderer::displayPress()`) and does not hold up the action; where the panel cannot draw it alone, there is no
  mark, never a whole frame for it. Grays that replace ink are pushed straight to their level, which takes 16 phases
  instead of 27; images with larger gray areas keep the exact table. Every frame scans all rows of the panel: with a
  scan of only the changed ones, page turns did not show.
  A menu that opens, changes or closes over a page (`GfxRenderer::displayMenu()`) pushes every gray straight to its
  level and takes 11 phases; only level 3 is exact, and takes 17.
- A frame that found the panel without power is drawn again as it was, not as a clear of the whole screen. The processor
  goes back to full speed before the panel's power comes up (`loop()`): a clock change in between can break the power-up.
  It stays at full speed while a finger is down, however long, because the panel cannot be fed at the low one.
- FreeInkUI controls get this from `UiAppHost`. Everything else registers its rect with `inputfeedback::target()` while
  it draws, after drawing the control: the icon strip, header buttons and segments, the library, the keyboard's
  header keys, quick settings, and the audio, note, tap target and screen offset screens. Letter keys
  keep their own faster path. Tracks that follow the finger (scrubbing, sliders, maps) are left out, and so
  is the page beside a menu, where a tap closes the menu (`UiAppHost::quietAction`).
- A slider (light, font size, margins, volume, map zoom) is drawn once, when the finger lifts. Until then its dotted line
  fills in from the knob to where the knob will be after the lift, and it stays so until the frame with the new value.
  A slider calls `dragline::begin()` (`src/components/DragLine.cpp`) when the finger lands on its track and
  `dragline::moveTo()` while it is down, and asks for a frame when it lifts; `ActivityManager` does the rest.
  The line is near-black, so it can grow every 110 ms; where it gets shorter the dots under it are drawn again, which
  takes 230.
  A frame can still be drawn during a drag, and it moves the knob: `themeSlider()` reports where, and the line starts there.
- A page that is read (a book or a wiki article) has no control under the finger, so a light gray dot at each side of the
  screen shows it instead, at the height where the finger landed (`src/components/SideMark.cpp`). It is a large dot of
  which the half on the screen shows, behind the text. A tap has only the dots. A finger that moves sideways draws a line
  out of the dot at the opposite side, the edge of the page that turns, both ways along it. The line and its dot turn
  near-black when the lift would turn the page, however slow the drag is. One that moves up or down draws a line from
  both dots to where it is. These are the two shades that a quick frame draws in few scans, also with three shades, and both sides
  are drawn in one frame that changes only them
  (`GfxRenderer::displayPressPair()`). They are only drawn on blank paper of a page with its gray levels: there are none
  where a picture reaches the side, or without text smoothing.
- A drag up or down on a page that is read moves its text by as much when it ends, to the nearest whole line
  (`src/activities/reader/MovedPages.cpp`). The pages of a chapter or an article are then one strip: the screen starts at
  a line of one page and goes on with the next. It does not go past the first and the last line of the strip. A page turn
  goes on from there, a jump shows the page as it was laid out. One below 45 design px in less than 0.3 seconds is a tap that
  drifted.
- The vibration intensity is a slider in its row of the settings list, 20 to 70 ms (`SettingsActivity::handleSlider()`).
  That is how long the motor runs for a touch: it is only on or off, so length is all there is. The new value is played
  when the finger lifts. A finger that goes up or down on the slider turns the page instead.
- What a settings row did ("Cache cleared") stands in that row as its value for three seconds (`SettingsActivity::noteInRow()`),
  as a note over the icon strip would hide icons, and the title of the screen that opens next.
- A list turns pages and does not scroll, as nothing can move on e-paper without losing the place (`ListPager`). A list that
  fits has one page and no page line. `pageRows()` divides the rows, which can differ in height, so that no row is cut off.
  The page line is a row of 47 design px under them: a part for each page, solid for the one on screen, with the letters
  or the number of the page under it, and an arrow at each side unless it leads nowhere. It shows five pages; three small
  dots at an end stand for the others. Letters are only there in a list that goes by the alphabet; on the files screen,
  that is a folder with only folders or only files in it. A tap on the solid part or the small dots opens a grid over the
  lower rows with every letter that a name starts with, or the page numbers. It has nothing in it that leads nowhere, and
  a tap beside it puts it away. A swipe to the left or up is the next page, wherever it is on the screen. The page keys
  move the selection, and the page goes with it. The books screen always has three books on a page, and its
  page line is higher, to start where the third one ends.
- The audio screen (`AudioHomeActivity`) has the picture of what plays, its name in the form "title - *artist*" and the
  line of where it is, which is solid up to the dot while it plays and dotted while it is paused. The volume runs down
  beside the picture, with the handle of the clock screen. Below is one of two views, which the first two icons of the
  foot choose: the next and the previous song, chapter or downloaded episode of the show, or three rows of what else was
  heard lately, with a page line of 40 without numbers. The other icons of the foot open music, audiobooks, podcasts
  and recordings. They stand in the columns of the icon strip, with the same ring.
- The icon strip, the quick settings and the menu tiles are grids from edge to edge: cells
  (`themeCell()`) without lines between them. So are the foot of the audio screen, the tiles of the
  player screen, and the bar of tabs in the book details. A cell that is on or selected has a black
  line under its icon or text (`themeUnderline()`), as has the chosen option of a picker or a text setting. In the icon
  strip a ring around its icon marks the open place instead (`placeMark()`), the same as in the quick settings. The line
  of a ring is as thick as the lines of the icons (`themeRing()`). The sliders
  (light, font size, margins, volume) are like a radio dial: a line of dots, 3 design px each, with a 12 design px knob on it at
  their value and a 4 design px needle up from the knob; the text under the needle is white (`themeSlider()`).
- The settings screen is one list with every setting (`SettingsListActivity`), in which each section starts a page. Its page
  line is always there and has a part for each section with its icon under it; a smaller dot divides a section that has more
  pages. A tap on a section goes to its first page, and on the open one to its next. The arrows and swipes go on into the
  next section. The buttons have a page of their own, Button mapping in Controls: the drawing of the device
  with its numbered buttons takes all that their rows leave of the screen.
- The keyboard is one height for every layout, a grid from edge to edge in black and white with nothing between the
  keys (`Theme::drawKeyboard()`). English and web addresses have ten equal columns, with keys that move the cursor. The
  microphone and the key that turns the screen take their columns from the space key. Shift and 123 are underlined while
  they are on, the microphone while it listens, and Done always. Every key acts when the finger
  lands, and its lift does nothing, wherever it is. The key has right angles in its corners, without the dots, until the
  next one or until the typing pauses. Held, letters, signs, space, backspace and the cursor keys repeat
  (`KeyboardEntryActivity::holdLanded()`); a letter that no key types, such as the Ukrainian ґ, comes with a hold instead.
- The home screen of the local internet is the keyboard with other things around it (the embedded mode of
  `KeyboardEntryActivity`): a search line on top, a list, and above the keys a bar of five icons without labels, which
  moves to the bottom of the screen with the keys away. The chosen icon has a circle, like the one in the icon strip
  (`LocalStrip`). The order is fixed: communication, reference, calculator, sources, connections.
- In a list of several sources the icon at the left says which one a row is from. A dot at the right end of a row's
  second line marks an unread message (`ListRowSpec::unread`).
- The icon of the local internet is the only one in the icon strip that changes: `navstrip::icon()` picks one of six
  clouds, for connected, not connected and downloading, each with and without a dot for unread messages.
- What a screen does as a whole is an icon at the right of its header (`Theme::drawActionHeader()` and
  `headerActionTapped()`), not a button on the screen. A message screen says what the icon will do. Only a choice between
  two things that each need their own text has buttons under the texts (`KOReaderSyncActivity`).
- The page line in the local internet has no numbers and is lower (`ListPager::setNumbers()`, `localstrip::pagerHeight()`).
- A text is a bubble: with a solid border at the right for your own, and with a dotted one at the left for the others'.
  The bubbles turn in pages like a list.
- What is typed, text or a number, stands on a dotted line without a box, whether the keys are open or not
  (`themeEntryLine()`).
- The slider of the clock screen runs down: a track that is higher than wide is one for `DragLine` and
  `themeSliderLine()` too. It moves in minutes when dragged; a tap goes to an end at a full five minutes.
- Dots have three sizes, in `Theme.h`: small (3 design px) for the dots of a line, medium (8) to mark a spot, such as
  the corners of a pressed control or the ends of a chapter, and large (12) for a handle. Use one of these
  for a new dot. A medium dot before the title marks the chosen row of a list (`themeRowDot()`). Only the 1 px dots of the lines between rows and the places on the map are not among them.
- A switch is a black circle, at the right end of a solid line when it is on and at the left end of a dotted one when it
  is off, as the line of a slider is dotted until a drag fills it (`readerToggle()`).
- The quick settings are, below the icon strip: a row with a sun, the warm light (a flame), an "&", the cool light
  (a snowy mountain), invert and the battery, then a slider for each light that is on (`QuickSettings`). The first four choose what
  shines, one of them at a time: the sun both lights linked, with one slider and a brightness of their own; the
  flame or the mountain that light alone; the "&" both, each with its own brightness. A tap on what is already chosen
  turns the light off (`HalFrontlight::toggle()`). The one that is chosen has a ring. A
  line joins the "&" to both lights: dotted, and solid while the "&" is chosen, when both lights have a dotted ring. The light button or a double tap on Home turns the light off and brings back what
  was on. Invert has a ring while the screen is inverted. These buttons show no
  press, as the light or the screen changes at once. Auto warmth keeps the brightness of the brighter light and sets the other; a switch or slider pauses it
  until its next step.
- Once the time is known the battery is a clock (`ClockFace`): the hands, and a border that is solid from the bottom to the
  charge. 12, 3, 6 and 9 are drops, the other hours lines on the border and small dots above it, with a medium dot at the minute the next timer ends, in its last hour. It opens the clock screen, where it is a larger battery with the percentage (`batteryLabel()`). While it charges, a bolt takes the place of the drop at 12. While
  the stopwatch runs its time above the open place replaces the ring (`stripTick()`).
- A timer that is up has a bar over the foot of any screen, above the keys of a keyboard (`TimerAlert`). It stays in
  the framebuffer until the next render, so a screen that draws on a page it has shown already, outside of `render()`,
  calls `GfxRenderer::liftOverlay()` first. `storeBwBuffer()` does it by itself.
- The battery lies on its side with the percentage inside, white over the filled part; a bolt is before it while it
  charges. It has one place, in the row under the icon strip below the book: in the quick settings, on the files,
  library and audio screens, in their lists and in the player. It opens the clock
  screen, and the strip draws it (`stripRow()`) in a cell of its own. The buttons in the row of the lights are in the other columns of the strip.
- While the radio is on, the quick settings have a line under the sliders: what uses it (an open screen for Wi-Fi, the
  headphones, or the page turner), when it goes off by itself, and an X that ends it (`RadioUse`). Only one of the three
  runs at a time, so there is one line at most, and none when the radio is off. The X closes the screen that uses Wi-Fi;
  the page turner stays off until a book is opened. A menu over a book, map or article leaves the line out when there
  is no room for it above the sheet.
- Texts, switches, arrows and the minus and plus of a slider start 16 design px from the side of the screen,
  and so do the 24 px boxes of the other icons. An icon that is narrower than its box is moved to fit
  (`themeSliderCells()`, `readerBackRect()`). On a landscape screen two light sliders stand side by side.
- The menu over a book, map, article or mail has from top to bottom: the icon strip, the quick settings, the
  page, its tiles, and the title with the progress. A thin dotted line is above the title, as above what plays on the audio screens;
  a page that is read has none. A title that is too long for one line goes on below it. Under the
  title of a book is one row (`Theme::menuStatusBar()`): the percentage, a line of the chapters, and the chapter's number.
  The line is dotted, with a big dot where a chapter starts or ends, and solid for the chapter that is read. It shows
  five chapters; three small dots beyond an outer big one mean that the book goes on there. In a wiki article the progress
  is above the title, with a bar at the very bottom. The text settings sheets, which need the page
  above them, have no strip.
  The tiles of a book are one row of icons without labels, the outer ones under those of the strip (`menuIcon()`):
  settings, bookmark, with a ring while the page has one, screenshot and QR code. Settings opens Reading. Font, Layout
  and Reading fill the screen under the strip (`Sheet::fullScreen`), so that all their rows fit; in landscape they
  scroll. They have the icons of all three beside their title (`Kind::Tab`), with a ring around the open one. An option
  that changes the text opens a sheet of its own with the page above it.
- A tap on the title or progress of a book opens the navigation window (`EpubReaderNavigationActivity`): the title of the
  book, and a row of three icons at the bottom with a ring around the open view. Chapters and clippings stand on a line
  that is solid up to the place in the book, with a large dot there to drag; bookmarks are icons left of the line. The
  percent view has keys and a slider of the whole book that runs down, with a line from each bookmark to its place
  (`themeSliderLink()`), as the clock screen has for its timers. Hold a bookmark or a clipping for what can be done with it.
  A sleeping reader that keeps the page has its title and "Off" in the same place, white on black.
- A note of a book is a sheet without controls over its page (`NoteSheet`), with the dotted line along its edge and the text a little
  smaller than the page's. It is at the foot, or at the top when it would cover its number there. The number is white on
  black meanwhile. A note that is longer than the space beside its number has a dot for each part, a medium one for the part that is
  shown. `NoteText` finds the text; a link without one goes to its place.
- The library has the cover of the selected book at the top and the list under it (`drawBookPanel()`). The selected book
  has a black bar at the left edge of its row. The options beside the cover have the black line under them while on.
- A cover that is missing is a dotted outline with an icon in it, on every screen (`themeBlankCover()`), with no gray area.
- Held words are white on black (`GfxRenderer::invertRect()`), with a large dot at each end to drag. The tools for them are
  a row of the menu's cells, and one that cannot be used on the selection is left out (`ClipSelectionActivity`).
- List rows have no box. Icons alone have no border. Sheets do not dim the page behind them; a line
  along their edge sets them apart.
- A quick frame could draw only black and white, so gray on white paper did not show on the panel.
  `EpdiyDriver.cpp` now draws two grays in it as well, for pressed controls (`Shade::INTERACTION_PRESS`), and a near-black
  (`Shade::STRONG`) for the map's drag marks and the line that a slider fills in. All three take 4 scans, and black 11. The calibration table reaches that gray through black, which
  showed as a black flash, so the quick frame has its own way: one to three pushes from whatever is on the glass straight
  toward the gray. Their number (`kQuickGrayLightPushes`, `kQuickGrayDarkPushes`) is an estimate that only the device can confirm.
  Every quick frame ends with a phase that drives nothing (`kQuickPhases`): a frame that ends on a push leaves the pixels
  charged, and the whole screen turns grayer.
  The keyboard leaves that phase out so that typing is not slower (`setQuickSettles()`). The normal frame that it draws
  about a second after the last key ends with one, and so does the next screen's first frame.
  Each scan darkens white paper a little, and a white push takes that back. Push rarely: every push goes the same way, so
  too many leave a charge that turns the paper gray, builds up from frame to frame and outlasts a full redraw. The driver
  counts scans over all quick, menu and normal frames and adds one push after 32 (`topUpWhite()`); a whole frame has one of
  its own (`kGrayUiLevels`). Grays that stay get no push, so a page with large gray areas still darkens a little.
- Screen shades in the settings chooses between 16 and three: black, one light gray and white (`ThreeShades.h` in the SDK
  patch, on by default; not tried on the device yet). Inks 0 to 2 are white, 3 to 9 the gray and the rest black; only pictures get
  dot patterns (`pictureInk()`). It is a state machine: each shade has a fixed charge, white 0, gray 1 and black 8 pushes toward black, and
  every change pushes by the difference, so the charge of a pixel follows from its shade. The marks of a touch have a
  fourth one, near-black with 3. The gray is always one push from white, also where it replaces black. A page takes 10
  scans instead of 14, a typed letter 8 instead of 10, and the frame after the typing 1. A scan is about 21 ms. A shorter one
  would not help: a pixel keeps its voltage from one scan to the next, and it is that time that moves the ink.
  The white push after 32 scans is the only one that is not counted: it takes back what the scans darken. A whole frame
  takes every pixel to white, black and white and keeps the charges. A sleep picture keeps its 16 shades, and the frame after it
  starts from a cleared screen, as does the first one after a start or a change of the setting.
- The panel keeps its power for a second after a quick frame, as another one follows, and for 0.2 seconds after a normal
  one (`kPageHoldUs` in `EpdiyDriver.cpp`). Power without a frame slowly darkens the page, but the panel takes about 85 ms
  to power up again. A frame that comes from the time and not from a finger (the clock, the stopwatch, the seconds of
  a timer that is up) drops it at once (`GfxRenderer::powerDownSoon()`). The driver reads back that the power is off,
  and tries again if it is not.
- How much a scan darkens what it does not drive depends on the panel's VCOM voltage, which differs per panel. It is
  measured once, at the first start (`measureVcomMv()`), and kept in flash (`epd/vcom_mv` in NVS). The pin has to float
  for some empty frames first, or the reading is just the default, and a wrong one grays every screen. The log says
  `VCOM -… mV`; without "(measured)" or "(stored)" it is the default.
- The map ends above a bar with the zoom slider, in the style of the light sliders (`themeSlider()`). The map is drawn
  once, when the finger lifts; after a tap on the slider the knob moves first, in a quick
  frame of its own. After a drag the filled line of the slider stays until the new map is there.
- A map drag draws a circle where the finger landed. On release a straight arrow goes from it to the finger, with a
  circle around its end too, until the moved map is drawn. On the moved map the circle stays around the end for a
  moment, over the place that was grabbed. All of it is dots, in the darkest shade that a
  quick frame can draw in its fewest scans (`Shade::STRONG`), with white around them against dark parts of the map.
  Nothing follows the finger, but an arrow head goes around the outside of the first circle, on the side of the finger.
  It is the same head as that of the straight arrow.
  The quick frames that turn it cannot put back grays, so the map in the ring that it goes through is black and white
  until the next whole frame. Letting go inside the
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
  long it takes. A swipe, a long press, a second finger or a cancelled action cannot leave the mark behind.
- A frame drawn while the action still runs (its progress, `requestUpdateAndWait()`) puts the mark back on the control if
  the screen still shows it (`redrawn()`). The render task gives a tap up to 300 ms to finish first, so that a short
  action takes one frame.
- When the action opens another screen, the mark stays until that screen is drawn.
- The render lock cannot be taken twice by one task: the device then stops for good. The simulator does not show it.
- Work that goes on after the pass calls `hold()`, and `complete(token)` when it is finished: the Wi-Fi tile until the
  network is connected or cannot be (at most 20 s), and the podcast and audiobook search.
- Before a frame is drawn, the pixels under the mark are put back, for screens that redraw only a part.

## Remaining work

1. **Device test**, with the checklist below. Hardware is the only place where the mark and its speed show.
2. **Design review on the device**: the grids, list spacing, gray contrast, both orientations.
3. **Map buttons**: the + and − of the zoom slider and the name bar act on touch but have no press mark. Painting over the map needs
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
- The right angles show from the touch-down, and a finger that slides off takes them away without an action.
- The dots join them for pending work, and both clear after success, failure, cancellation, and navigation.
- No sequence leaves a stuck mark or permanently blocks rendering, including long press, multi-touch, direct control-to-control movement, and late async completion.
- Targets are large enough, rounded controls look intentional, and both orientations work.
- Map dragging and scrubbing remain continuous, and the dotted drag circles and arrow are easy to see over the map, and leave no ghost after the map moves (also in night mode).
- Real network, library, and download actions clear their feedback only when the work actually finishes.
