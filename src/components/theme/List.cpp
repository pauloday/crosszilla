// List rows, from the Figma "List Item" component. Sizes are design px
// (designToLogical); 1 design px = 2 panel px.
#include <Bitmap.h>
#include <GfxRenderer.h>
#include <HalStorage.h>

#include <algorithm>
#include <cmath>

#include "UiFontIds.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/icons/buttonDeviceArt.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "components/theme/Theme.h"
#include "fontIds.h"

namespace {
constexpr int FONT = UI_10_FONT_ID;
constexpr auto BOLD = EpdFontFamily::BOLD;
constexpr int VALUE_LEVEL = Shade::SECONDARY;  // text/secondary
int D(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

constexpr int ROW = 56;  // single-line row, without its divider
constexpr int PAD = 16;  // around the row's content
constexpr int ICON = 24;
constexpr int SHORT_VALUE = 56;   // a value up to this wide is never cut
constexpr int CHILD_INDENT = 20;  // a row that belongs to one above
constexpr int ICON_GAP = 12;      // icon to text, title to value
constexpr int ROW_DOT_GAP = 7;    // the dot of a chosen row to its text
constexpr int TITLE_BOX = 24;     // title line of a row with a description
constexpr int DESC_LINE = 20;
constexpr int DESC_MIN_ROW = 80;
constexpr int COMPACT_PAD = 5;    // above and below the text of a compact row
constexpr int HEADING_BAND = 32;  // section label above a row, then its divider
constexpr int TITLE_BAND = 60;    // the same with an icon and a large title
constexpr int TITLE_ICON = 26;
constexpr int DEVICE_BAND = 136;  // the device drawing under such a title
// A section button of the settings list, from its left and its top.
constexpr int SECTION_PAD = 12;
constexpr int SECTION_ICON = 20;
constexpr int SECTION_GAP = 5;
constexpr int SECTION_DOT = 3;      // the top of the dot
constexpr int SECTION_MIDDLE = 26;  // the middle of the icon and the label
constexpr int TOGGLE_W = 40;      // Figma "Toggle", as in the reader menu
constexpr int COVER_W = 32;       // book cover in place of the icon (Figma "List Item", Cover)
constexpr int COVER_H = 48;
constexpr int COVER_RADIUS = 4;
constexpr int COVER_ICON = 18;                        // placeholder icon
constexpr int COVER_LEVEL = Shade::PLACEHOLDER;       // surface/placeholder
constexpr int ICON_LEVEL = Shade::SECONDARY;          // icon/secondary: row and cover placeholder icons
constexpr int HIGHLIGHT_ICON_LEVEL = Shade::INK;      // icon/primary: row icons on the highlight

const MaskArt* iconArt(const UIIcon icon) {
  switch (icon) {
    case UIIcon::Number1:
    case UIIcon::Number2:
    case UIIcon::Number3:
    case UIIcon::Number4:
    case UIIcon::Number5:
    case UIIcon::Number6:
    case UIIcon::None:
      return nullptr;
    case UIIcon::Folder:
      return &icon_k_folder;
    case UIIcon::Wifi:
      return &icon_k_wifi;
    case UIIcon::Library:
      return &icon_k_library;
    case UIIcon::Hotspot:
      return &icon_k_hotspot;
    case UIIcon::Usb:
      return &icon_k_usb;
    case UIIcon::Globe:
      return &icon_k_cloud;
    case UIIcon::Cloud:
      return &icon_k_cloud;
    case UIIcon::WifiSignal100:
      return &icon_k_wifiSignal100;
    case UIIcon::WifiSignal66:
      return &icon_k_wifiSignal66;
    case UIIcon::WifiSignal33:
      return &icon_k_wifiSignal33;
    case UIIcon::Lock:
      return &icon_k_lock;
    case UIIcon::Next:
    case UIIcon::NextTertiary:
      return &icon_k_here;
    case UIIcon::Bookmark:
      return &icon_k_bookmarks;
    case UIIcon::ClippingRow:
      return &icon_k_clippings;
    case UIIcon::Device:
      return &icon_k_device;
    case UIIcon::BookInSeries:
      return &icon_k_childTertiary;
    case UIIcon::SettingsSystem:
      return &icon_k_chip;
    case UIIcon::SettingsDisplay:
      return &icon_k_settingsDisplay;
    case UIIcon::SettingsControls:
      return &icon_k_settingsControls;
    case UIIcon::SettingsLibrary:
      return &icon_k_bookOpen;
    case UIIcon::SettingsWifi:
      return &icon_k_plug;
    case UIIcon::FileFolder:
      return &icon_k_fileFolder;
    case UIIcon::FileBook:
      return &icon_k_fileBook;
    case UIIcon::FileImage:
      return &icon_k_fileImage;
    case UIIcon::FileFont:
      return &icon_k_fileFont;
    case UIIcon::FileOther:
      return &icon_k_fileOther;
    case UIIcon::Speaker:
      return &icon_k_speaker;
    case UIIcon::Headphones:
      return &icon_k_headphones;
    case UIIcon::Music:
      return &icon_k_music;
    case UIIcon::Podcast:
      return &icon_k_podcast;
    case UIIcon::Artist:
      return &icon_k_artist;
    case UIIcon::Album:
      return &icon_k_album;
    case UIIcon::Playlist:
      return &icon_k_list;
    case UIIcon::Shuffle:
      return &icon_k_shuffle;
    case UIIcon::Download:
      return &icon_k_download;
    case UIIcon::Playing:
      return &icon_k_volumeHigh;
    case UIIcon::Done:
      return &icon_k_finished;
    case UIIcon::Here:
      return &icon_k_here;
    default:  // files of any kind
      return &icon_k_book;
  }
}

// Draws a row icon at its design size. Folder, book and the like keep the
// list's secondary gray; the Wi-Fi signal icons, lock and outline arrow draw
// their own Figma colors.
bool ownColors(const UIIcon icon) {
  return icon == UIIcon::WifiSignal100 || icon == UIIcon::WifiSignal66 || icon == UIIcon::WifiSignal33 ||
         icon == UIIcon::Lock || icon == UIIcon::Next || icon == UIIcon::BookInSeries ||
         icon == UIIcon::Here;
}

// The digit of a Number icon, which is text and has no mask; 0 for the others.
char iconDigit(const UIIcon icon) {
  if (icon < UIIcon::Number1 || icon > UIIcon::Number6) return 0;
  return static_cast<char>('1' + static_cast<int>(icon) - static_cast<int>(UIIcon::Number1));
}

void drawRowIcon(const GfxRenderer& r, const UIIcon icon, const MaskArt& art, const int x, const int y, const int size,
                 const bool highlighted) {
  if (icon == UIIcon::NextTertiary) {
    drawMaskIcon(r, art.ink, UI_ICON_SRC, UI_ICON_SRC, true, x, y, size, size, true, Shade::TERTIARY);
    return;
  }
  if (!ownColors(icon) && art.ink) {
    drawMaskIcon(r, art.ink, UI_ICON_SRC, UI_ICON_SRC, true, x, y, size, size, true,
                 highlighted ? HIGHLIGHT_ICON_LEVEL : ICON_LEVEL);
    return;
  }
  drawMaskArt(r, art, UI_ICON_SRC, x, y, size, true);
}

// The same all in ink, also an icon of one gray layer.
void drawInkIcon(const GfxRenderer& r, const UIIcon icon, const int x, const int y, const int size) {
  const MaskArt* art = iconArt(icon);
  if (!art) return;
  MaskArt solid = *art;
  if (!solid.ink && !solid.gray) solid.ink = solid.dark;
  drawRowIcon(r, icon, solid, x, y, size, true);
}

// The icon text starts at: the row's content left plus icon (or cover) and gap.
int textInset(const GfxRenderer& r, const bool hasIcon, const bool hasCover = false, const bool square = false) {
  return D(r, PAD) + (hasCover ? D(r, (square ? COVER_H : COVER_W) + ICON_GAP) : hasIcon ? D(r, ICON + ICON_GAP) : 0);
}

// A toggle keeps its column free for the whole row, description included.
int toggleColumn(const GfxRenderer& r, const bool toggle) { return toggle ? D(r, TOGGLE_W + ICON_GAP) : 0; }

// Flat gray box (dither where the frame has no grays).
void coverFill(const GfxRenderer& r, const int x, const int y, const int w, const int h) {
  if (w <= 0 || h <= 0) return;
  if (r.isGrayFrame()) {
    r.fillRect(x, y, w, h, true);
    r.tintGray(x, y, w, h, COVER_LEVEL);
    return;
  }
  r.fillRectDither(x, y, w, h, Color::LightGray);
}

}  // namespace

void themeGrayFill(const GfxRenderer& r, int x, int y, int w, int h, const int level) {
  // In panel pixels, with the height in whole design pixels (2 panel px each
  // on the 4 Plus): a 1 design px line would otherwise round to 1 or 2 rows
  // by position.
  const float panelPerDesign = 2.0f * r.uiScale() / REFERENCE_UI_SCALE;
  const int designH = std::max(1, static_cast<int>(lroundf(h * r.uiScale() / panelPerDesign)));
  r.physicalRect(x, y, w, h);
  h = std::max(1, static_cast<int>(lroundf(designH * panelPerDesign)));
  const GfxRenderer::PhysicalScope physical(r);
  if (r.isGrayFrame()) {
    r.fillRect(x, y, w, h, true);
    r.tintGray(x, y, w, h, level);
    return;
  }
  r.fillRectDither(x, y, w, h, Color::LightGray);
}

void themeDottedHLine(const GfxRenderer& r, int x, int y, int w, int thickness) {
  if (w <= 0 || thickness <= 0) return;
  const float panelPerDesign = 2.0f * r.uiScale() / REFERENCE_UI_SCALE;
  const int designH = std::max(1, static_cast<int>(lroundf(thickness * r.uiScale() / panelPerDesign)));
  r.physicalRect(x, y, w, thickness);
  thickness = std::max(1, static_cast<int>(lroundf(designH * panelPerDesign)));
  const GfxRenderer::PhysicalScope physical(r);
  // Sparse dots: 2 px of ink then 4 px of gap, in physical pixels so the
  // pattern is even regardless of position.
  const int dot = std::max(1, thickness);
  const int gap = dot * 2;
  for (int dx = 0; dx < w; dx += dot + gap) {
    r.fillRect(x + dx, y, std::min(dot, w - dx), thickness, true);
  }
}

void themeCornerAngles(const GfxRenderer& r, const Rect& rc, const bool black) {
  constexpr int ARM = 12;  // design px
  const int line = designToLogical(r, DOT_SMALL);
  const int arm = std::min({designToLogical(r, ARM), rc.width / 3, rc.height / 3});
  if (arm <= 0) return;
  const int right = rc.x + rc.width;
  const int bottom = rc.y + rc.height;
  for (const int y : {rc.y, bottom - line}) {
    r.fillRect(rc.x, y, arm, line, black);
    r.fillRect(right - arm, y, arm, line, black);
  }
  for (const int x : {rc.x, right - line}) {
    r.fillRect(x, rc.y, line, arm, black);
    r.fillRect(x, bottom - arm, line, arm, black);
  }
}

// Figma "Book Cover" (list rows and the grid): the thumb filling the box in the shelf's
// tones, else a gray placeholder with a clock (cover still being made) or a
// picture (no cover). A 1 design px edge darkens what is under it by 10%
// (Figma overlay/tertiary), then the corners round off.
void bookCover(const GfxRenderer& r, const Rect& box, const Theme::ListRowSpec::Cover cover, const char* coverPath) {
  using Cover = Theme::ListRowSpec::Cover;
  // Placeholder gray first, under the art.
  coverFill(r, box.x, box.y, box.width, box.height);
  bool art = false;
  if (cover == Cover::Art && coverPath) {
    HalFile file;
    if (Storage.openFileForRead("LIB", coverPath, file)) {
      Bitmap bitmap(file);
      if (bitmap.parseHeaders() == BmpReaderError::Ok && bitmap.getWidth() > 0 && bitmap.getHeight() > 0) {
        // Zoom to fill: crop the art to the box's 2:3 around its centre, then
        // scale it down to the box. Thumbs are made at least as large as the
        // box (cover-scaled), so the art always fills it; drawBitmap does not
        // enlarge, so a smaller thumb (GIF) is centred on the gray.
        const float bw = static_cast<float>(bitmap.getWidth());
        const float bh = static_cast<float>(bitmap.getHeight());
        const float boxAspect = static_cast<float>(box.width) / static_cast<float>(box.height);
        float cropX = 0.0f;
        float cropY = 0.0f;
        if (bw / bh > boxAspect) {
          cropX = 1.0f - bh * boxAspect / bw;
        } else {
          cropY = 1.0f - bw / boxAspect / bh;
        }
        // Under a pixel a side: no crop, so a 2:3 thumb keeps the fast 1-bit path.
        if (cropX * bw < 2.0f) cropX = 0.0f;
        if (cropY * bh < 2.0f) cropY = 0.0f;
        const float cw = static_cast<float>(r.bitmapWidth(bitmap)) * (1.0f - cropX);
        const float scale = std::min(1.0f, static_cast<float>(box.width) / cw);
        const int w = std::min(box.width, static_cast<int>(lroundf(cw * scale)));
        const int h = std::min(box.height, static_cast<int>(lroundf(cw * scale / boxAspect)));
        const int x = box.x + (box.width - w) / 2;
        const int y = box.y + (box.height - h) / 2;
        // Clipped to the box: rounding can leave the scaled art a pixel larger.
        const auto clip = r.getClipRect();
        const int left = std::max(box.x, clip[0]);
        const int top = std::max(box.y, clip[1]);
        r.setClipRect(left, top, std::max(0, std::min(box.x + box.width, clip[0] + clip[2]) - left),
                      std::max(0, std::min(box.y + box.height, clip[1] + clip[3]) - top));
        art = r.drawBitmap(bitmap, x, y, w, h, cropX, cropY);
        r.setClipRect(clip[0], clip[1], clip[2], clip[3]);
        if (art) r.remapGray(x, y, w, h, coverToneLut());
      }
      file.close();
    }
  }
  if (r.isGrayFrame()) {
    static const struct EdgeLut {
      uint8_t lut[16];
      EdgeLut() {
        for (int level = 0; level < 16; ++level) lut[level] = static_cast<uint8_t>(level + (15 - level + 5) / 10);
      }
    } edge;
    const int b = D(r, 1);
    r.remapGray(box.x, box.y, box.width, b, edge.lut);
    r.remapGray(box.x, box.y + box.height - b, box.width, b, edge.lut);
    r.remapGray(box.x, box.y + b, b, box.height - 2 * b, edge.lut);
    r.remapGray(box.x + box.width - b, box.y + b, b, box.height - 2 * b, edge.lut);
  }
  r.maskRoundedRectOutsideCorners(box.x, box.y, box.width, box.height, D(r, COVER_RADIUS));
  if (!art) {
    const int size = D(r, COVER_ICON);
    const MaskArt& icon = cover == Cover::Pending ? icon_k_time : icon_k_image;
    drawMaskIcon(r, icon.ink, UI_ICON_SRC, UI_ICON_SRC, true, box.x + (box.width - size) / 2,
                 box.y + (box.height - size) / 2, size, size, true, ICON_LEVEL);
  }
}

void drawFit(const GfxRenderer& r, const int x, const int y, const char* text, const int maxW,
             const EpdFontFamily::Style style) {
  if (maxW <= 0) return;
  if (r.getTextWidth(FONT, text, style) <= maxW) {
    r.drawText(FONT, x, y, text, true, style);
  } else {
    r.drawText(FONT, x, y, r.truncatedText(FONT, text, maxW, style).c_str(), true, style);
  }
}

int themeRowDot(const GfxRenderer& r, const int x, const int centerY) {
  const int dot = D(r, DOT_MEDIUM);
  r.fillRoundedRect(x, centerY - dot / 2, dot, dot, dot / 2, Color::Black);
  return dot + D(r, ROW_DOT_GAP);
}

int descriptionLines(const GfxRenderer& r, const char* text, const int maxW, const int maxLines) {
  if (maxLines <= 1) return 1;
  return std::clamp(static_cast<int>(r.wrappedText(FONT, text, maxW, maxLines).size()), 1, maxLines);
}

int Theme::rowListMinHeight(const GfxRenderer& r) const { return D(r, ROW) + D(r, 1); }

// The title and one line under it, also when there is nothing to put there.
int Theme::compactRowHeight(const GfxRenderer& r) const {
  return D(r, 2 * COMPACT_PAD + TITLE_BOX + DESC_LINE) + D(r, 1);
}

void Theme::drawRowPager(const GfxRenderer& r, const Rect& rect, const char* text, const bool prevEnabled,
                         const bool nextEnabled) const {
  themeDottedHLine(r, rect.x, rect.y, rect.width, D(r, 1));
  readerPager(r, Rect(rect.x, rect.y + D(r, 1), rect.width, rect.height - D(r, 1)), text, prevEnabled, nextEnabled);
}

// Band plus divider, summed the way drawRowListRow draws them.
int Theme::rowListHeadingHeight(const GfxRenderer& r, const ListRowSpec& spec) const {
  if (!spec.heading) return 0;
  if (spec.headingIcon == UIIcon::None) return D(r, HEADING_BAND) + D(r, 1);
  return D(r, TITLE_BAND) + (spec.headingDevice ? D(r, DEVICE_BAND) : 0) + D(r, 1);
}

int Theme::rowListHeight(const GfxRenderer& r, const ListRowSpec& spec, const int width) const {
  const int heading = rowListHeadingHeight(r, spec);
  const int noDivider = spec.divider ? 0 : D(r, 1);
  if (spec.compact) return heading + compactRowHeight(r) - noDivider;
  const bool cover = spec.cover != ListRowSpec::Cover::None;
  // A cover row keeps the two-line height when the author is missing.
  if (!spec.description && !cover) return heading + rowListMinHeight(r) - noDivider;
  const int trailing = spec.trailingIcon != UIIcon::None ? D(r, ICON + ICON_GAP) : 0;  // as drawRowListRow wraps
  const int textW = width - textInset(r, spec.icon != UIIcon::None, cover, spec.squareCover) - D(r, PAD) -
                    toggleColumn(r, spec.toggle) - trailing;
  const int lines = spec.description ? descriptionLines(r, spec.description, textW, spec.descriptionLines) : 1;
  // A cover row hugs its text (Figma: 76 + divider); the cover fits inside.
  const int body = D(r, 2 * PAD + TITLE_BOX + DESC_LINE * lines);
  return heading + (cover ? body : std::max(D(r, DESC_MIN_ROW), body)) + D(r, 1) - noDivider;
}

// Sync "Progress found" (Figma 484:30359): a block of an icon, a bold title, up to three description
// lines, then a 274 px secondary button under the text, closed by a divider. Returns the block's height;
// `button` is its tap rect.
int syncBlock(const GfxRenderer& r, const Rect& area, const UIIcon icon, const char* title, const char* const* lines,
              const int lineCount, const char* buttonLabel, const bool focused, Rect& button) {
  const int pad = D(r, PAD);
  const int textX = area.x + textInset(r, true);
  const int lineH = r.getLineHeight(FONT);
  if (const MaskArt* art = iconArt(icon)) drawRowIcon(r, icon, *art, area.x + pad, area.y + pad, D(r, ICON), false);
  drawFit(r, textX, area.y + pad + (D(r, TITLE_BOX) - lineH) / 2, title, area.x + area.width - pad - textX, BOLD);
  int y = area.y + pad + D(r, TITLE_BOX);
  for (int i = 0; i < lineCount; ++i) {
    drawFit(r, textX, y + (D(r, DESC_LINE) - lineH) / 2, lines[i], area.x + area.width - pad - textX,
            EpdFontFamily::REGULAR);
    y += D(r, DESC_LINE);
  }
  y += pad;
  button = Rect(textX, y, area.x + area.width - pad - textX, D(r, 40));
  themePlate(r, button, D(r, 8), true, true, false);
  const std::string text = r.truncatedText(UI_SMALL_FONT_ID, buttonLabel, button.width - 2 * D(r, 8), BOLD);
  r.drawText(UI_SMALL_FONT_ID, button.x + (button.width - r.getTextWidth(UI_SMALL_FONT_ID, text.c_str(), BOLD)) / 2,
             button.y + (button.height - r.getLineHeight(UI_SMALL_FONT_ID)) / 2, text.c_str(), true, BOLD);
  if (focused) {
    const int ring = D(r, 3);
    r.drawRoundedRect(button.x - ring, button.y - ring, button.width + 2 * ring, button.height + 2 * ring, 2,
                      D(r, 8) + ring, true);
  }
  y += button.height + pad;
  themeDottedHLine(r, area.x, y, area.width, D(r, 1));
  return y + D(r, 1) - area.y;
}

void Theme::drawSectionButton(const GfxRenderer& r, const Rect& cell, const UIIcon icon, const char* const label,
                              const bool open) const {
  const int size = D(r, SECTION_ICON);
  const int x = cell.x + D(r, SECTION_PAD);
  const int middle = cell.y + D(r, SECTION_MIDDLE);
  drawInkIcon(r, icon, x, middle - size / 2, size);
  if (open) {
    const int dot = D(r, DOT_MEDIUM);
    r.fillRoundedRect(x + (size - dot) / 2, cell.y + D(r, SECTION_DOT), dot, dot, dot / 2, Color::Black);
  }
  const int textX = x + size + D(r, SECTION_GAP);
  const std::string text = r.truncatedText(UI_TILE_FONT_ID, label, cell.x + cell.width - textX, BOLD);
  r.drawText(UI_TILE_FONT_ID, textX, middle - r.getLineHeight(UI_TILE_FONT_ID) / 2, text.c_str(), true, BOLD);
}

void Theme::drawRowListRow(const GfxRenderer& r, const Rect& full, const ListRowSpec& spec,
                           const bool highlight) const {
  const int pad = D(r, PAD);
  const int divider = D(r, 1);
  const int lineH = r.getLineHeight(FONT);
  const bool twoLine = spec.description != nullptr;
  const int padY = spec.compact ? D(r, COMPACT_PAD) : pad;

  // Heading band: bold label in the value gray, or an icon and a large title, divider below.
  Rect row = full;
  if (spec.heading && spec.headingIcon != UIIcon::None) {
    const int height = rowListHeadingHeight(r, spec);
    const int band = D(r, TITLE_BAND);
    const int size = D(r, TITLE_ICON);
    drawInkIcon(r, spec.headingIcon, full.x + pad, full.y + (band - size) / 2, size);
    const int x = full.x + pad + size + D(r, ICON_GAP);
    const std::string title =
        r.truncatedText(UI_SECTION_FONT_ID, spec.heading, full.x + full.width - pad - x, BOLD);
    r.drawText(UI_SECTION_FONT_ID, x, full.y + (band - r.getLineHeight(UI_SECTION_FONT_ID)) / 2, title.c_str(), true,
               BOLD);
    if (spec.headingDevice) {
      drawButtonDevice(r, Rect(full.x, full.y + band, full.width, height - band));
    } else {
      themeDottedHLine(r, full.x, full.y + band, full.width, divider);
    }
    row = Rect(full.x, full.y + height, full.width, full.height - height);
  } else if (spec.heading) {
    const int band = D(r, HEADING_BAND);
    const int x = full.x + pad;
    const int y = full.y + (band - lineH) / 2;
    drawFit(r, x, y, spec.heading, full.width - 2 * pad, BOLD);
    r.tintGray(x, y, std::min(full.width - 2 * pad, r.getTextWidth(FONT, spec.heading, BOLD)), lineH, VALUE_LEVEL);
    themeDottedHLine(r, full.x, full.y + band, full.width, divider);
    row = Rect(full.x, full.y + band + divider, full.width, full.height - band - divider);
  }
  const int body = row.height - (spec.divider ? divider : 0);

  if (highlight) themePlate(r, Rect(row.x, row.y, row.width, body), 0, false, false, false);

  // Book cover, centred in the row; it takes the icon's place.
  const bool cover = spec.cover != ListRowSpec::Cover::None;
  if (cover) {
    const int h = D(r, COVER_H);
    bookCover(r, Rect(row.x + pad, row.y + (body - h) / 2, spec.squareCover ? h : D(r, COVER_W), h), spec.cover,
              spec.coverPath);
  }

  // Icon. A row with a description aligns it to the title line.
  const MaskArt* art = cover ? nullptr : iconArt(spec.icon);
  if (art) {
    const int size = D(r, ICON);
    drawRowIcon(r, spec.icon, *art, row.x + pad, row.y + (twoLine ? pad : (body - size) / 2), size, highlight);
  }

  const char number[2] = {cover ? '\0' : iconDigit(spec.icon), '\0'};
  if (number[0]) {
    const int box = twoLine ? 2 * pad + D(r, ICON) : body;
    r.drawText(FONT, row.x + pad, row.y + (box - r.getLineHeight(FONT)) / 2, number, true, BOLD);
  }

  // The marked row's icon; the other rows keep its column free, so that the titles line up.
  if (const MaskArt* mark = iconArt(spec.mark)) {
    const int size = D(r, ICON);
    drawRowIcon(r, spec.mark, *mark, row.x + pad, row.y + (twoLine ? pad : (body - size) / 2), size, highlight);
  }

  int textX = row.x + textInset(r, art != nullptr || number[0] || spec.markColumn, cover, spec.squareCover) +
              (spec.child ? D(r, CHILD_INDENT) : 0);
  if (spec.current) textX += themeRowDot(r, textX, row.y + padY + D(r, TITLE_BOX) / 2);
  int textRight = row.x + row.width - pad;
  if (spec.toggle) {
    // Centred on the title line: the whole row, or the first line of a row with a description.
    const Rect line =
        twoLine ? Rect(row.x, row.y + pad, row.width, D(r, TITLE_BOX)) : Rect(row.x, row.y, row.width, body);
    readerToggle(r, readerToggleRect(r, line), spec.toggleOn);
    textRight -= toggleColumn(r, true);
  }
  // Trailing icon at the right edge, the value (if any) to its left.
  if (const MaskArt* trailing = iconArt(spec.trailingIcon)) {
    const int size = D(r, ICON);
    // The arrow is narrow: its tip, not its box, ends at the padding.
    const bool arrow = spec.trailingIcon == UIIcon::Next || spec.trailingIcon == UIIcon::NextTertiary;
    const int x = textRight - size + (arrow ? D(r, 7) : 0);
    drawRowIcon(r, spec.trailingIcon, *trailing, x, row.y + (twoLine ? pad : (body - size) / 2), size, highlight);
    textRight = x - D(r, ICON_GAP);
  }
  // The description runs under the title and the value, up to any toggle or trailing icon.
  const int descriptionRight = textRight;
  if (spec.value && spec.value[0]) {
    // Regular by default; Medium (label/medium) where the design asks for it.
    const int font = spec.valueMedium ? UI_VALUE_FONT_ID : FONT;
    const auto style = spec.valueMedium ? BOLD : EpdFontFamily::REGULAR;
    const int valueH = r.getLineHeight(font);
    // A long value gives way to the title: cut with an ellipsis, never drawn over it. A short one (a time, a count)
    // stays whole and the title is cut instead.
    const int room = textRight - textX - r.getTextWidth(FONT, spec.title, BOLD) - D(r, ICON_GAP);
    const int whole = r.getTextWidth(font, spec.value, style);
    const std::string shown = whole <= D(r, SHORT_VALUE) ? std::string(spec.value)
                                                         : r.truncatedText(font, spec.value, std::max(room, 0), style);
    const int w = r.getTextWidth(font, shown.c_str(), style);
    const int x = textRight - w;
    // On the title line: the whole row, or the first line of a row with a description.
    const int y = twoLine ? row.y + padY + (D(r, TITLE_BOX) - valueH) / 2 : row.y + (body - valueH) / 2;
    r.drawText(font, x, y, shown.c_str(), true, style);
    if (!spec.inkValue) r.tintGray(x, y, w, valueH, VALUE_LEVEL);
    textRight = x - D(r, ICON_GAP);
  }

  if (twoLine) {
    drawFit(r, textX, row.y + padY + (D(r, TITLE_BOX) - lineH) / 2, spec.title, textRight - textX, BOLD);
    const auto lines = r.wrappedText(FONT, spec.description, descriptionRight - textX, spec.descriptionLines);
    int y = row.y + padY + D(r, TITLE_BOX);
    for (const auto& line : lines) {
      r.drawText(FONT, textX, y + (D(r, DESC_LINE) - lineH) / 2, line.c_str());
      y += D(r, DESC_LINE);
    }
  } else {
    const int titleY = row.y + (body - lineH) / 2;
    drawFit(r, textX, titleY, spec.title, textRight - textX, spec.child ? EpdFontFamily::REGULAR : BOLD);
    // A muted row's title takes the value's gray.
    if (spec.muted)
      r.tintGray(textX, titleY, std::min(textRight - textX, r.getTextWidth(FONT, spec.title, BOLD)), lineH,
                 VALUE_LEVEL);
  }

  if (spec.divider) themeDottedHLine(r, row.x, row.y + body, row.width, divider);
}

// Figma wide button: the #d0cec9 plate, 8 px corners, label/status (14 px Medium) centred.
void Theme::drawWideButton(const GfxRenderer& r, const Rect& rect, const char* label, const bool pressed) const {
  themePlate(r, rect, D(r, 8), true, true, pressed);
  const int w = r.getTextWidth(UI_SMALL_FONT_ID, label, BOLD);
  const int h = r.getLineHeight(UI_SMALL_FONT_ID);
  r.drawText(UI_SMALL_FONT_ID, rect.x + (rect.width - w) / 2, rect.y + (rect.height - h) / 2, label, !pressed, BOLD);
  inputfeedback::target(r, rect);
}

// Figma message screen button (e.g. "Retry"): fill/strong plate (black), 8 px corners, label/status
// (14 px Medium) in the inverted text colour.
void Theme::drawStrongButton(const GfxRenderer& r, const Rect& rect, const char* label) const {
  drawWideButton(r, rect, label, true);
}

namespace {
// One number by a button: on the art's right or left, its centre at a fraction of the art's height, or below the art,
// its centre at a fraction of the art's width.
struct DeviceNumber {
  enum class Side : uint8_t { Left, Right, Below };
  Side side;
  float fraction;
};
// Figma "Button mapping": the device drawing at its natural size in design px, its gaps to the area
// edges, the gap between the art and the numbers, and the numbers, from 1.
struct DeviceArt {
  const PackedMask* mask;
  float artW, artH;
  float padTop, padBottom;  // the lower one holds the numbers below the art
  float gap;
  DeviceNumber numbers[6];
};
// 293:9696: 1 shortcut, 2 volume, 3 power (right side), 4 home (left of the button), 5 and 6 the keys right of it
// (below).
constexpr DeviceArt kDeviceArt = {&kButtonDeviceMask,
                                  123.4f,
                                  205.6f,
                                  12.0f,
                                  30.0f,
                                  8.0f,
                                  {{DeviceNumber::Side::Right, 0.235f},
                                   {DeviceNumber::Side::Right, 0.459f},
                                   {DeviceNumber::Side::Right, 0.658f},
                                   {DeviceNumber::Side::Left, 0.930f},
                                   {DeviceNumber::Side::Below, 0.569f},
                                   {DeviceNumber::Side::Below, 0.804f}}};
}  // namespace

// Settings > Controls: the device drawing with a number by each button, centred in `area`, then the 1 design
// px divider above the rows at the bottom of `area`. The drawing scales to fill the area (within the
// width); the numbers keep their size and gap to the art, at the same fraction of its height, so they
// follow the buttons.
void Theme::drawButtonDevice(const GfxRenderer& r, const Rect& area) const {
  const DeviceArt& d = kDeviceArt;
  const float k = static_cast<float>(D(r, 1000)) / 1000.0f;  // logical px per design px
  const auto L = [k](const float px) { return static_cast<int>(lroundf(px * k)); };
  constexpr float SIDE_PAD = 16.0f;
  const int lineH = r.getLineHeight(FONT);
  const float sideExtra = d.gap + static_cast<float>(r.getTextWidth(FONT, "4", BOLD)) / k;
  themeDottedHLine(r, area.x, area.y + area.height - D(r, 1), area.width, D(r, 1));
  const float availH = static_cast<float>(area.height - D(r, 1));
  float f = (availH / k - d.padTop - d.padBottom) / d.artH;
  const float fWidth = (static_cast<float>(area.width) / k - 2 * SIDE_PAD - 2 * sideExtra) / d.artW;
  if (fWidth < f) f = fWidth;
  if (f <= 0.2f) return;
  const int artW = L(d.artW * f);
  const int artH = L(d.artH * f);
  const int artX = area.x + (area.width - artW) / 2;
  const int artY = area.y + L(d.padTop) + (static_cast<int>(availH) - L(d.padTop + d.padBottom) - artH) / 2;
  drawPackedMask(r, *d.mask, artX, artY, artW, artH);
  char digit[2] = "1";
  for (const DeviceNumber& number : d.numbers) {
    const int w = r.getTextWidth(FONT, digit, BOLD);
    int x = artX + static_cast<int>(lroundf(number.fraction * artW)) - w / 2;
    int y = artY + artH + L(d.gap) / 2;
    if (number.side != DeviceNumber::Side::Below) {
      x = number.side == DeviceNumber::Side::Right ? artX + artW + L(d.gap) : artX - L(d.gap) - w;
      y = artY + static_cast<int>(lroundf(number.fraction * artH)) - lineH / 2;
    }
    r.drawText(FONT, x, y, digit, true, BOLD);
    ++digit[0];
  }
}
