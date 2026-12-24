#pragma once

// Kaft reader menu pieces, from the Figma reader menu frames (342x608 design
// px). They draw with GfxRenderer and take logical rects; ReaderToolbarUi lays
// them out and registers the touch targets. Grays are Kaft's gray tokens
// (KaftShade in src/components/KaftShade.h).

#include "components/MaskIcon.h"
#include "components/themes/BaseTheme.h"

class GfxRenderer;

// Design px to logical px (designToLogical).
int kaftReaderPx(const GfxRenderer& r, int px);

// Paper band for the header and sheets (surface/default).
void kaftReaderPaper(const GfxRenderer& r, const Rect& rc);

// Tile: 24 px icon, label (Medium 14).
// `enabled` false draws the icon and label in the tertiary gray (a tile that does nothing now).
void kaftReaderTile(const GfxRenderer& r, const Rect& rc, const MaskArt* icon, const char* label, bool enabled = true);
// The same content in a cell of a grid (kaftCell). `on` is a switch that is on: a light gray.
void kaftMenuCell(const GfxRenderer& r, const Rect& rc, const MaskArt* icon, const char* label, bool on = false);

// Sub-sheet header: back chevron button on the left, title (SemiBold 18), divider.
// rc is the whole header block (kaftReaderSubHeaderHeight tall). `value` is an
// optional secondary text on the right (Go to %: "17%").
int kaftReaderSubHeaderHeight(const GfxRenderer& r);
Rect kaftReaderBackRect(const GfxRenderer& r, const Rect& header);
void kaftReaderSubHeader(const GfxRenderer& r, const Rect& rc, const char* title, const char* value = nullptr);

// Slider row for Go to %: [-] [track] [+], 32 px padding, 40 px controls, divider below if asked.
// The track fills from the left (permille 0..1000) with a dark fill; static min and max
// labels sit in it. [-] [track] [+] are clipped to an 8 px outer radius, 2 px between parts.
int kaftReaderSliderHeight(const GfxRenderer& r);
void kaftReaderSliderRects(const GfxRenderer& r, const Rect& rc, Rect& minus, Rect& track, Rect& plus);
void kaftReaderSlider(const GfxRenderer& r, const Rect& rc, const char* minLabel, const char* maxLabel, int permille,
                      bool divider);

// Number entry for Go to % (Figma 244:15953, 460:76993): a 112 px block holding a 48 px field (32 px
// round it, 2 px ink border, 8 px radius). The digits are Allo Medium 20 and a 2 px caret follows them;
// with digits typed a clear button (40 px, the "clear" icon) sits at the field's right end.
int kaftReaderNumberFieldHeight(const GfxRenderer& r);
Rect kaftReaderNumberClearRect(const GfxRenderer& r, const Rect& block);
void kaftReaderNumberField(const GfxRenderer& r, const Rect& block, const char* digits, bool clearable);

// Numeric keypad: 188 px panel, 3 x 4 keys of 40 px, 4 px apart, 8 px padding. Keys in grid order:
// 1-9, delete, 0, Confirm (index 9, 10, 11). Delete is only drawn with `deleteShown`.
int kaftReaderKeypadHeight(const GfxRenderer& r);
Rect kaftReaderKeypadKeyRect(const GfxRenderer& r, const Rect& panel, int key);
// `pressed` (grid order, -1 none) is drawn inverted, like a tapped keyboard key.
void kaftReaderKeypad(const GfxRenderer& r, const Rect& panel, bool deleteShown, const char* confirmLabel, int pressed);

// Row: label left (SemiBold 15), value right (secondary). Divider below unless last.
int kaftReaderRowHeight(const GfxRenderer& r);
// `child`: a property of the row above: a 24 px arrow icon first, the label at x = 52.
void kaftReaderRow(const GfxRenderer& r, const Rect& rc, const char* label, const char* value, bool divider,
                   bool child = false);

// Row with a description: label (and value or toggle) on the first line, the
// description (Regular 15) wrapped to up to three lines under it.
// `leading`: the text column starts at x = 52 (child and radio rows).
int kaftReaderDetailRowHeight(const GfxRenderer& r, const char* detail, int rowWidth, bool toggle, bool leading = false);
void kaftReaderDetailRow(const GfxRenderer& r, const Rect& rc, const char* label, const char* value,
                         const char* detail, bool toggle, bool on, bool divider, bool child = false);

// 40x24 toggle pill at the right edge of `rc`, vertically centred.
void kaftReaderToggle(const GfxRenderer& r, const Rect& rc, bool on);
// Rect of the toggle inside a row rect.
Rect kaftReaderToggleRect(const GfxRenderer& r, const Rect& row);

// Radio row for picker sheets: radio icon left, label, optional secondary value
// and trailing secondary icon at the right. Divider below unless last. With a
// `detail` the row is kaftReaderDetailRowHeight(..., leading = true) tall.
void kaftReaderRadioRow(const GfxRenderer& r, const Rect& rc, const char* label, const char* value,
                        const MaskArt* trailing, bool checked, bool divider, const char* detail = nullptr);

// Pager: full-width row on the paper, chevron left, "Page x of y" centred, chevron right.
// `compact`: the same parts at the right of a sub-sheet's title row, with 40 px chevron targets.
void kaftReaderPager(const GfxRenderer& r, const Rect& rc, const char* text, bool prevEnabled, bool nextEnabled,
                     bool compact = false);
// Rects of the two chevrons inside a pager rect.
Rect kaftReaderPagerPrevRect(const GfxRenderer& r, const Rect& pager, bool compact = false);
Rect kaftReaderPagerNextRect(const GfxRenderer& r, const Rect& pager, bool compact = false);
// Place of the compact pager in a sub-sheet header block: sized to its text, 8 px from the right edge.
Rect kaftReaderCompactPagerRect(const GfxRenderer& r, const Rect& header, const char* text);

// One option of a segmented control (40 tall): selected = dark plate with paper
// text, else the light plate. `first`/`last` round the control's outer corners.
// With `art` and an empty label the 24 px icon is drawn centred instead of text.
void kaftReaderSegment(const GfxRenderer& r, const Rect& rc, const char* label, bool selected, bool first, bool last,
                       const MaskArt* art = nullptr);
// Its text or icon alone, for a cell that draws its own background.
void kaftReaderSegmentLabel(const GfxRenderer& r, const Rect& rc, const char* label, const MaskArt* art);

// Centred secondary text (Medium 15) in `rc`.
void kaftReaderCaption(const GfxRenderer& r, const Rect& rc, const char* text);

// A divider-gray rule filling `rc` (the top border of a sheet over the page).
void kaftReaderRule(const GfxRenderer& r, const Rect& rc);

// Full-width plate button with an optional leading icon, label centred.
void kaftReaderButton(const GfxRenderer& r, const Rect& rc, const MaskArt* icon, const char* label);

// Button-cursor outline around a focused target.
void kaftReaderFocus(const GfxRenderer& r, const Rect& rc);
