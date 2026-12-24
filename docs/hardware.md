# Metalio E-Ink 4 Plus

The sole `metalio_eink4_plus` environment targets the ESP32-S31 core board with 16 MB flash, 16 MB octal PSRAM, and the Metalio E-Ink 4 Plus peripherals.

| Peripheral | Firmware support |
| --- | --- |
| 1216 × 684 E0470A14-AF panel | EPDiy full, fast, and grayscale refresh paths |
| TPS65185 panel power | EPDiy board glue and Metalio board support |
| FT6336U touch | Tap, swipe, hold, pinch, rotation, and bezel keys |
| microSD | Four-bit SDMMC through SdFat |
| Frontlight | Independent warm and cool channels |
| BQ27220 battery gauge | Percentage, voltage, and charge direction |
| PCF8563 RTC | Clock and scheduled warmth |
| SC7A20H IMU | Acceleration and tilt-aware input |
| TCA9555 expander | Keys, power, reset, amplifier, and haptic motor |
| USB-C | Serial, uploading, USB audio, and mass storage |
| Wireless | Wi-Fi, Bluetooth page turners, and classic Bluetooth audio |

The panel has no onboard display controller. EPDiy clocks framebuffer data from the ESP32-S31 LCD peripheral, so display refresh time is dominated by panel waveforms rather than application drawing alone.

The build selects the pioarduino ESP32 platform release pinned in `platformio.ini`. Keep the platform, bootloader, and Arduino libraries on that matched release; mixing another ESP-IDF version can break panel timing or sleep behavior.

Other Metalio revisions and other e-ink devices are not configured or supported by this standalone project.
