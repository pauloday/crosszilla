# Attribution

This firmware combines code and design work from several earlier projects. Their names and notices are retained for attribution; their repository structures and release processes are not part of this standalone project.

- [CrossPoint Reader](https://github.com/crosspoint-reader/crosspoint-reader): application framework, reader, networking, settings, and device support.
- [FreeInk SDK](https://github.com/Free-Ink/freeink-sdk): display, input, storage, font, network, and hardware libraries. See `freeink-sdk/LICENSE` and `freeink-sdk/NOTICE`. Changes for this reader by [maxvoltar](https://github.com/maxvoltar/freeink-sdk), under the same license, are in `patches/freeink-sdk.patch`.
- Crossfade: audio engines and playback components.
- [ExplorInk](https://github.com/rfordinal/explorink): offline map rendering and data formats.
- [PocketWiki](https://github.com/mohitagw15856/PocketWiki): offline article archives and wiki reading components.
- [EPDiy](https://github.com/Free-Ink/epdiy): e-ink panel driving and waveforms. EPDiy retains its separate LGPL terms; see `freeink-sdk/libs/display/epdiy/LICENSE` and `FREEINK.md`.
- [CrossPoint Simulator](https://github.com/maxvoltar/crosspoint-simulator): much of the stand-in hardware for [screenshots](docs/screenshots.md), changed for this reader. MIT, see `test/ui/sim/hal/LICENSE`. It is not in the firmware.
- [Lucide](https://github.com/lucide-icons/lucide): icon designs. See `freeink-sdk/libs/assets/Icons/lucide/LICENSE`.
- The Metalio and CrossPoint communities: ESP32-S31 and Metalio E-Ink 4 Plus board support, including work informed by [CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus).

Additional copied code, font, hyphenation, icon, and platform notices are collected under `licenses/` and beside the relevant third-party sources. OpenStreetMap map data is © OpenStreetMap contributors, ODbL.

The root [LICENSE](LICENSE) applies to original project code except where a file states otherwise. Third-party code, fonts, icons, and data retain their own licenses. The combined firmware executable uses GPLv3 because it includes wolfSSL.
