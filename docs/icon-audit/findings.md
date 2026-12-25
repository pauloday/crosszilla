# Icon audit

One-sheet overview of every icon the firmware ships, with redundancy, size and
alignment findings. `icon-audit-sheet.png` shows all icons decoded from the
generated headers (what actually ships, not just the sources), colour-coded by
finding. `icon-metrics.csv` has the raw per-icon measurements.

## Method

- Decoded every 1-bit mask from `uiIcons.h`, `statusBarIcons.h`,
  `controlCenterIcons.h`, `emptyStateIcons.h`, `poi_icons.h`, `listIcons.h`,
  `keyboardIcons*.h` and matched each against its source SVG (pixel IoU).
- Measured ink bounding boxes (size and centring) per icon, in design px.
- Checked every symbol for references in `src/` and `lib/`.
- Ran `scripts/make_screen_art.py` as a baseline (rsvg-convert 2.60 + a
  threshold shim for the ImageMagick step):
  - `statusBarIcons.h`, `emptyStateIcons.h`, `poi_icons.h` regenerate
    **byte-identical**; `buttonDeviceArt.h` content-identical.
  - 19 icons regenerate with 9-53 differing edge pixels (<=0.6% of the mask):
    antialiasing drift from the older librsvg that produced the committed
    masks. In every case the regenerated mask matches the current SVG
    *better* (IoU up to 1.0000), so no source is stale.
  - `sleep.svg` (added in c41b9eb) reproduces `icon_k_sleep` and the
    `IconSleep` screen art **byte-identically** - the shipped artwork and the
    new source are the same drawing.
  - Title-block masks (ScreenArt.h) could not be verified byte-exactly with
    the shim (ImageMagick `-trim` semantics); icon masks were.

## Duplicates: identical artwork under two symbols, both in use

| Symbols | Sources | Used by |
| --- | --- | --- |
| `icon_k_book` = `icon_k_bookOpen` | `book.svg` and `book-open.svg` are pixel-identical files | list rows (default), SettingsLibrary, NavStrip |
| `icon_k_forward` = `icon_k_here` | `forward.svg` and `here.svg` are pixel-identical files | ReaderMenu "next", list-row Here/Next |
| `icon_k_folder` = `icon_k_folderOpen` | `folder-closed.svg` and `folder-open.svg` are pixel-identical files | list rows, NavStrip - open and closed folders look the same |
| `icon_k_wifi` ~= `icon_k_wifiSignal100` | `wifi-100.svg` ~= `wifi-signal-100.svg` (6 px apart) | status/list wifi indicators |

Same shape in a different grey tone layer is a deliberate pattern, not a
defect: `fileBook/fileFolder/fileFont/fileImage/advanced/childTertiary`, the
empty-state icons, and cc landscape/portrait (bit-identical to the ui ones).

Near-duplicate sources that feed no symbol of their own: `wifi-33.svg` (~
`wifi-signal-33.svg`), `wifi-off.svg` (~ `empty-wifi-failed.svg`),
`settings-library.svg` (~ `library.svg`), `settings-wifi.svg` (~ `wifi-100.svg`).

## Size outliers (24 design px set; ink bbox as % of the 24 px canvas)

The set's norm is a larger dimension of 75-83%. Clear outliers:

| Icon | Ink bbox | Peer norm | Note |
| --- | --- | --- | --- |
| `recordings` | 97.9% x 70.8% | ~83% | widest icon in the set |
| `sun` (cc) | 95.8% x 95.8% | `moon` 83.3% | the two sit side by side in the control centre |
| `wifi-100`, `wifi-signal-100/66/33`, `empty-wifi`, `empty-wifi-failed` | ~94-95% wide | 84-90% for wide glyphs | whole wifi family runs large |
| `inverted` (cc) | 91.7% | circles: 83.3% | |
| `chip` | 91.7% | 83.3% | |
| `page-turner` (cc) | 54.2% x 93.8% | ~83% | |

Not size defects but visually lighter than their peers (same height, narrower
glyph - a style difference, listed for awareness): `back`/`forward`/`here`
35.4% wide vs `chevronRight` 47.9% vs arrows 72.9%; `play`/`pause` 50% wide vs
`next`/`previous` 66.7%; bare `x` 66.7% vs circled `clear` 83.3%.

## Off-centre artwork (ink bbox centre vs canvas centre, design px)

| Icon | Offset | | Icon | Offset |
| --- | --- | --- | --- | --- |
| `child`, `child-tertiary` | (+0.75, **-2.25**) | | `podcast` | (0, +0.75) |
| `bolt` | (-1, 0) | | `sleep` | (-0.5, 0) |
| `music` | (-0.75, 0) | | `backspace` | (-0.5, 0) |
| `lock`, `trash` | (0, -0.5) | | `empty-music` | (-3.1% of canvas) |
| | | | `empty-lock` | (-2.1% of canvas) |

`child` at 9.4% off centre vertically is the clearest defect; the sub-pixel
offsets may be intentional optical alignment.

## Unreferenced assets

11 of 146 SVGs are mapped to no symbol in `make_screen_art.py`:
`bluetooth`, `bluetooth-off`, `chevron-left`, `empty-plugins`, `folder`,
`restart`, `settings-library`, `settings-wifi`, `transfer`, `wifi-33`,
`wifi-off`. (`error.svg` is used - it feeds the crash screen art; `folder.svg`
is unmapped while `icon_k_folder` intentionally uses `folder-closed.svg`.)

Symbols with no references in app code: `icon_cc_moon` (only `icon_cc_sun` is
drawn in the control centre). The Lucide `listIcons.h` / `keyboardIcons*.h`
symbols have no references in `src/`/`lib/` either, but their consumers may
live in the freeink-sdk submodule (not initialised in this audit environment),
so that is unverified. POI icons are used via `kPoiIconByCategory` in
`MapPointMarks.cpp`.

## Stylistic notes

- Four icon languages coexist: filled Figma exports, hand-drawn stroke icons
  (`cloud`, `checked`, `dictionary`, `audiobook`, `icicle`, `page-turner`),
  Lucide strokes (list set), and reverse-polarity POI badges. Each is
  consistent within its own context.
- `time.svg` and `image.svg` use an 18x18 viewBox inside a 24x24 canvas -
  the only icons not on the 24-unit grid (they render correctly through the
  generator, which maps viewBox to canvas).
- The SettingsWifi row draws `icon_k_plug`, not a wifi icon, although
  `settings-wifi.svg` exists (unreferenced).
- `chevron-left.svg` has no shipped counterpart; only `chevronRight` ships.
- 38 SVGs carry Figma backdrop rects (`#F5F5F5`/`#DCDAD5`) that the generator
  strips; harmless but noisy in the sources.

## Recommendations (need a design decision before applying)

1. Rescale the size outliers above to their peer norm (e.g. `sun` to 83.3%
   to match `moon`; the wifi family to ~85% wide; `recordings`, `inverted`,
   `chip`, `page-turner` to 83.3% larger dimension), keeping aspect ratio and
   centring. Exact scale factors can be produced on request.
2. Re-centre `child`/`child-tertiary` (the 9.4% vertical offset); review the
   sub-pixel offsets before touching those.
3. Consolidate the identical source pairs (one file per artwork, both symbols
   mapped to it) or differentiate the artwork if open/closed and book/book-open
   are meant to look different.
4. Delete or map the 11 unreferenced SVGs; decide whether `icon_cc_moon` and
   the unreferenced Lucide symbols should stay in flash.

None of these change code; all are artwork/source decisions for review.

---

## Update: changes applied per designer review

`icon-audit-sheet.png` shows the state at audit time, before these fixes.

- **Centring applied** to `child`, `child-tertiary`, `bolt`, `music`,
  `podcast`, `sleep`, `backspace`, `lock`, `trash`, `empty-music`,
  `empty-lock`: artwork translated so the ink bbox centre sits exactly on the
  canvas centre (verified in the regenerated masks). Sizes unchanged. Note:
  `sleep.svg` also feeds the sleep screen art (`IconSleep` in ScreenArt.h),
  which shifts with it. Smaller offsets (<2% of canvas: `search`,
  `volumeHigh`, `shuffle`, `hotspot`, `usb`, `empty-usb`, `empty-book`,
  `empty-cloud`) were left as-is.
- **Sizes kept as they were** - no rescaling applied.
- **Duplicates consolidated**: `folder-open.svg` deleted (identical to
  `folder-closed.svg`, which now feeds both `icon_k_folder` and
  `icon_k_folderOpen`); `book-open.svg` deleted (identical to `book.svg`,
  which feeds both book symbols); `wifi-signal-100.svg` deleted
  (`wifi-100.svg` feeds both wifi symbols; mask differs by 2 px). All
  consolidated masks are byte-identical to before except wifiSignal100 (2 px).
  `forward.svg`/`here.svg` left untouched pending a decision - `here.svg`
  is the list-row drill-in/"you are here" arrow (OPDS navigation rows,
  file-browser directories, hidden-network placeholder, wiki current-row
  marker); `forward.svg` is the reader menu next button.
- **Deleted the 11 unreferenced SVGs** plus `moon.svg`.
- **`icon_cc_moon` removed** from `CONTROL_ICONS` (no code references); its
  masks are gone from `controlCenterIcons.h`.
- Headers regenerated with `scripts/make_screen_art.py`. The regeneration
  also picks up the librsvg edge drift listed in Method (19 icons, <=0.6%
  of pixels, regenerated masks match sources better). Title-block arrays in
  ScreenArt.h were restored byte-for-byte from the previous commit (the audit
  toolchain could not verify ImageMagick's `-trim` semantics); all icon
  arrays are generator output.
- Not run: firmware build and on-device test (repo rule: a human tests on
  device). Changes are bit-array data and generator tables only; no C++
  code changed, and the removed `icon_cc_moon` arrays have zero references.

### Update 2: Shhh artwork sleep screen removed (designer picked option 2)

- Removed `SleepActivity::renderDefaultSleepScreen()` (the "Shhh" screen:
  IconSleep + TitleShhh + "Sleeping" text) and its declaration. All four call
  sites now fall back to `renderBlankSleepScreen()`: the mode dispatch
  `default:` case, the no-picture fallback in `renderCustomSleepScreen()`,
  the no-overlay fallback in `renderTransparentCustomSleepScreen()`, and the
  no-cover fallback pointer in `renderCoverSleepScreen()` (previously reached
  when COVER mode had no book open, or CUSTOM mode had no picture on the SD).
- Removed `("IconSleep", "sleep")` and `("TitleShhh", "sleep")` from
  `make_screen_art.py`; deleted `assets/ui/titles/sleep.png` and the
  unreferenced `assets/ui/titles/going-to-sleep.png`. `assets/ui/icons/sleep.svg`
  is kept - it still feeds `icon_k_sleep`, the audio sleep-timer menu icon.
- `ScreenArt.h` regenerated: IconSleep/TitleShhh arrays and dims gone;
  IconBoot/IconError byte-identical; TitleBoot/TitleCrash restored from the
  previous commit (shim cannot verify ImageMagick `-trim`).
- `DARK`/`LIGHT` enum values kept for persistence compatibility: values from
  the web settings page still sanitize to COVER in `keepOfferedSleepScreen()`
  (comment updated - no book open now shows a blank screen, not the dark one).
  `STR_SLEEPING` is now unused; the string table lives in the freeink-sdk
  submodule and was not touched.
- Not run: firmware build and on-device test (human tests on device).
