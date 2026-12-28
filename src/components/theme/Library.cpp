// Library: the cover of the selected book with the filters and the orders beside it. Also the empty states.
#include <GfxRenderer.h>
#include <HalGPIO.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <esp_heap_caps.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "UiFontIds.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/emptyStateIcons.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"

namespace {
int D(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

constexpr int TEXT_W = 278;  // text block width
constexpr int TEXT_GAP = 4;
constexpr int GRAY_TEXT_LEVEL = Shade::SECONDARY;  // text/secondary, the list rows' value gray
constexpr int COVER_RADIUS = 8;

// The panel beside the cover, design px.
constexpr int COVER_W = 209;
constexpr int COVER_H = 314;
constexpr int PANEL_PAD = 16;     // screen edge to the cover
constexpr int COLUMN_GAP = 4;     // cover to the column of options
constexpr int LIST_GAP = 17;      // cover to the list, which then has room for whole rows
constexpr int OPTIONS_TOP = 44;   // under the icon strip, where the plus and the battery are
constexpr int OPTION_HEIGHT = 40;
constexpr int OPTION_SPLIT = 7;   // between the filters and the orders, with a line in it
constexpr int OPTION_DOT_GAP = 7;
constexpr int PLUS_GLYPH_HALF = 9;  // from the middle of the plus to its visible side

// Cover art reads darker on the panel than on screen: a tone curve
// (level^1.5, 0 white .. 15 black) lifts the mid-tones and keeps black and
// paper. Built once.
struct CoverLut {
  uint8_t lut[16];
  CoverLut() {
    for (int level = 0; level < 16; ++level) {
      const float t = static_cast<float>(level) / 15.0f;
      lut[level] = static_cast<uint8_t>(15.0f * t * sqrtf(t) + 0.5f);
    }
  }
};

// The covers shown last, kept in PSRAM for the next frame or the next visit:
// reading them from the card again is slow. One byte per pixel, about 300 KB
// each, so 1.5 MB with every slot filled.
struct ShelfCover {
  std::string path;
  uint8_t* gray = nullptr;  // 8-bit luminance, top row first
  int width = 0;            // pixels
  int height = 0;
  int logicalWidth = 0;  // size on screen when not scaled down
  int logicalHeight = 0;
  uint32_t lastUse = 0;
};
constexpr int SHELF_CACHE_SLOTS = 5;
ShelfCover shelfCache[SHELF_CACHE_SLOTS];
uint32_t shelfUse = 0;

void dropShelfCover(ShelfCover& slot) {
  heap_caps_free(slot.gray);
  slot = ShelfCover();
}

// The thumb's gray copy, from memory or read from the card into the slot used
// longest ago. nullptr when there is none (the caller draws the file itself).
const ShelfCover* shelfCover(const GfxRenderer& renderer, const std::string& path) {
  ShelfCover* oldest = &shelfCache[0];
  for (ShelfCover& slot : shelfCache) {
    if (slot.gray && slot.path == path) {
      slot.lastUse = ++shelfUse;
      return &slot;
    }
    if (slot.lastUse < oldest->lastUse) oldest = &slot;
  }
  const unsigned long start = millis();
  HalFile file;
  if (!Storage.openFileForRead("LIB", path, file)) return nullptr;
  Bitmap thumb(file);
  if (thumb.parseHeaders() != BmpReaderError::Ok) return nullptr;
  // The gray copy is stored after the 1-bit picture.
  Bitmap gray(file, false, false, thumb.dataEnd());
  if (gray.parseHeaders() != BmpReaderError::Ok || gray.getBpp() != 8 || gray.getWidth() != thumb.getWidth() ||
      gray.getHeight() != thumb.getHeight()) {
    return nullptr;
  }
  const int width = gray.getWidth();
  const int height = gray.getHeight();
  dropShelfCover(*oldest);
  auto* pixels =
      static_cast<uint8_t*>(heap_caps_malloc(static_cast<size_t>(width) * height, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  auto row = makeUniqueNoThrow<uint8_t[]>(static_cast<size_t>(gray.getRowBytes()));
  if (!pixels || !row) {
    LOG_ERR("LIB", "OOM: shelf cover %dx%d", width, height);
    heap_caps_free(pixels);
    return nullptr;
  }
  for (int y = 0; y < height; ++y) {
    if (gray.readRowGray(y, pixels + static_cast<size_t>(y) * width, row.get()) != BmpReaderError::Ok) {
      LOG_ERR("LIB", "shelf cover read failed: %s", path.c_str());
      heap_caps_free(pixels);
      return nullptr;
    }
  }
  *oldest =
      ShelfCover{path, pixels, width, height, renderer.bitmapWidth(thumb), renderer.bitmapHeight(thumb), ++shelfUse};
  LOG_DBG("LIB", "shelf cover read: %lu ms", millis() - start);
  return oldest;
}
}  // namespace

void Theme::releaseBookCovers() const {
  for (ShelfCover& slot : shelfCache) dropShelfCover(slot);
}

const uint8_t* coverToneLut() {
  static const CoverLut tone;
  return tone.lut;
}

// Figma "Unread: empty" and friends: the content area is a centred column with 32 px padding,
// a 96 px icon, 16 px, then a 18 px SemiBold title and a 14 px Regular line in text/secondary 4 px
// below it; both centred and wrapped to the column.
// A `lead` line (USB drive connected) sits between them: 15 px Regular in ink, 4 px under the title.
int Theme::drawEmptyState(GfxRenderer& renderer, const Rect area, const EmptyIcon icon, const char* title,
                          const char* body, const char* lead, const int reserveBelow) const {
  const int iconSize = D(renderer, 96);
  const int textW = std::min(D(renderer, TEXT_W), area.width);
  const int lineTitle = D(renderer, 24);  // Figma line heights, not the font's
  const int lineBody = D(renderer, 18);
  const int lineLead = D(renderer, 20);
  if (body && *body == '\0') body = nullptr;
  if (lead && *lead == '\0') lead = nullptr;
  const auto lines = body ? renderer.wrappedText(UI_SMALL_FONT_ID, body, textW, 3) : std::vector<std::string>{};
  const auto leadLines = lead ? renderer.wrappedText(UI_10_FONT_ID, lead, textW, 2) : std::vector<std::string>{};
  // EmptyIcon::None: the text alone (End of book in landscape).
  const int iconBlock = icon == EmptyIcon::None ? 0 : iconSize + D(renderer, 16);
  const int leadH = leadLines.empty() ? 0 : D(renderer, TEXT_GAP) + static_cast<int>(leadLines.size()) * lineLead;
  const int blockH = iconBlock + lineTitle + leadH +
                     (lines.empty() ? 0 : D(renderer, TEXT_GAP) + static_cast<int>(lines.size()) * lineBody) +
                     reserveBelow;
  // Figma: the frame pads 32 above and 40 below, so the block sits 4 design px above centre.
  int y = area.y + (area.height - blockH) / 2 - D(renderer, 4);

  const PackedMask* art = &icon_empty_book_open;
  switch (icon) {
    case EmptyIcon::Unread:
      art = &icon_empty_file_clock;
      break;
    case EmptyIcon::Finished:
      art = &icon_empty_book_check;
      break;
    case EmptyIcon::File:
      art = &icon_empty_file;
      break;
    case EmptyIcon::SdCard:
      art = &icon_empty_card_sim;
      break;
    case EmptyIcon::Image:
      art = &icon_empty_image;
      break;
    case EmptyIcon::Error:
      art = &icon_empty_circle_x;
      break;
    case EmptyIcon::Wifi:
      art = &icon_empty_wifi;
      break;
    case EmptyIcon::WifiFailed:
      art = &icon_empty_wifi_off;
      break;
    case EmptyIcon::Lock:
      art = &icon_empty_lock;
      break;
    case EmptyIcon::Sync:
      art = &icon_empty_refresh_cw;
      break;
    case EmptyIcon::Cloud:
      art = &icon_empty_cloud;
      break;
    case EmptyIcon::List:
      art = &icon_empty_list;
      break;
    case EmptyIcon::Settings:
      art = &icon_empty_wrench;
      break;
    case EmptyIcon::CrossPoint:
      art = &icon_empty_crosspoint;
      break;
    case EmptyIcon::Usb:
      art = &icon_empty_usb;
      break;
    case EmptyIcon::Bluetooth:
      art = &icon_empty_bluetooth;
      break;
    case EmptyIcon::Music:
      art = &icon_empty_music;
      break;
    case EmptyIcon::Podcast:
      art = &icon_empty_mic;
      break;
    case EmptyIcon::Book:
    case EmptyIcon::None:
      break;
  }
  if (iconBlock) {
    drawPackedMask(renderer, *art, area.x + (area.width - iconSize) / 2, y, iconSize, iconSize, MASK_SECONDARY_LEVEL);
  }
  y += iconBlock;

  const auto centred = [&](const int fontId, const int top, const int lineH, const char* text,
                           const EpdFontFamily::Style style, const bool gray) {
    const std::string shown = renderer.truncatedText(fontId, text, textW, style);
    const int w = renderer.getTextWidth(fontId, shown.c_str(), style);
    const int x = area.x + (area.width - w) / 2;
    const int ty = top + (lineH - renderer.getLineHeight(fontId)) / 2;
    renderer.drawText(fontId, x, ty, shown.c_str(), true, style);
    if (gray) renderer.tintGray(x, ty, w, renderer.getLineHeight(fontId), GRAY_TEXT_LEVEL);
  };
  centred(UI_12_FONT_ID, y, lineTitle, title, EpdFontFamily::BOLD, false);
  y += lineTitle;
  if (!leadLines.empty()) y += D(renderer, TEXT_GAP);
  for (const auto& line : leadLines) {
    centred(UI_10_FONT_ID, y, lineLead, line.c_str(), EpdFontFamily::REGULAR, false);
    y += lineLead;
  }
  if (!lines.empty()) y += D(renderer, TEXT_GAP);
  for (const auto& line : lines) {
    centred(UI_SMALL_FONT_ID, y, lineBody, line.c_str(), EpdFontFamily::REGULAR, true);
    y += lineBody;
  }
  return y;
}

// Portrait only, as the Library is.
Theme::BookPanelLayout Theme::bookPanelLayout(const GfxRenderer& r) const {
  BookPanelLayout layout;
  const Rect area = UITheme::getContentArea(r);
  const int right = area.x + area.width;
  const int top = UITheme::getMetrics().topPadding + libraryHeaderHeight(r);
  layout.cover = Rect(area.x + D(r, PANEL_PAD), top, D(r, COVER_W), D(r, COVER_H));
  const int coverBottom = layout.cover.y + layout.cover.height;
  const int columnX = layout.cover.x + layout.cover.width + D(r, COLUMN_GAP);
  layout.add = stripActionCell(r);
  int y = top + D(r, OPTIONS_TOP);
  layout.add.height = y - layout.add.y;  // up to the first option
  for (int i = 0; i < BOOK_OPTIONS; ++i) {
    if (i == BOOK_BY_TITLE) y += D(r, OPTION_SPLIT);
    layout.option[i] = Rect(columnX, y, right - columnX, D(r, OPTION_HEIGHT));
    y += D(r, OPTION_HEIGHT);
  }
  const int listY = coverBottom + D(r, LIST_GAP);
  layout.list = Rect(area.x, listY, area.width, area.y + area.height - listY);
  return layout;
}

// JPEG and PNG thumbs cover a box 0.6 x this height wide, so 5/3 of the cover's width makes them at least its size.
int Theme::bookCoverThumbHeight(const GfxRenderer& r) const { return (bookPanelLayout(r).cover.width * 5 + 2) / 3; }

void Theme::drawBookPanel(GfxRenderer& r, const BookPanelSpec& spec, const BookPanelLayout& layout) const {
  if (spec.emptyTitle) {
    drawEmptyState(r, layout.cover, spec.emptyIcon, spec.emptyTitle, spec.emptyBody);
  } else {
    // The art keeps its own shape: fitted into the box, in its middle.
    const Rect& box = layout.cover;
    const auto place = [&box](int w, int h) {
      if (w > box.width) {
        h = h * box.width / w;
        w = box.width;
      }
      if (h > box.height) {
        w = w * box.height / h;
        h = box.height;
      }
      return Rect(box.x + (box.width - w) / 2, box.y + (box.height - h) / 2, w, h);
    };
    Rect shown = box;
    bool drawn = false;
    const ShelfCover* cover = spec.coverPath && r.isGrayFrame() ? shelfCover(r, spec.coverPath) : nullptr;
    HalFile file;
    if (cover) {
      shown = place(cover->logicalWidth, cover->logicalHeight);
      r.drawGrayImage(cover->gray, cover->width, cover->height, shown.x, shown.y, shown.width, shown.height,
                      coverToneLut());
      drawn = true;
    } else if (spec.coverPath && Storage.openFileForRead("LIB", spec.coverPath, file)) {
      Bitmap bitmap(file);
      if (bitmap.parseHeaders() == BmpReaderError::Ok && r.bitmapWidth(bitmap) > 0 && r.bitmapHeight(bitmap) > 0) {
        const Rect art = place(r.bitmapWidth(bitmap), r.bitmapHeight(bitmap));
        drawn = r.drawBitmap(bitmap, art.x, art.y, art.width, art.height);
        if (drawn) {
          r.remapGray(art.x, art.y, art.width, art.height, coverToneLut());
          shown = art;
        }
      }
      file.close();
    }
    if (!drawn) {
      // As the art that audio does not have.
      themeGrayFill(r, box.x, box.y, box.width, box.height, Shade::PLACEHOLDER);
      const int size = D(r, 64);
      drawMaskIcon(r, icon_k_book_open.ink, UI_ICON_SRC, UI_ICON_SRC, true,
                   box.x + (box.width - size) / 2, box.y + (box.height - size) / 2, size, size, true,
                   Shade::SECONDARY);
    }
    r.maskRoundedRectOutsideCorners(shown.x, shown.y, shown.width, shown.height, D(r, COVER_RADIUS));
    inputfeedback::target(r, box);
  }

  stripAction(r, icon_cc_plus);
  const char* const labels[BOOK_OPTIONS] = {
      tr(STR_LIBRARY_TAB_ALL), tr(STR_LIBRARY_TAB_READING), tr(STR_LIBRARY_TAB_UNREAD), tr(STR_LIBRARY_TAB_FINISHED),
      tr(STR_TITLE),           tr(STR_AUTHOR),              tr(STR_LIBRARY_BY_DATE),
  };
  // The texts line up with the plus above them; the chosen ones make room for the dot, which is under its middle.
  const int middle = layout.add.x + layout.add.width / 2;
  const int left = middle - D(r, PLUS_GLYPH_HALF);
  const int dot = D(r, DOT_MEDIUM);
  const int line = D(r, 1);
  for (int i = 0; i < BOOK_OPTIONS; ++i) {
    const Rect& cell = layout.option[i];
    const int centerY = cell.y + cell.height / 2;
    const bool on = i == spec.filter || i == spec.order;
    const int x = on ? middle + dot / 2 + D(r, OPTION_DOT_GAP) : left;
    if (on) r.fillRoundedRect(middle - dot / 2, centerY - dot / 2, dot, dot, dot / 2, Color::Black);
    const std::string label =
        r.truncatedText(UI_TILE_FONT_ID, labels[i], cell.x + cell.width - D(r, 4) - x, EpdFontFamily::BOLD);
    r.drawText(UI_TILE_FONT_ID, x, centerY - r.getLineHeight(UI_TILE_FONT_ID) / 2, label.c_str(), true,
               EpdFontFamily::BOLD);
    inputfeedback::target(r, cell);
  }
  // Between the filters and the orders.
  themeDottedHLine(r, left, layout.option[BOOK_BY_TITLE].y - D(r, OPTION_SPLIT) / 2,
                   layout.list.x + layout.list.width - D(r, PANEL_PAD) - left, line);
  themeDottedHLine(r, layout.list.x, layout.list.y - line, layout.list.width, line);
}
