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
constexpr int SECONDARY_LEVEL = Shade::SECONDARY;  // text/secondary
constexpr int DIVIDER_LEVEL = Shade::DIVIDER;      // border/subtle
constexpr int DISABLED_LEVEL = Shade::TERTIARY;    // text/tertiary
constexpr int SLIDER_PAD_X = 16;  // Figma 255:41841 / 261:54866: 16 left and right, 12 above and below
constexpr int SLIDER_PAD_Y = 12;
constexpr int SLIDER_H = 65;      // 12 + 40 + 12, then the 1 px divider
constexpr int SLIDER_BUTTON = 40;
constexpr int SLIDER_GAP = 2;
constexpr int SLIDER_THUMB_MIN = 33;  // the 0% fill is this wide, so the min label fits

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
void icon(const GfxRenderer& r, const MaskArt& art, const Rect& slot, const int level, const bool black = true) {
  const int s = readerPx(r, 24);
  const int x = slot.x + (slot.width - s) / 2;
  const int y = slot.y + (slot.height - s) / 2;
  if (level > 0 && art.ink) {
    drawMaskIcon(r, art.ink, UI_ICON_SRC, UI_ICON_SRC, true, x, y, s, s, black, level);
  } else {
    drawMaskArt(r, art, UI_ICON_SRC, x, y, s, black);
  }
}

// Paper over the half of `rc` at the control's end, then that half with the 8 px
// outer radius: a group clipped to 8 px with 2 px between parts.
void groupPlate(const GfxRenderer& r, const Rect& rc, const bool first, const bool last, const int level) {
  const int outer = readerPx(r, PLATE_RADIUS);
  const int inner = std::max(1, readerPx(r, 2));
  plateLevel(r, rc, inner, true, true, level);
  const int half = rc.width / 2;
  if (first) {
    const Rect side(rc.x, rc.y, half, rc.height);
    readerPaper(r, side);
    plateLevel(r, side, outer, true, false, level);
  }
  if (last) {
    const Rect side(rc.x + half, rc.y, rc.width - half, rc.height);
    readerPaper(r, side);
    plateLevel(r, side, outer, false, true, level);
  }
}

}  // namespace

int readerPx(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

void readerPaper(const GfxRenderer& r, const Rect& rc) { r.fillRect(rc.x, rc.y, rc.width, rc.height, false); }

namespace {
// Icon over label, centred.
void tileContent(const GfxRenderer& r, const Rect& rc, const MaskArt* art, const char* label, const bool enabled) {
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
  if (art) {
    MaskArt solid = *art;
    if (!solid.ink && !solid.gray) solid.ink = solid.dark;  // icons of one gray layer: ink, like the others
    icon(r, solid, Rect(rc.x, y, rc.width, iconSize), enabled ? 0 : DISABLED_LEVEL);
  }
  y += iconSize + gap;
  for (int i = 0; i < labelLines.count; ++i) {
    const char* line = labelLines.line[i];
    levelText(r, TILE_FONT, rc.x + (rc.width - r.getTextWidth(TILE_FONT, line, BOLD)) / 2, y, line,
              enabled ? 0 : DISABLED_LEVEL, BOLD);
    y += lh;
  }
}
}  // namespace

void readerTile(const GfxRenderer& r, const Rect& rc, const MaskArt* art, const char* label, const bool enabled) {
  themePlate(r, rc, readerPx(r, PLATE_RADIUS), true, true, false);
  tileContent(r, rc, art, label, enabled);
}

void menuCell(const GfxRenderer& r, const Rect& rc, const MaskArt* art, const char* label, const bool on) {
  themeCell(r, rc, on);
  tileContent(r, rc, art, label, true);
}

// Header block: a 40 px first line, 8 px padding, then the 1 px border. The
// sheet's own 8 px top padding is added by the caller, not counted here.
int readerSubHeaderHeight(const GfxRenderer& r) {
  return readerPx(r, SUB_ROW) + readerPx(r, 8) + std::max(1, readerPx(r, 1));
}

Rect readerBackRect(const GfxRenderer& r, const Rect& header) {
  const int size = readerPx(r, 40);
  return Rect(header.x + readerPx(r, 8), header.y, size, size);
}

void readerSubHeader(const GfxRenderer& r, const Rect& rc, const char* title, const char* value) {
  const Rect back = readerBackRect(r, rc);
  icon(r, icon_k_back, back, 0);
  const int divider = std::max(1, readerPx(r, 1));
  const Rect text(rc.x, rc.y, rc.width, back.height);
  // Title x = 52 design px, the same as a radio row's label (16 + 24 + 12).
  const int textX = rc.x + readerPx(r, PAD) + readerPx(r, 24) + readerPx(r, 12);
  centredY(r, TITLE_FONT, text, textX, title, 0, BOLD);
  if (value && *value) {
    const int w = r.getTextWidth(HEADER_VALUE_FONT, value, BOLD);
    centredY(r, HEADER_VALUE_FONT, text, rc.x + rc.width - readerPx(r, 12) - w, value, SECONDARY_LEVEL, BOLD);
  }
  themeGrayFill(r, rc.x, rc.y + rc.height - divider, rc.width, divider, DIVIDER_LEVEL);
}

int readerSliderHeight(const GfxRenderer& r) { return readerPx(r, SLIDER_H); }

void readerSliderRects(const GfxRenderer& r, const Rect& rc, Rect& minus, Rect& track, Rect& plus) {
  const int padX = readerPx(r, SLIDER_PAD_X);
  const int btn = readerPx(r, SLIDER_BUTTON);
  const int gap = readerPx(r, SLIDER_GAP);
  const int top = rc.y + readerPx(r, SLIDER_PAD_Y);
  const int left = rc.x + padX;
  const int right = rc.x + rc.width - padX;
  minus = Rect(left, top, btn, btn);
  plus = Rect(right - btn, top, btn, btn);
  track = Rect(left + btn + gap, top, (right - btn - gap) - (left + btn + gap), btn);
}

// As the light sliders: the fill is gray and `permille` (0..1000) wide, with the
// static min label at its left and the max label at the right end, in ink.
void readerSlider(const GfxRenderer& r, const Rect& rc, const char* minLabel, const char* maxLabel, const int permille,
                  const bool divider) {
  Rect minus, track, plus;
  readerSliderRects(r, rc, minus, track, plus);
  icon(r, icon_cc_minus, minus, 0);
  icon(r, icon_cc_plus, plus, 0);

  const int pad = readerPx(r, 12);
  const int minW = r.getTextWidth(SMALL, minLabel, BOLD);
  const int maxW = r.getTextWidth(SMALL, maxLabel, BOLD);
  const int v = std::clamp(permille, 0, 1000);
  const int minFill = std::max(readerPx(r, SLIDER_THUMB_MIN), minW + 2 * pad);
  const int fill = std::min(track.width, std::max(minFill, track.width * v / 1000));
  themeGrayFill(r, track.x, track.y, fill, track.height, Shade::SELECTED);

  const int ty = track.y + (track.height - r.getLineHeight(SMALL)) / 2;
  r.drawText(SMALL, track.x + pad, ty, minLabel, true, BOLD);
  r.drawText(SMALL, track.x + track.width - pad - maxW, ty, maxLabel, true, BOLD);

  if (divider) {
    const int line = std::max(1, readerPx(r, 1));
    themeGrayFill(r, rc.x, rc.y + rc.height - line, rc.width, line, DIVIDER_LEVEL);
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
  if (child) icon(r, icon_k_child, Rect(rc.x + pad, rc.y, readerPx(r, 24), body), Shade::TERTIARY);
  const int labelX = rc.x + pad + lead;
  centredY(r, LABEL_FONT, text, labelX, label, 0, BOLD);
  if (value && *value) {
    // A long value is shortened before it reaches the label.
    char buf[96];
    const int room = rc.x + rc.width - pad - (labelX + r.getTextWidth(LABEL_FONT, label, BOLD) + readerPx(r, 12));
    const char* shown = fitValue(r, VALUE_FONT, value, std::max(0, room), buf, sizeof(buf), BOLD);
    const int w = r.getTextWidth(VALUE_FONT, shown, BOLD);
    centredY(r, VALUE_FONT, text, rc.x + rc.width - pad - w, shown, SECONDARY_LEVEL, BOLD);
  }
  if (divider) themeGrayFill(r, rc.x, rc.y + body, rc.width, line, DIVIDER_LEVEL);
}

// Detail rows: a first line (label, value or toggle) and up to three lines of
// description under it, 16 px padding around.
namespace {
constexpr int DETAIL_FIRST_LINE = 24;
constexpr int DETAIL_LINE = 20;

// `leading`: the text column starts after a 24 px icon and 12 px gap (child and radio rows).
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
  if (child) icon(r, icon_k_child, Rect(rc.x + pad, first.y, readerPx(r, 24), first.height), Shade::TERTIARY);
  centredY(r, LABEL_FONT, first, labelX, label, 0, BOLD);
  if (toggle) {
    readerToggle(r, readerToggleRect(r, first), on);
  } else if (value && *value) {
    char buf[96];
    const int room = rc.x + rc.width - pad - (labelX + r.getTextWidth(LABEL_FONT, label, BOLD) + readerPx(r, 12));
    const char* shown = fitValue(r, VALUE_FONT, value, std::max(0, room), buf, sizeof(buf), BOLD);
    const int w = r.getTextWidth(VALUE_FONT, shown, BOLD);
    centredY(r, VALUE_FONT, first, rc.x + rc.width - pad - w, shown, SECONDARY_LEVEL, BOLD);
  }
  detailLines(r, rc, first.y + first.height, detail, toggle, child);
  if (divider) {
    const int line = std::max(1, readerPx(r, 1));
    themeGrayFill(r, rc.x, rc.y + rc.height - line, rc.width, line, DIVIDER_LEVEL);
  }
}

Rect readerToggleRect(const GfxRenderer& r, const Rect& row) {
  const int w = readerPx(r, 40);
  const int h = readerPx(r, 24);
  return Rect(row.x + row.width - readerPx(r, PAD) - w, row.y + (row.height - h) / 2, w, h);
}

void readerToggle(const GfxRenderer& r, const Rect& rc, const bool on) {
  const int radius = rc.height / 2;
  themePlate(r, rc, radius, true, true, on);
  const int knob = rc.height - 2 * readerPx(r, 3);
  const int inset = readerPx(r, 3);
  // On: light knob at the right on the dark pill. Off: dark knob at the left on the light pill.
  const int kx = on ? rc.x + rc.width - inset - knob : rc.x + inset;
  r.fillRoundedRect(kx, rc.y + inset, knob, knob, knob / 2, on ? Color::White : Color::Black);
}

void readerRadioRow(const GfxRenderer& r, const Rect& rc, const char* label, const char* value, const MaskArt* trailing,
                    const bool checked, const bool divider, const char* detail) {
  const int pad = readerPx(r, PAD);
  const int gap = readerPx(r, 12);
  const int line = std::max(1, readerPx(r, 1));
  const int body = rc.height - (divider ? line : 0);
  const bool hasDetail = detail && *detail;
  // With a description the first line is the 24 px line under the top padding.
  const Rect text =
      hasDetail ? Rect(rc.x, rc.y + pad, rc.width, readerPx(r, DETAIL_FIRST_LINE)) : Rect(rc.x, rc.y, rc.width, body);
  const int size = readerPx(r, 24);
  icon(r, checked ? icon_k_radioChecked : icon_k_radioUnchecked, Rect(rc.x + pad, text.y, size, text.height), 0);
  int right = rc.x + rc.width - pad;
  if (trailing) {
    // The trailing mark is drawn in secondary gray.
    icon(r, *trailing, Rect(right - size, text.y, size, text.height), SECONDARY_LEVEL);
    right -= size + gap;
  }
  if (value && *value) {
    const int w = r.getTextWidth(VALUE_FONT, value, BOLD);
    centredY(r, VALUE_FONT, text, right - w, value, SECONDARY_LEVEL, BOLD);
  }
  // A long name is clipped before the value, never drawn over it.
  const int labelX = rc.x + pad + size + gap;
  const int labelRight = (value && *value) ? right - r.getTextWidth(VALUE_FONT, value, BOLD) - gap : right;
  const auto clip = r.getClipRect();
  r.setClipRect(labelX, text.y, std::max(0, labelRight - labelX), text.height);
  centredY(r, LABEL_FONT, text, labelX, label, 0, BOLD);
  r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
  if (hasDetail) detailLines(r, rc, text.y + text.height, detail, false, true);
  if (divider) themeGrayFill(r, rc.x, rc.y + body, rc.width, line, DIVIDER_LEVEL);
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

// The title row's own spacing: 8 px to the edge, as left of the back button, and
// 4 px between a button and its text, as between the back button and the title.
Rect readerCompactPagerRect(const GfxRenderer& r, const Rect& header, const char* text) {
  const int h = readerBackRect(r, header).height;
  const int w = 2 * (pagerTargetWidth(r, true) + readerPx(r, 4)) + r.getTextWidth(LABEL_FONT, text, BOLD);
  return Rect(header.x + header.width - readerPx(r, 8) - w, header.y, w, h);
}

void readerPager(const GfxRenderer& r, const Rect& rc, const char* text, const bool prevEnabled, const bool nextEnabled,
                 const bool compact) {
  const Rect prev = readerPagerPrevRect(r, rc, compact);
  const Rect next = readerPagerNextRect(r, rc, compact);
  // Enabled chevron in ink; the end of the run is light gray.
  icon(r, icon_k_chevronLeft, prev, prevEnabled ? 0 : DISABLED_LEVEL);
  icon(r, icon_k_chevronRight, next, nextEnabled ? 0 : DISABLED_LEVEL);
  const int w = r.getTextWidth(LABEL_FONT, text, BOLD);
  centredY(r, LABEL_FONT, rc, rc.x + (rc.width - w) / 2, text, 0, BOLD);
}

void readerSegment(const GfxRenderer& r, const Rect& rc, const char* label, const bool selected, const bool first,
                   const bool last, const MaskArt* art) {
  if (selected) {
    groupPlate(r, rc, first, last, Shade::SELECTED);
    themeSelectionInside(r, rc, readerPx(r, PLATE_RADIUS), first, last);
  }
  readerSegmentLabel(r, rc, label, art);
}

void readerSegmentLabel(const GfxRenderer& r, const Rect& rc, const char* label, const MaskArt* art) {
  if (art && (!label || !*label)) {
    icon(r, *art, rc, 0);
    return;
  }
  const int w = r.getTextWidth(SMALL, label, BOLD);
  const int x = rc.x + (rc.width - w) / 2;
  r.drawText(SMALL, x, rc.y + (rc.height - r.getLineHeight(SMALL)) / 2, label, true, BOLD);
}

void readerCaption(const GfxRenderer& r, const Rect& rc, const char* text) {
  const int w = r.getTextWidth(LABEL_FONT, text, BOLD);
  centredY(r, LABEL_FONT, rc, rc.x + (rc.width - w) / 2, text, SECONDARY_LEVEL, BOLD);
}

void readerRule(const GfxRenderer& r, const Rect& rc) {
  themeGrayFill(r, rc.x, rc.y, rc.width, rc.height, DIVIDER_LEVEL);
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
constexpr int FIELD_BORDER = 2;
constexpr int FIELD_TEXT_X = 12;    // inside the border
constexpr int FIELD_CLEAR = 40;
constexpr int KEYPAD_H = 188;       // 8 + 4 * 40 + 3 * 4 + 8
constexpr int KEYPAD_PAD = 8;
constexpr int KEY_H = 40;
constexpr int KEY_GAP = 4;
constexpr int KEY_FONT = UI_KEY_FONT_ID;  // Allo Medium 20 (label/key)

Rect fieldRect(const GfxRenderer& r, const Rect& block) {
  const int pad = readerPx(r, FIELD_PAD);
  return Rect(block.x + pad, block.y + pad, block.width - 2 * pad, readerPx(r, FIELD_H));
}
}  // namespace

int readerNumberFieldHeight(const GfxRenderer& r) { return readerPx(r, FIELD_BLOCK_H); }

Rect readerNumberClearRect(const GfxRenderer& r, const Rect& block) {
  const Rect f = fieldRect(r, block);
  const int s = readerPx(r, FIELD_CLEAR);
  const int inset = readerPx(r, 4);  // 2 border + 2 padding
  return Rect(f.x + f.width - inset - s, f.y + inset, s, s);
}

void readerNumberField(const GfxRenderer& r, const Rect& block, const char* digits, const bool clearable) {
  const Rect f = fieldRect(r, block);
  const int radius = readerPx(r, PLATE_RADIUS);
  const int border = readerPx(r, FIELD_BORDER);
  r.fillRoundedRect(f.x, f.y, f.width, f.height, radius, Color::Black);
  r.fillRoundedRect(f.x + border, f.y + border, f.width - 2 * border, f.height - 2 * border,
                    std::max(0, radius - border), Color::White);
  const int x = f.x + border + readerPx(r, FIELD_TEXT_X);
  const int caretH = readerPx(r, 28);
  const int textW = digits && *digits ? r.getTextWidth(KEY_FONT, digits, BOLD) : 0;
  if (textW > 0) r.drawText(KEY_FONT, x, f.y + (f.height - r.getLineHeight(KEY_FONT)) / 2, digits, true, BOLD);
  r.fillRect(x + textW, f.y + (f.height - caretH) / 2, readerPx(r, 2), caretH, true);
  if (clearable) icon(r, icon_k_clear, readerNumberClearRect(r, block), 0);
}

int readerKeypadHeight(const GfxRenderer& r) { return readerPx(r, KEYPAD_H); }

Rect readerKeypadKeyRect(const GfxRenderer& r, const Rect& panel, const int key) {
  const int pad = readerPx(r, KEYPAD_PAD);
  const int gap = readerPx(r, KEY_GAP);
  const int h = readerPx(r, KEY_H);
  const int w = panel.width - 2 * pad;
  const int col = key % 3;
  const int row = key / 3;
  const int x0 = pad + (w + gap) * col / 3;
  const int x1 = pad + (w + gap) * (col + 1) / 3 - gap;
  return Rect(panel.x + x0, panel.y + pad + row * (h + gap), x1 - x0, h);
}

void readerKeypad(const GfxRenderer& r, const Rect& panel, const bool deleteShown, const char* confirmLabel,
                  const int pressed) {
  themeGrayFill(r, panel.x, panel.y, panel.width, panel.height, Shade::PLACEHOLDER);
  const int radius = readerPx(r, PLATE_RADIUS);
  for (int key = 0; key < 12; ++key) {
    if (key == 9 && !deleteShown) continue;
    const Rect rc = readerKeypadKeyRect(r, panel, key);
    // Confirm is ink on paper keys; a pressed key swaps the two, as on the keyboard.
    const bool ink = (key == 11) != (key == pressed);
    r.fillRoundedRect(rc.x, rc.y, rc.width, rc.height, radius, ink ? Color::Black : Color::White);
    if (key == 9) {
      icon(r, icon_k_backspace, rc, 0, !ink);
    } else if (key == 11) {
      const int x = rc.x + (rc.width - r.getTextWidth(LABEL_FONT, confirmLabel, BOLD)) / 2;
      r.drawText(LABEL_FONT, x, rc.y + (rc.height - r.getLineHeight(LABEL_FONT)) / 2, confirmLabel, !ink, BOLD);
    } else {
      const char digit[2] = {static_cast<char>('0' + (key == 10 ? 0 : key + 1)), '\0'};
      const int x = rc.x + (rc.width - r.getTextWidth(KEY_FONT, digit, BOLD)) / 2;
      r.drawText(KEY_FONT, x, rc.y + (rc.height - r.getLineHeight(KEY_FONT)) / 2, digit, !ink, BOLD);
    }
  }
}

void readerFocus(const GfxRenderer& r, const Rect& rc) {
  r.drawRoundedRect(rc.x, rc.y, rc.width, rc.height, std::max(1, readerPx(r, 2)), readerPx(r, PLATE_RADIUS), true);
}

// ---- Selection chrome (Figma "Reader: hold a word", 342x608 design px) ----
// A bar at the bottom or top of the screen: 1 px rule on the page side, 16 px padding, a row of tiles 8 px
// apart. Handles are 40 px teardrops whose
// square corner touches the word. The highlight is the 30% overlay (veilGray) in gray frames.
namespace {
constexpr int BAR_PAD = 16;
constexpr int BAR_GAP = 8;
constexpr int HANDLE_PX = 40;

int barTileHeight(const GfxRenderer& r) { return readerPx(r, UI_TILE_HEIGHT); }

const MaskArt* selectionArt(const Theme::SelectionIcon kind) {
  switch (kind) {
    case Theme::SelectionIcon::Lookup:
      return &icon_k_book;
    case Theme::SelectionIcon::Clip:
      return &icon_k_clippings;
    case Theme::SelectionIcon::Bookmark:
      return &icon_k_bookmarks;
    case Theme::SelectionIcon::Previous:
      return &icon_k_arrowLeft;
    case Theme::SelectionIcon::Next:
      return &icon_k_arrowRight;
    case Theme::SelectionIcon::None:
      break;
  }
  return nullptr;
}

Rect selectionBar(const GfxRenderer& r, const bool atTop) {
  int top, right, bottom, left;
  r.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int height = readerPx(r, BAR_PAD) * 2 + barTileHeight(r) + std::max(1, readerPx(r, 1));
  const int y = atTop ? top : r.getScreenHeight() - bottom - height;
  return Rect(left, y, r.getScreenWidth() - left - right, height);
}
}  // namespace

int Theme::selectionToolbarHeight(const GfxRenderer& r) const { return selectionBar(r, true).height; }

Rect Theme::selectionToolbarTile(const GfxRenderer& r, const bool atTop, const int index, const int count) const {
  const Rect bar = selectionBar(r, atTop);
  const int pad = readerPx(r, BAR_PAD);
  const int gap = readerPx(r, BAR_GAP);
  const int rule = std::max(1, readerPx(r, 1));
  const int n = std::max(1, count);
  const int width = (bar.width - 2 * pad - (n - 1) * gap) / n;
  // The rule is on the page side: the top edge of a bottom bar, the bottom edge of a top bar.
  const int y = bar.y + pad + (atTop ? 0 : rule);
  return Rect(bar.x + pad + index * (width + gap), y, width, barTileHeight(r));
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
    readerTile(r, selectionToolbarTile(r, atTop, i, count), selectionArt(tools[i].icon), tools[i].label,
               tools[i].enabled);
  }
}

int Theme::selectionHandleSize(const GfxRenderer& r) const { return readerPx(r, HANDLE_PX); }

void Theme::drawSelectionTeardrop(const GfxRenderer& r, const Rect rect, const bool above,
                                  const bool leftOfWord) const {
  // The square corner is the one touching the word: bottom-right for a start handle at the word's left,
  // top-left for an end handle at its right, mirrored for the other side.
  const bool squareTop = !above;
  const bool squareLeft = !leftOfWord;
  r.fillRoundedRect(rect.x, rect.y, rect.width, rect.height, rect.width / 2, !(squareTop && squareLeft),
                    !(squareTop && !squareLeft), !(!squareTop && squareLeft), !(!squareTop && !squareLeft),
                    Color::Black);
}

void Theme::drawSelectionFill(const GfxRenderer& r, const Rect rect) const {
  if (r.isGrayFrame()) {
    r.veilGray(rect.x, rect.y, rect.width, rect.height, 300);
    return;
  }
  r.fillRectDither(rect.x, rect.y, rect.width, rect.height, Color::LightGray, GfxRenderer::DitherMode::PreserveInk);
}
