# Firmware licenses

The root `LICENSE` contains the MIT terms for original project code. Third-party code and assets keep their own licenses. The combined firmware executable uses GPLv3 because it includes wolfSSL.

## Notice index

| Material | Notices |
| --- | --- |
| GPL, LGPL, and Apache license texts | `GPL-3.0.txt`, `LGPL-2.1.txt`, `LGPL-3.0.txt`, `Apache-2.0.txt` |
| Copied utilities, browser code, Unicode data, and Phosphor icons | `borrowed-code.txt` |
| Built-in and SD-card fonts | `fonts.txt` |
| Hyphenation data | `hyphenation.txt` |
| ESP-IDF, C/C++ runtime, and framework components | `platform.txt` |
| FreeInk SDK | `freeink-sdk/LICENSE` and `freeink-sdk/NOTICE` |
| EPDiy | `freeink-sdk/libs/display/epdiy/LICENSE` and `FREEINK.md` |
| Lucide icons | `freeink-sdk/libs/assets/Icons/lucide/LICENSE` |
| Other libraries | License files beside their sources under `lib/` and `freeink-sdk/` |

Downloaded PlatformIO packages retain their upstream notices in `.pio/libdeps` after a build. `platformio.ini` pins their versions, and `scripts/` contains the project's changes to those dependencies.

Keep the applicable notices with distributed source and firmware. Font licenses apply to converted fonts and subsets as well as source fonts, including any Reserved Font Name conditions. Map data is © OpenStreetMap contributors, ODbL.
