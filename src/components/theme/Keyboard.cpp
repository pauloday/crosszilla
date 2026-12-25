// Keyboard panel: a grid from edge to edge with a dotted line between the keys, in black and white only. Every row
// fills the whole width, divided by the widthUnits of its keys.
#include <FreeInkUI.h>
#include <GfxRenderer.h>

#include <algorithm>
#include <iterator>

#include "UiFontIds.h"
#include "components/HeaderBackTapTarget.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {

constexpr int PANEL_HEIGHT = 220;                // design px, shared by the rows: 55 each for four, 44 for five
constexpr int TOOL_COLUMNS = 10;                 // the microphone and turn keys are this part of the panel wide
constexpr int LINE = 1;                          // design px, the dotted lines
constexpr int CAP_INSET = 2;                     // design px, from the lines to the black of a pressed key
constexpr int KEY_RADIUS = 8;                    // design px
constexpr int FIELD_BORDER = 2;                  // design px
constexpr int ICON_SIZE = 24;                    // design px
constexpr int UNDERLINE_BELOW = 18;              // design px, from the middle of a key to the end of its underline
constexpr int SPACE_INSET = 14;                  // design px, from the sides of the space key to its bracket
constexpr int SPACE_SIDE = 9;                    // design px, height of the ends of the bracket
constexpr int CHAR_FONT = UI_KEYBOARD_FONT_ID;   // Allo Regular 27 px
constexpr int TEXT_FONT = UI_12_FONT_ID;         // Done, and keys that type more than one character
constexpr int CONTROL_FONT = UI_10_FONT_ID;      // drawn bold

// The part `from` to `to` of the `units` that row `row` of `rows` is divided into. Edges are rounded from one origin, so
// the cells have no gaps and never drift.
Rect cellRect(const Rect& pan, const int row, const int rows, const int from, const int to, const int units) {
  const int left = pan.x + pan.width * from / units;
  const int right = pan.x + pan.width * to / units;
  const int top = pan.y + pan.height * row / rows;
  const int bottom = pan.y + pan.height * (row + 1) / rows;
  return Rect(left, top, right - left, bottom - top);
}

int rowUnits(const fui::KeyboardRow& row) {
  int units = 0;
  for (uint8_t k = 0; k < row.count; ++k) units += std::max<int>(1, row.keys[k].widthUnits);
  return units;
}

// The key that gives up room for the microphone and turn keys: space, or the widest where there is none.
int keyBesideTools(const fui::KeyboardRow& row) {
  int widest = 0;
  for (int k = 0; k < row.count; ++k) {
    if (row.keys[k].kind == fui::KeyKind::Space) return k;
    if (row.keys[k].widthUnits > row.keys[widest].widthUnits) widest = k;
  }
  return widest;
}

// Where the microphone and turn keys are: the first one of two at the left of `key`, the last at its right.
struct ToolCells {
  Rect tool[2];
  Rect key;
};

ToolCells splitForTools(const Rect& pan, const Rect& key, const int count) {
  ToolCells cells;
  cells.key = key;
  const int width = pan.width / TOOL_COLUMNS;
  if (count > 1) {
    cells.tool[0] = Rect(key.x, key.y, width, key.height);
    cells.key.x += width;
    cells.key.width -= width;
  }
  if (count > 0) {
    cells.key.width -= width;
    cells.tool[count - 1] = Rect(cells.key.x + cells.key.width, key.y, width, key.height);
  }
  return cells;
}

// The cell without the lines at its top and left.
Rect insideLines(const GfxRenderer& r, const Rect& cell) {
  const int line = designToLogical(r, LINE);
  return Rect(cell.x + line, cell.y + line, cell.width - line, cell.height - line);
}

void drawLabel(const GfxRenderer& r, const Rect& rc, const char* text, const int font, const bool black,
               const bool bold) {
  if (!text || !*text) return;
  const EpdFontFamily::Style style = bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
  const int x = rc.x + (rc.width - r.getTextWidth(font, text, style)) / 2;
  const int y = rc.y + (rc.height - r.getLineHeight(font)) / 2;
  r.drawText(font, x, y, text, black, style);
}

void drawGlyph(const GfxRenderer& r, const Rect& rc, const MaskArt& art, const bool black) {
  const int size = designToLogical(r, ICON_SIZE);
  drawMaskArt(r, art, UI_ICON_SRC, rc.x + (rc.width - size) / 2, rc.y + (rc.height - size) / 2, size, black);
}

// A line with its ends turned up.
void drawSpaceBracket(const GfxRenderer& r, const Rect& rc, const bool black) {
  const int line = designToLogical(r, DOT_SMALL);
  const int side = designToLogical(r, SPACE_SIDE);
  const int inset = designToLogical(r, SPACE_INSET);
  const int width = rc.width - 2 * inset;
  if (width <= 2 * line) return;
  const int x = rc.x + inset;
  const int bottom = rc.y + rc.height / 2 + side;
  r.fillRect(x, bottom - line, width, line, black);
  r.fillRect(x, bottom - side, line, side, black);
  r.fillRect(x + width - line, bottom - side, line, side, black);
}

// What a key shows.
struct Face {
  const char* label = nullptr;
  const MaskArt* glyph = nullptr;
  int font = CHAR_FONT;
  bool bold = false;
  bool space = false;
  bool underlined = false;  // Done, and shift, 123 and the microphone while they are on
};

bool isOneCharacter(const char* text) {
  int characters = 0;
  for (; *text; ++text) characters += (static_cast<uint8_t>(*text) & 0xC0) != 0x80;
  return characters <= 1;
}

Face faceFor(const fui::KeyboardKey& key, const Theme::KeyboardDrawSpec& spec) {
  Face face;
  face.label = key.label;
  const auto control = [&face](const char* label) {
    if (label) face.label = label;
    face.font = CONTROL_FONT;
    face.bold = true;
  };
  switch (key.kind) {
    case fui::KeyKind::Ok:
      control(spec.okLabel);
      face.font = TEXT_FONT;
      face.underlined = true;
      break;
    case fui::KeyKind::Shift:
      control(nullptr);
      face.glyph = key.label ? nullptr : &icon_k_shift;
      face.underlined = spec.shiftActive;
      break;
    case fui::KeyKind::Delete:
      face.glyph = &icon_k_backspace;
      break;
    case fui::KeyKind::Mode:
      control(spec.modeLabel);
      face.underlined = spec.modeActive;
      break;
    case fui::KeyKind::Lang:
      control(spec.langLabel);
      break;
    case fui::KeyKind::Space:
      face.space = true;
      break;
    default:
      if (key.value == Theme::KEYBOARD_LEFT) {
        face.glyph = &icon_k_cursor_left;
      } else if (key.value == Theme::KEYBOARD_RIGHT) {
        face.glyph = &icon_k_cursor_right;
      } else if (key.label && !isOneCharacter(key.label)) {
        face.font = TEXT_FONT;
      }
      break;
  }
  return face;
}

// Black on white, or white on a black cap for a key that is pressed or selected.
void drawFace(const GfxRenderer& r, const Rect& cell, const bool ink, Face face) {
  const Rect rc = insideLines(r, cell);
  if (ink) {
    const int inset = designToLogical(r, CAP_INSET);
    r.fillRoundedRect(rc.x + inset, rc.y + inset, rc.width - 2 * inset, rc.height - 2 * inset,
                      designToLogical(r, KEY_RADIUS), Color::Black);
  }
  int width = designToLogical(r, ICON_SIZE);
  if (face.space) {
    drawSpaceBracket(r, rc, !ink);
  } else if (face.glyph) {
    drawGlyph(r, rc, *face.glyph, !ink);
  } else if (face.label) {
    const EpdFontFamily::Style style = face.bold ? EpdFontFamily::BOLD : EpdFontFamily::REGULAR;
    width = r.getTextWidth(face.font, face.label, style);
    if (face.font == TEXT_FONT && width > rc.width - 2 * designToLogical(r, CAP_INSET)) {
      face.font = CONTROL_FONT;  // a long translation
      width = r.getTextWidth(face.font, face.label, style);
    }
    drawLabel(r, rc, face.label, face.font, !ink, face.bold);
  }
  if (face.underlined && !ink) {
    themeUnderline(r, Rect(rc.x, rc.y, rc.width, rc.height / 2 + designToLogical(r, UNDERLINE_BELOW)), width);
  }
}

const MaskArt& toolGlyph(const Theme::KeyboardToolIcon icon) {
  switch (icon) {
    case Theme::KeyboardToolIcon::Landscape:
      return icon_k_landscape;
    case Theme::KeyboardToolIcon::Portrait:
      return icon_k_portrait;
    case Theme::KeyboardToolIcon::Microphone:
      break;
  }
  return icon_k_microphone;
}

void addHit(fui::InteractionSink& sink, const Rect& rc, const int overflow, const int16_t value, const bool enabled,
            const uint16_t action, const uint16_t inputMask) {
  fui::Interaction hit;
  hit.rect = fui::Rect{static_cast<int16_t>(rc.x), static_cast<int16_t>(rc.y), static_cast<int16_t>(rc.width),
                       static_cast<int16_t>(rc.height + overflow)};
  hit.action = action;
  hit.value = value;
  hit.inputMask = inputMask;
  hit.state = enabled ? fui::StateNormal : fui::StateDisabled;
  sink.addInteraction(hit);
}

}  // namespace

int Theme::keyboardPanelHeight(const GfxRenderer& renderer) const { return designToLogical(renderer, PANEL_HEIGHT); }

void Theme::drawKeyboard(const GfxRenderer& renderer, const fui::Rect& panel, const KeyboardDrawSpec& spec,
                         fui::InteractionSink& interactions) const {
  if (!spec.layout || !spec.layout->rows || spec.layout->rowCount == 0) return;

  const Rect pan(panel.x, panel.y, panel.width, panel.height);
  const int rows = spec.layout->rowCount;
  const int line = designToLogical(renderer, LINE);

  int flatIndex = 0;
  for (int row = 0; row < rows; ++row) {
    const fui::KeyboardRow& keyRow = spec.layout->rows[row];
    const bool last = row == rows - 1;
    const int overflow = last ? spec.bottomHitOverflow : 0;
    const int units = rowUnits(keyRow);
    const int splitKey = last && spec.toolCount > 0 ? keyBesideTools(keyRow) : -1;
    if (!spec.onlyRedraw) themeDottedHLine(renderer, pan.x, pan.y + pan.height * row / rows, pan.width, line);
    int unit = 0;
    for (int k = 0; k < keyRow.count; ++k, ++flatIndex) {
      const fui::KeyboardKey& key = keyRow.keys[k];
      const int span = std::max<int>(1, key.widthUnits);
      Rect rc = cellRect(pan, row, rows, unit, unit + span, units);
      unit += span;
      if (k == splitKey) {
        const ToolCells cells = splitForTools(pan, rc, spec.toolCount);
        for (int i = 0; i < spec.toolCount && !spec.onlyRedraw; ++i) {
          const KeyboardTool& tool = spec.tools[i];
          const Rect& cell = cells.tool[i];
          if (cell.x > pan.x) themeDottedVLine(renderer, cell.x, cell.y, cell.height, line);
          if (spec.mainTouchable)
            addHit(interactions, cell, overflow, tool.value, true, spec.keyAction, spec.inputMask);
          Face face;
          face.glyph = &toolGlyph(tool.icon);
          face.underlined = tool.on;
          drawFace(renderer, cell, false, face);
        }
        rc = cells.key;
      }
      if (spec.onlyRedraw) {
        if (std::find(std::begin(spec.redraw), std::end(spec.redraw), key.value) == std::end(spec.redraw)) continue;
        const Rect inside = insideLines(renderer, rc);
        renderer.fillRect(inside.x, inside.y, inside.width, inside.height, false);
        drawFace(renderer, rc, key.value == spec.flashValue, faceFor(key, spec));
        continue;
      }
      if (rc.x > pan.x) themeDottedVLine(renderer, rc.x, rc.y, rc.height, line);
      if (key.kind == fui::KeyKind::Disabled) continue;

      // Hit first: stateFor() only reports hits already registered this frame.
      if (spec.mainTouchable)
        addHit(interactions, rc, overflow, key.value, key.enabled, spec.keyAction, spec.inputMask);
      const fui::State state = interactions.stateFor(spec.keyAction, key.value, fui::StateNormal);
      const bool ink = spec.selectedIndex == flatIndex || (spec.hasInkValue && key.value == spec.inkValue) ||
                       fui::hasState(state, fui::StateActive) || key.value == spec.flashValue;
      drawFace(renderer, rc, ink, faceFor(key, spec));
    }
  }

  if (spec.onlyRedraw) return;

  // Variant row: one row above the panel, shared by all variants.
  if (spec.accent && spec.accent->rows && spec.accent->rowCount > 0) {
    const fui::KeyboardRow& accentRow = spec.accent->rows[0];
    const int height = pan.height / rows;
    const Rect accentRect(pan.x, pan.y - height, pan.width, height);
    renderer.fillRect(accentRect.x, accentRect.y, accentRect.width, accentRect.height, false);
    themeDottedHLine(renderer, accentRect.x, accentRect.y, accentRect.width, line);
    for (int k = 0; k < accentRow.count; ++k) {
      const fui::KeyboardKey& key = accentRow.keys[k];
      const Rect rc = cellRect(accentRect, 0, 1, k, k + 1, accentRow.count);
      if (k > 0) themeDottedVLine(renderer, rc.x, rc.y, rc.height, line);
      addHit(interactions, rc, 0, key.value, key.enabled, spec.keyAction, spec.inputMask);
      const fui::State state = interactions.stateFor(spec.keyAction, key.value, fui::StateNormal);
      Face face;
      face.label = key.label;
      drawFace(renderer, rc, spec.accentSelectedIndex == k || fui::hasState(state, fui::StateActive), face);
    }
  }
}

// Figma "Rename file" field: a 2 design px ink border, 8 radius, paper inside. The caller passes the box.
void Theme::drawTextField(const GfxRenderer& renderer, const Rect rect, const int /*textWidth*/,
                          const bool /*cursorMode*/, const int /*contentStartX*/, const int /*contentWidth*/) const {
  const int radius = designToLogical(renderer, KEY_RADIUS);
  const int border = designToLogical(renderer, FIELD_BORDER);
  renderer.fillRoundedRect(rect.x, rect.y, rect.width, rect.height, radius, Color::Black);
  renderer.fillRoundedRect(rect.x + border, rect.y + border, rect.width - 2 * border, rect.height - 2 * border,
                           radius - border, Color::White);
}

// The 24 px clear icon, centred in its 40 design px button.
void Theme::drawTextFieldClear(const GfxRenderer& renderer, const Rect button) const {
  const int icon = designToLogical(renderer, 24);
  drawMaskArt(renderer, icon_k_clear, UI_ICON_SRC, button.x + (button.width - icon) / 2,
              button.y + (button.height - icon) / 2, icon, true);
  inputfeedback::target(renderer, button);
}

// The header's back arrow, on its own beside the field.
void Theme::drawKeyboardBack(const GfxRenderer& renderer, const Rect box) const {
  const int icon = designToLogical(renderer, 24);
  drawMaskArt(renderer, icon_k_back, UI_ICON_SRC, box.x + (box.width - icon) / 2, box.y + (box.height - icon) / 2, icon,
              true);
  HeaderBackTapTarget::set(box.x, box.y, box.width, box.height);
  inputfeedback::target(renderer, box);
}

// Allo Regular 14, centred in the band above the keys.
void Theme::drawKeyboardHint(const GfxRenderer& renderer, const Rect band, const char* text) const {
  const int font = UI_SMALL_FONT_ID;
  const std::string line = renderer.truncatedText(font, text, band.width - 2 * designToLogical(renderer, 16));
  const int w = renderer.getTextWidth(font, line.c_str());
  const int x = band.x + (band.width - w) / 2;
  const int y = band.y + (band.height - renderer.getLineHeight(font)) / 2;
  renderer.drawText(font, x, y, line.c_str(), true);
}
