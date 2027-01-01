# E-Ink Reader

Firmware for the Metalio E-Ink 4 Plus. It combines an EPUB and text reader, audio playback and voice notes, offline maps, and a PocketWiki reader in a touch interface designed for an e-ink display.

## Target

- Metalio E-Ink 4 Plus, ESP32-S31, 16 MB flash and 16 MB octal PSRAM
- 1216 × 684 e-ink panel with touch and frontlight
- microSD card required for books, media, maps, and persistent state

This project configures only this device. It has no desktop, Android, or other board target. For development, [`test/ui/screenshot.py`](docs/screenshots.md) runs its screens on a computer and saves pictures of them.

## Current development status

The firmware builds, but the press and map drag feedback still need a test on the device. [UI feedback](docs/ui-feedback.md) lists what is done, what is left and what to check.

## Features

- EPUB and text reading with bookmarks, chapters, dictionaries, configurable fonts, and reading-position restore
- Music, audiobook, and podcast playback through the speaker, USB audio, or Bluetooth
- Voice recordings and optional on-device dictation
- Offline OpenStreetMap tiles, places, regions, and personal markers
- [Directions](docs/directions.md) from a text file, turn by turn on the map or as a list to check off
- A local internet: mail, text messages from the card, saved websites and offline PocketWiki archives, one search over all of them, books, the map and the dictionary, and a calculator
- Wi-Fi book transfer, OPDS catalogs, Calibre and KOReader integration
- USB mass storage, configurable controls, frontlight, sleep screens, and vibration

See [Usage](docs/usage.md) and [SD-card data](docs/data.md) for the current interface and file layouts.

## Build

Requirements:

- Python 3.13
- PlatformIO Core 6.2.0 or newer
- Git, for the submodules, PlatformIO and the dependency patch scripts

```bash
git submodule update --init --recursive
python3.13 -m venv .venv
. .venv/bin/activate
python -m pip install -r requirements.txt
pio run -e metalio_eink4_plus
```

The application image is written to `.pio/build/metalio_eink4_plus/firmware.bin`. The build generates the translation, map-style, and mode-mask headers and applies the included patches to the SDK submodule and downloaded dependencies. Build products stay under this directory's `.pio/` and `.cache/`.

Compiled files are also kept in `.cache/build/`, about 500 MB, so a build that starts over, such as after adding a source file or editing `platformio.ini`, compiles only what changed. Delete that directory to compile everything again.

To flash a connected and awakened device:

```bash
pio run -e metalio_eink4_plus -t upload
```

To open the serial monitor:

```bash
pio device monitor -b 115200
```

## Screenshots

To see a screen without the device, in a state and after input that you choose:

```bash
python3 test/ui/screenshot.py "open settings" "tap 232 588" "shot network"
```

`python3 test/ui/test_screens.py` opens every screen and checks that each still looks as in the last snapshot. See [Screenshots](docs/screenshots.md).

## Project settings

The `[project]` section in `platformio.ini` is the local source of identity and update settings:

| Setting | Purpose |
| --- | --- |
| `name` | Unspaced project identity used on the About screen and in USB descriptors |
| `version` | Firmware version, defined locally without Git metadata |
| `repository` | Optional project identifier shown on the About screen |
| `firmware_url` | Address of the image that the firmware part of Check for updates installs; empty turns that part off |

Every commit to `main` is [built on GitHub](.github/workflows/firmware.yml), and Check for updates on the reader installs that build. See [Firmware builds](docs/library.md#firmware-builds).

## Library and SD card

`setup/install.py` builds the firmware, prepares the card's files with maps and wiki archives, and pushes them to your own git repository, copies them to a card or zips them. The reader updates its card from that repository. See [Library](docs/library.md).

## Source layout

- `src/`: application and device firmware
- `lib/`: application libraries
- `freeink-sdk/`: submodule with the FreeInk SDK, which holds EPDiy and Lucide as submodules
- `assets/`, `data/`: icons, screen art, and map style inputs
- `scripts/`: generators and reproducible dependency patches
- `setup/`: scripts that make files for the card, run on a computer
- `test/ui/`: the screenshot script, the test of all screens and the stand-in hardware it uses
- `patches/`: SDK source patches applied during the build
- `docs/`: usage, data formats, hardware, and submodules

[Submodules](docs/submodules.md) has the pinned revisions and how to change the SDK. Third-party credits and licenses are in [ATTRIBUTION.md](ATTRIBUTION.md) and [licenses/](licenses/README.md).
