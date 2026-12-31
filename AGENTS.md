# Crossguide agent guide

Crossguide is firmware for the Metalio E-Ink 4 Plus (ESP32-S31), started as a fork of CrossPoint Reader. The
repository holds only what the firmware build needs, for this one device, in `setup/` the scripts that make files for
the card, and in `test/ui/` the script that takes pictures of the screens on a computer. Keep it that way.

Read [.agents/rules/crossguide.md](.agents/rules/crossguide.md) before any work. It
covers the design philosophy, hardware limits, the code map and how to verify. In short:

- If a screen, setting or control does not help someone access content (read, map, etc), it should not
  be there.
- Build exactly what is asked. No extra features or settings.
  Ask the designer when the design is unclear.
- Sheets and lists turn pages, nothing scrolls; only the text of a page moves, when a vertical drag ends. Touch targets at least 40
  design px. Sentence case everywhere. TrueType fonts only. Flat grays, no
  dither.
- Work targets the `main` branch. Pushing and opening pull requests is fine; merging to `main` needs the owner's
  approval.
- A build is not a finished change: a human tests it on the device.
- Look at each screen you change with `test/ui/screenshot.py`, and run `test/ui/test_screens.py` to see which others changed;
  see [docs/screenshots.md](docs/screenshots.md).

Build with `pio run -e metalio_eink4_plus`; see [README.md](README.md). The app image must stay under 6,553,600 bytes.
If the build fails with SSL certificate errors in the sandbox, see
[docs/build-sandbox-ssl.md](docs/build-sandbox-ssl.md).

When creating a PR check the total repo size. If it's significantly over 20 mb, condense the git history.
Do this by squashing old commits. Try to keep related commits together but prioritize overall repo size.

`freeink-sdk/` is a submodule, and this project's changes to it are a patch: see
[docs/submodules.md](docs/submodules.md) before editing it.
