"""CrossFade classic Bluetooth audio switch (custom_crossfade_audio_classic in the env; ESP32-S31 only).

1: the Bluetooth output is classic Bluetooth audio, A2DP to ordinary headphones and speakers (src/btaudio):
   * defines CROSSFADE_AUDIO_LE=1 (the engine has its Bluetooth route) and CROSSFADE_AUDIO_CLASSIC=1 (this is its link)
   * links lib/ClassicBt/esp32s31/cf_libbredr_app.a, ESP-IDF's Bluedroid host and BR/EDR controller with every symbol
     but cf_bt_* made local (scripts/classic_bt/build.sh), beside the Arduino libraries' NimBLE and LE controller
   * wraps Wi-Fi's start and stop: Bluetooth audio is shut down first and may come back afterwards
0 or absent: adds nothing.

The archive carries controller code for one ESP-IDF commit and shares the PHY, coexistence and OS libraries of the
Arduino libraries, so the build stops when those are of another ESP-IDF than the archive was made from.
"""

import re
from pathlib import Path

Import("env")  # noqa: F821

ARCHIVE = Path(env.subst("$PROJECT_DIR")) / "lib/ClassicBt/esp32s31/cf_libbredr_app.a"  # noqa: F821
IDF_FILE = ARCHIVE.with_name("esp-idf.txt")

if str(env.GetProjectOption("custom_crossfade_audio_classic", "0")).strip() == "1":  # noqa: F821
    if env.BoardConfig().get("build.mcu") != "esp32s31":  # noqa: F821
        raise SystemExit("crossfade_audio_classic.py: lib/ClassicBt is built for the ESP32-S31 only")
    libs = env.PioPlatform().get_package_dir("framework-arduinoespressif32-libs")  # noqa: F821
    want = IDF_FILE.read_text().split()[0]
    versions = Path(libs or ".") / "versions.txt"
    text = versions.read_text() if versions.is_file() else ""
    found = re.search(r"esp-idf:.*?([0-9a-f]{10,40})", text)
    if not found or not want.startswith(found.group(1)):
        raise SystemExit(
            f"crossfade_audio_classic.py: the Arduino libraries are of ESP-IDF {found.group(1) if found else 'unknown'}, "
            f"lib/ClassicBt of {want}: rebuild it (scripts/classic_bt/README.md)"
        )
    env.Append(  # noqa: F821
        CPPDEFINES=[("CROSSFADE_AUDIO_LE", 1), ("CROSSFADE_AUDIO_CLASSIC", 1)],
        LIBS=[env.File(str(ARCHIVE))],  # noqa: F821
        LINKFLAGS=[
            "-Wl,--wrap=esp_wifi_init",
            "-Wl,--wrap=esp_wifi_start",
            "-Wl,--wrap=esp_wifi_stop",
            "-Wl,--wrap=esp_wifi_deinit",
        ],
    )
    print("crossfade_audio_classic.py: classic Bluetooth audio is in this build")
