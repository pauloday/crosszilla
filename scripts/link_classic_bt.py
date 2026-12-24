"""Links classic Bluetooth audio (src/btaudio): A2DP to ordinary headphones and speakers.

   * links lib/ClassicBt/esp32s31/cf_libbredr_app.a, ESP-IDF's Bluedroid host and BR/EDR controller with every symbol
     but cf_bt_* made local, beside the Arduino libraries' NimBLE and LE controller
   * wraps Wi-Fi's start and stop: Bluetooth audio is shut down first and may come back afterwards

The archive carries controller code for one ESP-IDF commit and shares the PHY, coexistence and OS libraries of the
Arduino libraries, so the build stops when those are of another ESP-IDF than the archive was made from.
"""

import re
from pathlib import Path

Import("env")  # noqa: F821

ARCHIVE = Path(env.subst("$PROJECT_DIR")) / "lib/ClassicBt/esp32s31/cf_libbredr_app.a"  # noqa: F821
IDF_FILE = ARCHIVE.with_name("esp-idf.txt")

libs = env.PioPlatform().get_package_dir("framework-arduinoespressif32-libs")  # noqa: F821
want = IDF_FILE.read_text().split()[0]
versions = Path(libs or ".") / "versions.txt"
text = versions.read_text() if versions.is_file() else ""
found = re.search(r"esp-idf:.*?([0-9a-f]{10,40})", text)
if not found or not want.startswith(found.group(1)):
    raise SystemExit(
        f"link_classic_bt.py: the Arduino libraries are of ESP-IDF {found.group(1) if found else 'unknown'}, "
        f"lib/ClassicBt of {want}: the archive must be rebuilt"
    )
env.Append(  # noqa: F821
    LIBS=[env.File(str(ARCHIVE))],  # noqa: F821
    LINKFLAGS=[
        "-Wl,--wrap=esp_wifi_init",
        "-Wl,--wrap=esp_wifi_start",
        "-Wl,--wrap=esp_wifi_stop",
        "-Wl,--wrap=esp_wifi_deinit",
    ],
)
