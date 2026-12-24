#include "TapTargetsActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "ReaderUtils.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/icons/kaftIcons.h"
#include "fontIds.h"

namespace {
using ReaderUtils::TapZone;

// Figma "Tap targets" frame, in design px (designToLogical).
constexpr int CARD_COLUMNS = 2;
constexpr int CARD_COUNT = CrossPointSettings::TAP_TARGETS_COUNT;
constexpr int GRID_PADDING = 32;
constexpr int GRID_GAP = 16;
constexpr int CARD_BORDER = 2;
constexpr int CARD_RADIUS = 8;
constexpr int CARD_PADDING = 8;
constexpr int ZONE_GAP = 8;
constexpr int DIVIDER = 2;
constexpr int FOCUS_OFFSET = 4;
constexpr int ICON = 24;
constexpr int MENU_ROW_PADDING = 16;
constexpr int CARD_CAPTION_GAP = 8;  // card to caption, Figma gap
constexpr int CAPTION_LINES = 2;     // long names wrap onto a second line
constexpr int CAPTION_MAX = 48;

struct Box {
  int x, y, w, h;
};

struct ZoneBox {
  TapZone zone;
  Box box;
};

// One card's zones and ink lines, laid out in logical units. Max 5 zones
// (middle-menu card) and 4 lines; fixed arrays, no heap.
struct CardParts {
  ZoneBox zones[5];
  int zoneCount = 0;
  Box lines[4];
  int lineCount = 0;
};

void addZone(CardParts& p, TapZone zone, Box box) { p.zones[p.zoneCount++] = {zone, box}; }
void addLine(CardParts& p, Box box) { p.lines[p.lineCount++] = box; }

// Zones sit `gap` away from each divider on both sides, as in the Figma
// frame: zone | gap | line | gap | zone.

// Splits a band into a left and a right zone, with a vertical line between.
void splitColumns(CardParts& p, const Box band, const int gap, const int line, const TapZone left,
                  const TapZone right) {
  const int sep = 2 * gap + line;
  const int leftW = (band.w - sep) / 2;
  const int rightX = band.x + leftW + sep;
  addZone(p, left, {band.x, band.y, leftW, band.h});
  addZone(p, right, {rightX, band.y, band.x + band.w - rightX, band.h});
  addLine(p, {band.x + leftW + gap, band.y, line, band.h});
}

void layoutCard(const int layout, const Box in, const int gap, const int line, const int menuH, CardParts& p) {
  p = CardParts{};
  const int sep = 2 * gap + line;
  switch (layout) {
    case CrossPointSettings::TAP_TARGETS_ROWS: {
      const int rowH = (in.h - 2 * sep) / 3;
      const int y2 = in.y + rowH + sep;
      const int y3 = y2 + rowH + sep;
      addZone(p, TapZone::Prev, {in.x, in.y, in.w, rowH});
      addZone(p, TapZone::Menu, {in.x, y2, in.w, rowH});
      addZone(p, TapZone::Next, {in.x, y3, in.w, in.y + in.h - y3});
      addLine(p, {in.x, y2 - gap - line, in.w, line});
      addLine(p, {in.x, y3 - gap - line, in.w, line});
      break;
    }
    case CrossPointSettings::TAP_TARGETS_MENU_TOP: {
      const int y2 = in.y + menuH + sep;
      addZone(p, TapZone::Menu, {in.x, in.y, in.w, menuH});
      addLine(p, {in.x, y2 - gap - line, in.w, line});
      splitColumns(p, {in.x, y2, in.w, in.y + in.h - y2}, gap, line, TapZone::Prev, TapZone::Next);
      break;
    }
    case CrossPointSettings::TAP_TARGETS_MENU_MIDDLE: {
      const int rowH = (in.h - 2 * sep) / 3;
      const int y2 = in.y + rowH + sep;
      const int y3 = y2 + rowH + sep;
      splitColumns(p, {in.x, in.y, in.w, rowH}, gap, line, TapZone::Prev, TapZone::Next);
      addLine(p, {in.x, y2 - gap - line, in.w, line});
      addZone(p, TapZone::Menu, {in.x, y2, in.w, rowH});
      addLine(p, {in.x, y3 - gap - line, in.w, line});
      splitColumns(p, {in.x, y3, in.w, in.y + in.h - y3}, gap, line, TapZone::Prev, TapZone::Next);
      break;
    }
    case CrossPointSettings::TAP_TARGETS_COLUMNS:
    default: {
      const int colW = (in.w - 2 * sep) / 3;
      const int x2 = in.x + colW + sep;
      const int x3 = x2 + colW + sep;
      addZone(p, TapZone::Prev, {in.x, in.y, colW, in.h});
      addZone(p, TapZone::Menu, {x2, in.y, colW, in.h});
      addZone(p, TapZone::Next, {x3, in.y, in.x + in.w - x3, in.h});
      addLine(p, {x2 - gap - line, in.y, line, in.h});
      addLine(p, {x3 - gap - line, in.y, line, in.h});
      break;
    }
  }
}

const MaskArt& iconFor(const TapZone zone) {
  switch (zone) {
    case TapZone::Prev:
      return icon_k_arrowLeft;
    case TapZone::Next:
      return icon_k_arrowRight;
    case TapZone::Menu:
    default:
      return icon_k_menu;
  }
}

// Card rectangles, row-major, for the current screen size. Each row leaves
// room for its caption below the card.
void cardBoxes(const GfxRenderer& renderer, Box out[CARD_COUNT]) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pad = designToLogical(renderer, GRID_PADDING);
  const int gap = designToLogical(renderer, GRID_GAP);
  const int screenW = renderer.getScreenWidth();
  const int top = metrics.topPadding + metrics.headerHeight + pad;
  const int bottom = renderer.getScreenHeight() - metrics.buttonHintsHeight - pad;
  const int availH = bottom - top;

  const int captionH = CAPTION_LINES * renderer.getLineHeight(UI_10_FONT_ID);
  const int rowExtra = designToLogical(renderer, CARD_CAPTION_GAP) + captionH;

  const int cardW = (screenW - 2 * pad - gap) / CARD_COLUMNS;
  // Keep the 2:3 card shape unless the screen is too short for two of them.
  const int cardH = std::min(cardW * 3 / 2, (availH - gap) / 2 - rowExtra);
  const int gridW = 2 * cardW + gap;
  const int gridX = (screenW - gridW) / 2;
  const int gridY = top;

  for (int i = 0; i < CARD_COUNT; ++i) {
    const int row = i / CARD_COLUMNS;
    const int col = i % CARD_COLUMNS;
    out[i] = {gridX + col * (cardW + gap), gridY + row * (cardH + rowExtra + gap), cardW, cardH};
  }
}

bool contains(const Box& b, const int x, const int y) { return x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h; }

// One design px is two panel px (designToLogical). Strokes and radii are drawn
// in panel px: through logical units the 2 px border rounds to 5 panel px.
constexpr int PANEL_PX = 2;

// Draws a logical-unit line in panel px, `PANEL_PX * DIVIDER` thick across it.
void drawDivider(const GfxRenderer& renderer, const Box& l, const bool ink) {
  int x = l.x, y = l.y, w = l.w, h = l.h;
  renderer.physicalRect(x, y, w, h);
  const int thick = PANEL_PX * DIVIDER;
  if (w < h) {
    x += (w - thick) / 2;
    w = thick;
  } else {
    y += (h - thick) / 2;
    h = thick;
  }
  const GfxRenderer::PhysicalScope physical(renderer);
  renderer.fillRect(x, y, w, h, ink);
}

const char* captionFor(const int layout) {
  switch (layout) {
    case CrossPointSettings::TAP_TARGETS_ROWS:
      return tr(STR_TAP_TARGETS_ROWS);
    case CrossPointSettings::TAP_TARGETS_MENU_TOP:
      return tr(STR_TAP_TARGETS_MENU_TOP);
    case CrossPointSettings::TAP_TARGETS_MENU_MIDDLE:
      return tr(STR_TAP_TARGETS_MENU_MIDDLE);
    case CrossPointSettings::TAP_TARGETS_COLUMNS:
    default:
      return tr(STR_TAP_TARGETS_COLUMNS);
  }
}

// Caption centred under the card, SemiBold 15 like the Figma labels. A name
// too wide for the card wraps at the last space that keeps line one inside it.
void drawCaption(const GfxRenderer& renderer, const Box card, const char* label) {
  const int font = UI_10_FONT_ID;
  const auto style = EpdFontFamily::BOLD;
  const int lh = renderer.getLineHeight(font);
  const int top = card.y + card.h + designToLogical(renderer, CARD_CAPTION_GAP);
  const int fullW = renderer.getTextWidth(font, label, style);
  if (fullW <= card.w) {
    renderer.drawText(font, card.x + (card.w - fullW) / 2, top, label, true, style);
    return;
  }

  int split = -1;
  char first[CAPTION_MAX];
  for (int i = 0; label[i] != '\0' && i < CAPTION_MAX - 1; ++i) {
    if (label[i] != ' ') continue;
    for (int k = 0; k < i; ++k) first[k] = label[k];
    first[i] = '\0';
    if (renderer.getTextWidth(font, first, style) <= card.w) split = i;
  }
  if (split < 0) {
    renderer.drawText(font, card.x, top, label, true, style);
    return;
  }
  for (int k = 0; k < split; ++k) first[k] = label[k];
  first[split] = '\0';
  const char* second = label + split + 1;
  renderer.drawText(font, card.x + (card.w - renderer.getTextWidth(font, first, style)) / 2, top, first, true, style);
  renderer.drawText(font, card.x + (card.w - renderer.getTextWidth(font, second, style)) / 2, top + lh, second, true,
                    style);
}

void drawCard(const GfxRenderer& renderer, const Box card, const int layout, const bool selected, const bool focused) {
  const int gap = designToLogical(renderer, ZONE_GAP);
  const int line = designToLogical(renderer, DIVIDER);
  const int icon = designToLogical(renderer, ICON);
  const int menuH = icon + 2 * designToLogical(renderer, MENU_ROW_PADDING);

  {
    int x = card.x, y = card.y, w = card.w, h = card.h;
    renderer.physicalRect(x, y, w, h);
    const int border = PANEL_PX * CARD_BORDER;
    const int radius = PANEL_PX * CARD_RADIUS;
    const GfxRenderer::PhysicalScope physical(renderer);
    if (selected) renderer.fillRoundedRect(x, y, w, h, radius, Color::Black);
    renderer.drawRoundedRect(x, y, w, h, border, radius, true);
    if (focused) {
      const int off = PANEL_PX * FOCUS_OFFSET;
      renderer.drawRoundedRect(x - off, y - off, w + 2 * off, h + 2 * off, border, radius + off, true);
    }
  }

  // Dividers and icons are ink on paper, paper on the selected ink fill.
  const bool ink = !selected;
  const int inset = designToLogical(renderer, CARD_BORDER + CARD_PADDING);
  const Box inner{card.x + inset, card.y + inset, card.w - 2 * inset, card.h - 2 * inset};

  CardParts parts;
  layoutCard(layout, inner, gap, line, menuH, parts);
  for (int i = 0; i < parts.lineCount; ++i) drawDivider(renderer, parts.lines[i], ink);
  for (int i = 0; i < parts.zoneCount; ++i) {
    const Box& z = parts.zones[i].box;
    drawMaskArt(renderer, iconFor(parts.zones[i].zone), KAFT_ICON_SRC, z.x + (z.w - icon) / 2, z.y + (z.h - icon) / 2,
                icon, ink);
  }
}
}  // namespace

void TapTargetsActivity::onEnter() {
  Activity::onEnter();
  focus = SETTINGS.tapTargets < CARD_COUNT ? SETTINGS.tapTargets : 0;
  requestUpdate();
}

void TapTargetsActivity::select(const uint8_t index) {
  focus = index;
  SETTINGS.tapTargets = index;
  SETTINGS.saveToFile();
  requestUpdate();
}

void TapTargetsActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
    return;
  }

  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    Box cards[CARD_COUNT];
    cardBoxes(renderer, cards);
    for (int i = 0; i < CARD_COUNT; ++i) {
      if (contains(cards[i], x, y)) {
        haptic_feedback::touchAction();
        select(static_cast<uint8_t>(i));
        return;
      }
    }
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    select(focus);
    return;
  }

  const int row = focus / CARD_COLUMNS;
  const int col = focus % CARD_COLUMNS;
  int next = focus;
  if (mappedInput.wasReleased(MappedInputManager::Button::Left)) {
    next = row * CARD_COLUMNS;
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Right)) {
    next = row * CARD_COLUMNS + (CARD_COLUMNS - 1);
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Up)) {
    next = col;
  } else if (mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    next = (CARD_COUNT / CARD_COLUMNS - 1) * CARD_COLUMNS + col;
  }
  if (next != focus) {
    focus = static_cast<uint8_t>(next);
    requestUpdate();
  }
}

void TapTargetsActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                 tr(STR_TAP_TARGETS));

  Box cards[CARD_COUNT];
  cardBoxes(renderer, cards);
  for (int i = 0; i < CARD_COUNT; ++i) {
    // The focus ring only shows once the buttons move away from the selected card.
    drawCard(renderer, cards[i], i, i == SETTINGS.tapTargets, i == focus && focus != SETTINGS.tapTargets);
    drawCaption(renderer, cards[i], captionFor(i));
    inputfeedback::target(renderer, Rect(cards[i].x, cards[i].y, cards[i].w, cards[i].h));
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_SELECT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  renderer.displayBuffer();
}
