// Reader menu pieces (see ReaderMenu.h). Sizes are design pixels
// through designToLogical; text uses the bundled UI faces, bold for the
// design's Medium and SemiBold weights.
#include "components/theme/ReaderMenu.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "UiFontIds.h"
#include "components/MaskIcon.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"

namespace {
constexpr int LABEL_FONT = UI_10_FONT_ID;   // 15/20 SemiBold rows and buttons
constexpr int VALUE_FONT = UI_VALUE_FONT_ID;  // 15/20 Medium (Bold style) row values, as in Settings
constexpr int TITLE_FONT = UI_12_FONT_ID;   // 18/24 SemiBold sub-header
constexpr int HEADER_VALUE_FONT = UI_HEADING_FONT_ID;  // 16/21 SemiBold, the sub-header's value (Figma heading)
constexpr int SMALL = UI_SMALL_FONT_ID;     // Allo 14 px: Medium (Bold style) labels, Regular tile sub-lines
constexpr int TILE_FONT = UI_TILE_FONT_ID;  // Allo 14 px at the list rows' label weight (Bold style)
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr auto REGULAR = EpdFontFamily::REGULAR;

constexpr int PAD = 16;
constexpr int ROW_H = 56;
constexpr int SUB_ROW = 40;  // sub-header first line; the header is this + 8 padding + 1 border
constexpr int PLATE_RADIUS = 8;
constexpr int DISABLED_LEVEL = Shade::TERTIARY;    // text/tertiary
constexpr int SLIDER_PAD_Y = 12;  // above and below
constexpr int SLIDER_H = 65;      // 12 + 40 + 12, then the 1 px divider
constexpr int SLIDER_BUTTON = 40;

// Text drawn in ink, then lightened to `level` in gray frames (the gray is in
// the tint, the same way the subtitles are drawn).
void levelText(const GfxRenderer& r, const int font, const int x, const int y, const char* text, const int level,
               const EpdFontFamily::Style style) {
  r.drawText(font, x, y, text, true, style);
  if (level > 0 && r.isGrayFrame()) r.tintGray(x, y, r.getTextWidth(font, text, style), r.getLineHeight(font), level);
}

void centredY(const GfxRenderer& r, const int font, const Rect& rc, const int x, const char* text, const int level,
              const EpdFontFamily::Style style) {
  levelText(r, font, x, rc.y + (rc.height - r.getLineHeight(font)) / 2, text, level, style);
}

// Up to three wrapped lines in fixed buffers: the paint path does not allocate.
struct TileLines {
  char line[3][96];
  int count = 0;
};

// Longest prefix (bytes) of text[0..n) that fits maxW, cut at a space when a
// whole word fits, else by characters (never inside a UTF-8 sequence).
size_t fitPrefix(const GfxRenderer& r, const int font, const char* text, const size_t n, const int maxW,
                 const EpdFontFamily::Style style) {
  char probe[sizeof(TileLines::line[0])];
  size_t best = 0;
  for (size_t i = 1; i <= n && i < sizeof(probe); ++i) {
    if (i < n && text[i] != ' ') continue;
    memcpy(probe, text, i);
    probe[i] = '\0';
    if (r.getTextWidth(font, probe, style) > maxW) break;
    best = i;
  }
  if (best == 0) {
    for (size_t i = 1; i <= n && i < sizeof(probe); ++i) {
      if (i < n && (static_cast<unsigned char>(text[i]) & 0xC0) == 0x80) continue;
      memcpy(probe, text, i);
      probe[i] = '\0';
      if (best != 0 && r.getTextWidth(font, probe, style) > maxW) break;
      best = i;  // the first character is always kept
    }
  }
  return best;
}

// Greedy wrap at spaces: each line but the last takes the most whole words that
// fit; the last line takes the rest (the caller clips it).
TileLines wrapLines(const GfxRenderer& r, const int font, const char* text, const int maxW,
                    const EpdFontFamily::Style style, const int maxLines = 2) {
  TileLines out;
  const int cap = std::min(maxLines, 3);
  const char* p = text;
  while (*p == ' ') ++p;
  while (*p && out.count < cap) {
    if (out.count == cap - 1) {
      snprintf(out.line[out.count++], sizeof(out.line[0]), "%s", p);
      break;
    }
    const size_t n = strlen(p);
    const size_t best = fitPrefix(r, font, p, n, maxW, style);
    snprintf(out.line[out.count++], sizeof(out.line[0]), "%.*s", static_cast<int>(best), p);
    p += best;
    while (*p == ' ') ++p;
  }
  return out;
}

// The art is drawn 24 design px, centred in `slot`. A `level` > 0 draws the ink
// layer at that gray (a tint over the rect would also lighten the plate under it).
void icon(const GfxRenderer& r, const MaskArt& art, const Rect& slot, const int level) {
  const int s = readerPx(r, 24);
  const int x = slot.x + (slot.width - s) / 2;
  const int y = slot.y + (slot.height - s) / 2;
  if (level > 0 && art.ink) {
    drawMaskIcon(r, art.ink, UI_ICON_SRC, UI_ICON_SRC, true, x, y, s, s, true, level);
  } else {
    drawMaskArt(r, art, UI_ICON_SRC, x, y, s, true);
  }
}

}  // namespace

int readerPx(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

void readerPaper(const GfxRenderer& r, const Rect& rc) { r.fillRect(rc.x, rc.y, rc.width, rc.height, false); }

namespace {
// Icon over label, centred. Returns the width of the wider one.
int tileContent(const GfxRenderer& r, const Rect& rc, const MaskArt* art, const char* label) {
  const int textW = rc.width - 2 * readerPx(r, 8);
  // One long word may run closer to the edge rather than break.
  const bool wideWord = !strchr(label, ' ') && r.getTextWidth(TILE_FONT, label, BOLD) > textW;
  const int labelW = wideWord ? rc.width - 2 * readerPx(r, 4) : textW;
  const TileLines labelLines = wrapLines(r, TILE_FONT, label, labelW, BOLD);
  const int lh = r.getLineHeight(SMALL);
  const int iconSize = readerPx(r, 24);
  const int gap = readerPx(r, 4);
  const int contentH = iconSize + gap + labelLines.count * lh;
  int y = rc.y + (rc.height - contentH) / 2;
  if (art) icon(r, *art, Rect(rc.x, y, rc.width, iconSize), 0);
  y += iconSize + gap;
  int widest = art ? iconSize : 0;
  for (int i = 0; i < labelLines.count; ++i) {
    const char* line = labelLines.line[i];
    const int lineW = r.getTextWidth(TILE_FONT, line, BOLD);
    levelText(r, TILE_FONT, rc.x + (rc.width - lineW) / 2, y, line, 0, BOLD);
    widest = std::max(widest, lineW);
    y += lh;
  }
  return widest;
}
}  // namespace

void menuCell(const GfxRenderer& r, const Rect& rc, const MaskArt* art, const char* label, const bool on) {
  themeCell(r, rc);
  const int width = tileContent(r, rc, art, label);
  if (on) themeUnderline(r, rc, width);
}

void menuIcon(const GfxRenderer& r, const int centerX, const int centerY, const MaskArt& art, const bool on) {
  const int size = readerPx(r, RING);
  const Rect rc(centerX - size / 2, centerY - size / 2, size, size);
  icon(r, art, rc, 0);
  if (on) themeRing(r, rc);
}

// Header block: a 40 px first line, 8 px padding, then the 1 px border. The
// sheet's own 8 px top padding is added by the caller, not counted here.
int readerSubHeaderHeight(const GfxRenderer& r) {
  return readerPx(r, SUB_ROW) + readerPx(r, 8) + std::max(1, readerPx(r, 1));
}

Rect readerBackRect(const GfxRenderer& r, const Rect& header) {
  const int size = readerPx(r, 40);
  return Rect(header.x, header.y, size, size);  // its narrow arrow starts at the padding
}

void readerSubHeader(const GfxRenderer& r, const Rect& rc, const char* title, const char* value) {
  const Rect back = readerBackRect(r, rc);
  icon(r, icon_k_chevron_left, back, 0);
  const int divider = std::max(1, readerPx(r, 1));
  const Rect text(rc.x, rc.y, rc.width, back.height);
  // Title x = 52 design px, the same as a radio row's label (16 + 24 + 12).
  const int textX = rc.x + readerPx(r, PAD) + readerPx(r, 24) + readerPx(r, 12);
  centredY(r, TITLE_FONT, text, textX, title, 0, BOLD);
  if (value && *value) {
    const int w = r.getTextWidth(HEADER_VALUE_FONT, value, REGULAR);
    centredY(r, HEADER_VALUE_FONT, text, rc.x + rc.width - readerPx(r, PAD) - w, value, 0, REGULAR);
  }
  themeDottedHLine(r, rc.x, rc.y + rc.height - divider, rc.width, divider);
}

int readerSliderHeight(const GfxRenderer& r) { return readerPx(r, SLIDER_H); }

void readerSliderRects(const GfxRenderer& r, const Rect& rc, Rect& minus, Rect& track, Rect& plus) {
  const Rect cells(rc.x, rc.y + readerPx(r, SLIDER_PAD_Y), rc.width, readerPx(r, SLIDER_BUTTON));
  themeSliderCells(r, cells, minus, track, plus);
}

// Minus and plus beside the track, which has the static min label at its left
// and the max label at its right end.
void readerSlider(const GfxRenderer& r, const Rect& rc, const char* minLabel, const char* maxLabel, const int permille,
                  const bool divider) {
  Rect minus, track, plus;
  readerSliderRects(r, rc, minus, track, plus);
  icon(r, icon_cc_minus, minus, 0);
  icon(r, icon_cc_plus, plus, 0);

  themeSlider(r, track, SMALL, minLabel, maxLabel, permille);

  if (divider) {
    const int line = std::max(1, readerPx(r, 1));
    themeDottedHLine(r, rc.x, rc.y + rc.height - line, rc.width, line);
  }
}

int readerRowHeight(const GfxRenderer& r) { return readerPx(r, ROW_H); }

namespace {
constexpr int LEAD = 24 + 12;  // leading icon slot + gap: a child row's label starts here after the padding

// `text` cut with "..." so it fits maxW; `buf` holds the result. Never cuts inside a UTF-8 sequence.
const char* fitValue(const GfxRenderer& r, const int font, const char* text, const int maxW, char* buf,
                     const size_t bufSize, const EpdFontFamily::Style style) {
  if (r.getTextWidth(font, text, style) <= maxW) return text;
  size_t n = std::min(strlen(text), bufSize - 4);
  while (n > 0) {
    while (n > 0 && (static_cast<unsigned char>(text[n]) & 0xC0) == 0x80) --n;
    memcpy(buf, text, n);
    memcpy(buf + n, "...", 4);
    if (r.getTextWidth(font, buf, style) <= maxW) return buf;
    if (n > 0) --n;
  }
  return "...";
}
}  // namespace

void readerRow(const GfxRenderer& r, const Rect& rc, const char* label, const char* value, const bool divider,
               const bool child) {
  const int pad = readerPx(r, PAD);
  const int line = std::max(1, readerPx(r, 1));
  const int body = rc.height - (divider ? line : 0);
  const Rect text(rc.x, rc.y, rc.width, body);
  const int lead = child ? readerPx(r, LEAD) : 0;
  if (child) icon(r, icon_k_corner_down_right, Rect(rc.x + pad, rc.y, readerPx(r, 24), body), Shade::TERTIARY);
  const int labelX = rc.x + pad + lead;
  centredY(r, LABEL_FONT, text, labelX, label, 0, BOLD);
  if (value && *value) {
    // A long value is shortened before it reaches the label.
    char buf[96];
    const int room = rc.x + rc.width - pad - (labelX + r.getTextWidth(LABEL_FONT, label, BOLD) + readerPx(r, 12));
    const char* shown = fitValue(r, VALUE_FONT, value, std::max(0, room), buf, sizeof(buf), REGULAR);
    const int w = r.getTextWidth(VALUE_FONT, shown, REGULAR);
    centredY(r, VALUE_FONT, text, rc.x + rc.width - pad - w, shown, 0, REGULAR);
  }
  if (divider) themeDottedHLine(r, rc.x, rc.y + body, rc.width, line);
}

// Detail rows: a first line (label, value or toggle) and up to three lines of
// description under it, 16 px padding around.
namespace {
constexpr int DETAIL_FIRST_LINE = 24;
constexpr int DETAIL_LINE = 20;

// `leading`: the text column starts after a 24 px icon and 12 px gap (child rows).
int detailTextWidth(const GfxRenderer& r, const int rowWidth, const bool toggle, const bool leading) {
  // A toggle row keeps the toggle's column free under it too.
  return rowWidth - 2 * readerPx(r, PAD) - (toggle ? readerPx(r, 40 + 12) : 0) - (leading ? readerPx(r, LEAD) : 0);
}

// The description lines under a first line that ends at `top`, clipped to the text column.
void detailLines(const GfxRenderer& r, const Rect& rc, const int top, const char* detail, const bool toggle,
                 const bool leading) {
  const int pad = readerPx(r, PAD);
  const int x = rc.x + pad + (leading ? readerPx(r, LEAD) : 0);
  const int textW = detailTextWidth(r, rc.width, toggle, leading);
  const TileLines lines = wrapLines(r, LABEL_FONT, detail, textW, REGULAR, 3);
  const int lineH = readerPx(r, DETAIL_LINE);
  // Clipped to the text column: an over-long second line never reaches the toggle or the edge.
  const auto clip = r.getClipRect();
  r.setClipRect(x, top, std::max(0, textW), lines.count * lineH);
  for (int i = 0; i < lines.count; ++i) {
    centredY(r, LABEL_FONT, Rect(rc.x, top + i * lineH, rc.width, lineH), x, lines.line[i], 0, REGULAR);
  }
  r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
}
}  // namespace

int readerDetailRowHeight(const GfxRenderer& r, const char* detail, const int rowWidth, const bool toggle,
                          const bool leading) {
  const TileLines lines = wrapLines(r, LABEL_FONT, detail, detailTextWidth(r, rowWidth, toggle, leading), REGULAR, 3);
  // Summed per part, the same way readerDetailRow places them.
  return 2 * readerPx(r, PAD) + readerPx(r, DETAIL_FIRST_LINE) + lines.count * readerPx(r, DETAIL_LINE);
}

void readerDetailRow(const GfxRenderer& r, const Rect& rc, const char* label, const char* value, const char* detail,
                     const bool toggle, const bool on, const bool divider, const bool child) {
  const int pad = readerPx(r, PAD);
  const Rect first(rc.x, rc.y + pad, rc.width, readerPx(r, DETAIL_FIRST_LINE));
  const int labelX = rc.x + pad + (child ? readerPx(r, LEAD) : 0);
  if (child) icon(r, icon_k_corner_down_right, Rect(rc.x + pad, first.y, readerPx(r, 24), first.height), Shade::TERTIARY);
  centredY(r, LABEL_FONT, first, labelX, label, 0, BOLD);
  if (toggle) {
    readerToggle(r, readerToggleRect(r, first), on);
  } else if (value && *value) {
    char buf[96];
    const int room = rc.x + rc.width - pad - (labelX + r.getTextWidth(LABEL_FONT, label, BOLD) + readerPx(r, 12));
    const char* shown = fitValue(r, VALUE_FONT, value, std::max(0, room), buf, sizeof(buf), REGULAR);
    const int w = r.getTextWidth(VALUE_FONT, shown, REGULAR);
    centredY(r, VALUE_FONT, first, rc.x + rc.width - pad - w, shown, 0, REGULAR);
  }
  detailLines(r, rc, first.y + first.height, detail, toggle, child);
  if (divider) {
    const int line = std::max(1, readerPx(r, 1));
    themeDottedHLine(r, rc.x, rc.y + rc.height - line, rc.width, line);
  }
}

Rect readerToggleRect(const GfxRenderer& r, const Rect& row) {
  const int w = readerPx(r, 40);
  const int h = readerPx(r, 24);
  return Rect(row.x + row.width - readerPx(r, PAD) - w, row.y + (row.height - h) / 2, w, h);
}

void readerToggle(const GfxRenderer& r, const Rect& rc, const bool on) {
  const int thick = std::max(1, readerPx(r, DOT_SMALL));
  const int knob = readerPx(r, DOT_LARGE);
  const Rect line(rc.x, rc.y + (rc.height - thick) / 2, rc.width, thick);
  if (on) {
    r.fillRoundedRect(line.x, line.y, line.width, line.height, line.height / 2, Color::Black);
  } else {
    const int from = knob + readerPx(r, 4);
    themeDots(r, Rect(line.x + from, line.y, line.width - from, line.height));
  }
  r.fillRoundedRect(on ? rc.x + rc.width - knob : rc.x, rc.y + (rc.height - knob) / 2, knob, knob, knob / 2,
                    Color::Black);
}

void readerRadioRow(const GfxRenderer& r, const Rect& rc, const char* label, const char* value, const MaskArt* trailing,
                    const bool chosen, const bool divider) {
  const int pad = readerPx(r, PAD);
  const int gap = readerPx(r, 12);
  const int line = std::max(1, readerPx(r, 1));
  const int body = rc.height - (divider ? line : 0);
  const Rect text(rc.x, rc.y, rc.width, body);
  const int size = readerPx(r, 24);
  int right = rc.x + rc.width - pad;
  if (trailing) {
    // The trailing mark is drawn in secondary gray.
    icon(r, *trailing, Rect(right - size, text.y, size, text.height), 0);
    right -= size + gap;
  }
  if (value && *value) {
    const int w = r.getTextWidth(VALUE_FONT, value, REGULAR);
    centredY(r, VALUE_FONT, text, right - w, value, 0, REGULAR);
  }
  // A long name is clipped before the value, never drawn over it.
  const int labelX = rc.x + pad + (chosen ? themeRowDot(r, rc.x + pad, text.y + text.height / 2) : 0);
  const int labelRight = (value && *value) ? right - r.getTextWidth(VALUE_FONT, value, REGULAR) - gap : right;
  const auto clip = r.getClipRect();
  r.setClipRect(labelX, text.y, std::max(0, labelRight - labelX), text.height);
  centredY(r, LABEL_FONT, text, labelX, label, 0, BOLD);
  r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
  if (divider) themeDottedHLine(r, rc.x, rc.y + body, rc.width, line);
}

namespace {
// Chevron targets: the 24 px icon with the row's 16 px padding on both sides;
// compact, a 40 px button like the back chevron.
int pagerTargetWidth(const GfxRenderer& r, const bool compact) { return readerPx(r, compact ? 40 : 2 * PAD + 24); }
}  // namespace

Rect readerPagerPrevRect(const GfxRenderer& r, const Rect& pager, const bool compact) {
  return Rect(pager.x, pager.y, pagerTargetWidth(r, compact), pager.height);
}

Rect readerPagerNextRect(const GfxRenderer& r, const Rect& pager, const bool compact) {
  const int w = pagerTargetWidth(r, compact);
  return Rect(pager.x + pager.width - w, pager.y, w, pager.height);
}

// Up to the edge, as the back button is, with 4 px between a button and its text.
Rect readerCompactPagerRect(const GfxRenderer& r, const Rect& header, const char* text) {
  const int h = readerBackRect(r, header).height;
  const int w = 2 * (pagerTargetWidth(r, true) + readerPx(r, 4)) + r.getTextWidth(LABEL_FONT, text, BOLD);
  return Rect(header.x + header.width - w, header.y, w, h);
}

void readerPager(const GfxRenderer& r, const Rect& rc, const char* text, const bool prevEnabled, const bool nextEnabled,
                 const bool compact) {
  // Drawn as the back arrow is, also where the targets are wider.
  const Rect prev = readerPagerPrevRect(r, rc, /*compact=*/true);
  const Rect next = readerPagerNextRect(r, rc, /*compact=*/true);
  // Enabled chevron in ink; the end of the run is light gray.
  icon(r, icon_k_chevron_left, prev, prevEnabled ? 0 : DISABLED_LEVEL);
  icon(r, icon_k_chevron_right, next, nextEnabled ? 0 : DISABLED_LEVEL);
  const int w = r.getTextWidth(LABEL_FONT, text, BOLD);
  centredY(r, LABEL_FONT, rc, rc.x + (rc.width - w) / 2, text, 0, BOLD);
}

void readerSegment(const GfxRenderer& r, const Rect& rc, const char* label, const bool selected, const MaskArt* art) {
  const bool iconOnly = art && (!label || !*label);
  const int width = iconOnly ? readerPx(r, 24) : r.getTextWidth(SMALL, label, BOLD);
  if (iconOnly) {
    icon(r, *art, rc, 0);
  } else {
    r.drawText(SMALL, rc.x + (rc.width - width) / 2, rc.y + (rc.height - r.getLineHeight(SMALL)) / 2, label, true,
               BOLD);
  }
  if (selected) themeUnderline(r, rc, width);
}

void readerCaption(const GfxRenderer& r, const Rect& rc, const char* text) {
  const int w = r.getTextWidth(LABEL_FONT, text, REGULAR);
  centredY(r, LABEL_FONT, rc, rc.x + (rc.width - w) / 2, text, 0, REGULAR);
}

void readerRule(const GfxRenderer& r, const Rect& rc) {
  themeDottedHLine(r, rc.x, rc.y, rc.width, rc.height);
}

void readerButton(const GfxRenderer& r, const Rect& rc, const MaskArt* art, const char* label) {
  themePlate(r, rc, readerPx(r, PLATE_RADIUS), true, true, false);
  const int size = readerPx(r, 24);
  const int gap = readerPx(r, 8);
  const int textW = r.getTextWidth(LABEL_FONT, label, BOLD);
  const int total = (art ? size + gap : 0) + textW;
  int x = rc.x + (rc.width - total) / 2;
  if (art) {
    icon(r, *art, Rect(x, rc.y, size, rc.height), 0);
    x += size + gap;
  }
  centredY(r, LABEL_FONT, rc, x, label, 0, BOLD);
}

namespace {
constexpr int FIELD_BLOCK_H = 112;  // 32 + 48 + 32
constexpr int FIELD_PAD = 32;
constexpr int FIELD_H = 48;
constexpr int FIELD_CLEAR = 40;
constexpr int FIELD_FONT = UI_LENGTH_FONT_ID;
// As on the clock screen (ClockActivity).
constexpr int KEYPAD_PAD = 6;  // above the keys
constexpr int KEY_H = 45;
constexpr int KEY_ICON = 27;
constexpr int KEY_FONT = UI_DIGIT_FONT_ID;

Rect fieldRect(const GfxRenderer& r, const Rect& block) {
  const int pad = readerPx(r, FIELD_PAD);
  return Rect(block.x + pad, block.y + pad, block.width - 2 * pad, readerPx(r, FIELD_H));
}
}  // namespace

int readerNumberFieldHeight(const GfxRenderer& r) { return readerPx(r, FIELD_BLOCK_H); }

Rect readerNumberClearRect(const GfxRenderer& r, const Rect& block) {
  const Rect f = fieldRect(r, block);
  const int s = readerPx(r, FIELD_CLEAR);
  return Rect(f.x + f.width - s, f.y + (f.height - s) / 2, s, s);
}

void readerNumberField(const GfxRenderer& r, const Rect& block, const char* digits, const bool clearable) {
  const Rect f = fieldRect(r, block);
  themeEntryLine(r, f);
  const int x = f.x;
  const int caretH = readerPx(r, 26);
  const int textW = digits && *digits ? r.getTextWidth(FIELD_FONT, digits, BOLD) : 0;
  if (textW > 0) r.drawText(FIELD_FONT, x, f.y + (f.height - r.getLineHeight(FIELD_FONT)) / 2, digits, true, BOLD);
  r.fillRect(x + (textW > 0 ? textW + readerPx(r, 4) : 0), f.y + (f.height - caretH) / 2, readerPx(r, 2), caretH, true);
  if (clearable) icon(r, icon_k_circle_x, readerNumberClearRect(r, block), 0);
}

int readerKeypadHeight(const GfxRenderer& r) { return readerPx(r, KEYPAD_PAD + 4 * KEY_H); }

namespace {
// As far apart as on the clock screen, in the middle of the sheet.
int keypadX(const GfxRenderer& r, const int column) {
  return r.getScreenWidth() / 2 + (column - 1) * (stripIconX(r, 3) - stripIconX(r, 0)) / 2;
}
}  // namespace

Rect readerKeypadKeyRect(const GfxRenderer& r, const Rect& panel, const int key) {
  const int column = key % 3;
  const int left = column == 0 ? panel.x : (keypadX(r, column - 1) + keypadX(r, column)) / 2;
  const int right = column == 2 ? panel.x + panel.width : (keypadX(r, column) + keypadX(r, column + 1)) / 2;
  return Rect(left, panel.y + readerPx(r, KEYPAD_PAD + key / 3 * KEY_H), right - left, readerPx(r, KEY_H));
}

void readerKeypad(const GfxRenderer& r, const Rect& panel, const char* confirmLabel) {
  for (int key = 0; key < 12; ++key) {
    const Rect rc = readerKeypadKeyRect(r, panel, key);
    const int x = keypadX(r, key % 3);
    if (key == 11) {
      const int s = readerPx(r, KEY_ICON);
      drawMaskArt(r, icon_k_delete, UI_ICON_SRC, x - s / 2, rc.y + (rc.height - s) / 2, s, true);
    } else if (key == 9) {
      centredY(r, TITLE_FONT, rc, x - r.getTextWidth(TITLE_FONT, confirmLabel, BOLD) / 2, confirmLabel, 0, BOLD);
    } else {
      const char digit[2] = {static_cast<char>('0' + (key == 10 ? 0 : key + 1)), '\0'};
      centredY(r, KEY_FONT, rc, x - r.getTextWidth(KEY_FONT, digit, REGULAR) / 2, digit, 0, REGULAR);
    }
  }
}

void readerFocus(const GfxRenderer& r, const Rect& rc) {
  r.drawRoundedRect(rc.x, rc.y, rc.width, rc.height, std::max(1, readerPx(r, 2)), readerPx(r, PLATE_RADIUS), true);
}

// ---- Selection chrome (hold a word) ----
// A row of menu cells at the bottom or top of the screen, with the dotted line on the page side.
namespace {
constexpr int HANDLE_PX = 40;

const MaskArt* selectionArt(const Theme::SelectionIcon kind) {
  switch (kind) {
    case Theme::SelectionIcon::Lookup:
      return &icon_k_book_open;
    case Theme::SelectionIcon::Clip:
      return &icon_k_sticky_note;
    case Theme::SelectionIcon::Bookmark:
      return &icon_k_bookmark;
    case Theme::SelectionIcon::Previous:
      return &icon_k_arrow_left;
    case Theme::SelectionIcon::Next:
      return &icon_k_arrow_right;
    case Theme::SelectionIcon::None:
      break;
  }
  return nullptr;
}

Rect selectionBar(const GfxRenderer& r, const bool atTop) {
  int top, right, bottom, left;
  r.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int height = readerPx(r, CELL_HEIGHT);
  const int y = atTop ? top : r.getScreenHeight() - bottom - height;
  return Rect(left, y, r.getScreenWidth() - left - right, height);
}
}  // namespace

int Theme::selectionToolbarHeight(const GfxRenderer& r) const { return selectionBar(r, true).height; }

Rect Theme::selectionToolbarTile(const GfxRenderer& r, const bool atTop, const int index, const int count) const {
  const Rect bar = selectionBar(r, atTop);
  const int rule = std::max(1, readerPx(r, 1));
  const int n = std::max(1, count);
  const int left = bar.width * index / n;
  // The rule is on the page side: the top edge of a bottom bar, the bottom edge of a top bar.
  return Rect(bar.x + left, bar.y + (atTop ? 0 : rule), bar.width * (index + 1) / n - left, bar.height - rule);
}

void Theme::drawSelectionToolbar(const GfxRenderer& r, const bool atTop, const SelectionTool* tools,
                                 const int count) const {
  const Rect bar = selectionBar(r, atTop);
  const int rule = std::max(1, readerPx(r, 1));
  // Paper through the bezel below a bottom bar too, so no page text shows under it.
  const int paperBottom = atTop ? bar.y + bar.height : r.getScreenHeight();
  readerPaper(r, Rect(0, atTop ? 0 : bar.y, r.getScreenWidth(), paperBottom - (atTop ? 0 : bar.y)));
  readerRule(r, Rect(bar.x, atTop ? bar.y + bar.height - rule : bar.y, bar.width, rule));
  for (int i = 0; i < count; ++i) {
    menuCell(r, selectionToolbarTile(r, atTop, i, count), selectionArt(tools[i].icon), tools[i].label);
  }
}

int Theme::selectionHandleSize(const GfxRenderer& r) const { return readerPx(r, HANDLE_PX); }

void Theme::drawSelectionDot(const GfxRenderer& r, const int x, const int y, const bool above) const {
  const int size = readerPx(r, DOT_LARGE);
  const int overlap = std::max(1, readerPx(r, 1));  // into the black, so the two are one shape
  const int left = std::clamp(x - size / 2, 0, r.getScreenWidth() - size);
  r.fillRoundedRect(left, above ? y - size + overlap : y - overlap, size, size, size / 2, Color::Black);
}

void Theme::drawSelectionFill(const GfxRenderer& r, const Rect rect) const {
  r.invertRect(rect.x, rect.y, rect.width, rect.height);
}
