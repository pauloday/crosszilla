# Screenshots

`test/ui/screenshot.py` runs the reader's own screens on a computer and saves pictures of them as PNG files. You choose the state it starts in (books, files, settings, battery, time) and the input (taps, swipes, keys). It needs no reader and shows no window.

```bash
python3 test/ui/screenshot.py "open settings"
```

The first run compiles the firmware for the computer, which takes a few minutes. After that a run compiles only what you changed, and most take a few seconds.

## What it needs

- Python 3.13, with no extra packages
- CMake 3.22 or newer and a C++20 compiler. It was tested on Ubuntu 24.04 with GCC 13 and Clang 18, not on macOS. Ninja is used if it is there.
- The submodules: `git submodule update --init --recursive`
- The internet for the first build, which downloads four small libraries

On Ubuntu: `sudo apt install cmake ninja-build g++`.

Everything it builds is in `.cache/ui/`. Delete that folder to start from nothing. Like a firmware build, it applies the project's patch to the [SDK submodule](submodules.md).

## Steps

Each argument is one step. They run in order, and the script waits after each until the screen is at rest. Without a `shot`, it takes one picture at the end.

```bash
python3 test/ui/screenshot.py "open /Alice.epub" "swipe left" "shot page 2" "tap 171 300" "shot menu"
```

| Step | What it does |
| --- | --- |
| `shot` or `shot NAME` | Saves the screen as `NAME.png` |
| `open PLACE` | Goes to `settings`, `files`, `map`, `wiki`, `audio`, `books` or `clock`. As in the reader, `books` goes back to the open book. |
| `open /PATH` | Opens a file of the card, such as `/Alice.epub` |
| `tap X Y` | Taps |
| `hold X Y` or `hold X Y MS` | A long press, 800 ms if you give no time |
| `swipe left`, `right`, `up` or `down` | Swipes across the middle of the screen. `left` goes to the next page. |
| `swipe X1 Y1 X2 Y2` or `swipe X1 Y1 X2 Y2 MS` | Swipes, or drags when it takes more than 700 ms. 250 ms if you give no time. |
| `press X Y`, `move X Y`, `lift` | A finger that stays down, to see what the screen shows meanwhile |
| `key NAME` | Presses `prev`, `next`, `home`, `boot` or `power` |
| `key NAME hold`, `key NAME twice` | A long press, or two quick ones. `key power hold` turns the reader off; `key power` then wakes it. |
| `wait MS` | Lets time pass on the reader, for a timer or something else that goes on without drawing. It takes no real time. |
| `log PATTERN` | Waits up to 30 seconds of the reader's time for a line in the reader's log that matches this regular expression. Lines before the last match do not count. |
| `time 2026-01-15 21:30` | Sets the clock |
| `battery 12` | Sets the battery's charge in percent |
| `charging on`, `charging off` | Plugs USB in or out |
| `reset` | Starts over from the scene's state |

Positions are in design pixels: 342 × 608 upright, 608 × 342 when a book is turned on its side. Pictures have two pixels for each, so halve a position that you read from a picture.

## State

The reader starts with an empty flash memory and a sample card. It has a book (`/Alice.epub`) with an X-Ray, text files, a picture (`/Picture.bmp`), a dictionary, a song, an audiobook, a voice note, a map of an invented town, the directions for a way through it and a wiki of three articles. `--set KEY=VALUE` changes any part of that, and can be given more than once:

```bash
python3 test/ui/screenshot.py --set settings.screenInverted=1 --set settings.fontSize=18 --set battery=5 "open /Alice.epub"
```

A scene is a JSON file with the same keys, and steps:

```json
{
  "time": "2026-01-15 21:30",
  "battery": 12,
  "settings": {"fontSize": 14, "screenInverted": 1},
  "state": {"openEpubPath": "/Alice.epub", "lastContent": 1, "lastRead": 1},
  "files": {
    "/Notes.txt": "A text file",
    "/Dune.epub": {"from": "books/Dune.epub"},
    "/Packing list.txt": null
  },
  "steps": ["shot reading", "tap 171 300", "shot reading menu"]
}
```

```bash
python3 test/ui/screenshot.py --scene test/ui/scenes/reading.json
```

| Key | What it is |
| --- | --- |
| `card` | `"sample"`, or a folder to use as the card. The reader gets a copy, so yours does not change. |
| `files` | Files to put on the card, by path. Text is written as it is, an object or a list as JSON. `{"from": PATH}` copies a file or folder of the computer, and `null` deletes. |
| `settings` | Keys of `/.crosspoint/settings.json`. The others keep their defaults. |
| `state` | Keys of `/.crosspoint/state.json`: the open book, the last screen, the library's list |
| `battery`, `charging` | Percent, 80 by default, and `true` or `false` |
| `time` | The clock, `2026-01-15 10:08` by default |
| `web` | Pages by address, with contents as in `files`. The reader finds no others. |
| `flash` | A folder with the reader's flash memory, from `--keep` |
| `steps` | The steps. Those on the command line come after them. |

Paths in a scene start from the scene's folder.

The names of the settings are in `src/SettingsList.cpp`, and those of the state in `src/CrossPointState.cpp`. [SD-card data](data.md) lists the card's folders.

### State that is hard to write by hand

Bring the reader there once with steps, and save what it wrote with `--keep`. Then start from that:

```bash
python3 test/ui/screenshot.py --keep /tmp/marked "open /Alice.epub" "swipe left" "tap 171 300"
python3 test/ui/screenshot.py --card /tmp/marked/card --set flash=/tmp/marked/flash "open /Alice.epub"
```

This is also how to find the name of a setting: change it with taps, and look in `card/.crosspoint/settings.json`.

## Every screen

`test/ui/scenes/everything.json` is one sequence that opens every screen and uses each kind of control once: rows, switches, sliders, sheets, page dots, the keyboard and number pad, the map, the player, the keys and so on. With `--each` the script exports the screen after every step, so all of them share one start:

```bash
python3 test/ui/screenshot.py --scene test/ui/scenes/everything.json --each --hashes screens.tsv
```

That takes about 6 seconds, and the same firmware always gives the same list. [The test](#test) uses this.

Without `--hashes` it saves the pictures, about 220 and 3 MB. `0042 tap 28 535.png` is the screen after step 42. A step that gives a picture that is already there saves none, but it is in the list.

The sequence has positions, so when a change moves a control, its tap can miss, and the steps after it show other screens. `reset` limits that to one part of the reader. Look at the pictures after changing it.

It cannot show these:

- the splash screen, which is gone when the reader has started
- the reports after a crash and for a missing card
- the Bluetooth earphones, which the firmware leaves out of a build for a computer
- the choice between footnotes and the sync of the open book, which no button or menu opens now

## Test

`test/ui/test_screens.py` runs that sequence and compares every screen with a snapshot, `test/ui/scenes/everything.tsv`. The snapshot is a list of hashes.

```bash
python3 test/ui/test_screens.py
```

It names each screen that is not as in the snapshot, and saves the picture of how it looks now in `.cache/ui/changed/`:

```text
changed	0247 tap 171 570	.cache/ui/changed/0247 tap 171 570.png
304 pictures compared, 1 differences, in 5 s
```

A screen that looks the same as an earlier one in the list names that one's picture. If the pictures are what your change should do, make them the snapshot, and commit it with the change:

```bash
python3 test/ui/test_screens.py --update
```

The names have the number of the step, so after you add or remove a step, all steps behind it are reported. Update the snapshot before you change the sequence and again after it.

It exits with 0 when all screens are the same, 2 when some differ, and 1 when the firmware does not build or a step fails. `--no-build` uses the program as it was built last.

To compare any other steps, use `--hashes` once and `--compare` later:

```bash
python3 test/ui/screenshot.py --hashes before.tsv "open map" "shot map" "tap 171 300" "shot tapped"
python3 test/ui/screenshot.py --compare before.tsv "open map" "shot map" "tap 171 300" "shot tapped"
```

The list has only hashes, so there is no picture of how a screen was. To see it, take the pictures with the older firmware.

## Options

| Option | What it does |
| --- | --- |
| `--scene FILE` | Uses a scene |
| `--card FOLDER` | Uses a copy of this folder as the card. This can be a copy of a real card, or [the output of `setup/install.py`](library.md), for real maps and wikis. |
| `--set KEY=VALUE` | Changes a key of the scene |
| `--out FOLDER` | Where the pictures go, `.cache/ui/shots/` by default. Pictures of the same name are replaced. |
| `--each` | Saves the screen after every step too, if it is a new picture |
| `--hashes FILE` | Writes a list instead of pictures: the hash of each, and its name |
| `--compare FILE` | Compares with an older list of hashes, and saves only the pictures that differ from it. Exits with 2 if there are any. With `--hashes` it writes the new list too. |
| `--keep FOLDER` | Saves the card and the flash memory as the steps left them |
| `--no-build` | Uses the program as it was built last |
| `--verbose` | Shows the reader's log |

When a step fails or the reader crashes, the script says at which step, prints the end of the log and exits with an error.

## What is not like the device

- Time passes only while the reader waits, and then at once, so that the same steps give the same pictures however fast the computer is. Timers and playing audio follow it. The time of day stands still unless a `time` step sets it.
- There are always two Wi-Fi networks, Home and Library guest, and nothing on them but the pages of `web`. Bluetooth finds one page remote.
- There is no sound, vibration or front light.
- The panel shows each picture at once and perfectly: no refresh, ghosting or waveform. Speed and memory are the computer's.

So it shows what a screen looks like and where input leads. How it feels still needs a test on the device.

## How it works

`test/ui/build_sim.py` copies `src/`, `lib/`, `scripts/` and `data/` to `.cache/ui/tree/`, generates the headers there, and compiles that with `test/ui/sim/`. That folder has a stand-in for each part of the hardware and of ESP-IDF, and `Sim.cpp`, which runs the firmware's `setup()` and `loop()` and takes commands from the script between two passes.

When the firmware uses something new of the hardware or of ESP-IDF, this build fails until `test/ui/sim/hal/` has a stand-in for it.

`test/ui/sample_card.py` makes the sample card. Its map, directions and wiki are in `test/ui/sample/card/`. The map is made from `test/ui/sample/town.osm`, with `python3 setup/build_map_tiles.py test/ui/sample/town.osm OUT --name "Wonder town"`.
