#include "ScreenOffsetActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "components/InputFeedback.h"
#include "components/KaftShade.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/icons/kaftIcons.h"
#include "fontIds.h"
#include "util/ScreenInsets.h"

namespace {
// Panel pixels one tap moves an edge.
constexpr int STEP = 1;

// Figma "Screen offset" (456:71080), design px.
constexpr int PAD = 16;
constexpr int BOX = 40;
constexpr int BUTTON_GAP = 20;  // between the two arrows of an edge
constexpr int CENTRE_PAD_X = 16;
constexpr int CENTRE_PAD_TOP = 16;
constexpr int CENTRE_PAD_BOTTOM = 24;
constexpr int CENTRE_GAP = 16;
constexpr int MOVE_ICON = 96;
constexpr int TITLE_LINE = 24;
constexpr int BODY_LINE = 18;
constexpr int BODY_LINES = 2;
constexpr int TEXT_GAP = 4;
constexpr int READOUT_LINE = 17;
constexpr int ICON = 24;
constexpr int RADIUS = 8;
constexpr auto BOLD = EpdFontFamily::BOLD;

int D(const GfxRenderer& r, const int px) { return designToLogical(r, px); }

enum Edge : uint8_t { Top, Bottom, Left, Right };
enum class Arrow : uint8_t { Up, Down, Left, Right };

// One arrow button: which edge it moves, by how much (+ pushes the edge in), and its icon.
struct Button {
  Rect box;
  Edge edge;
  int8_t direction;
  Arrow arrow;
};

struct Layout {
  Rect area;  // the screen area inside the insets
  Button buttons[8];
  Rect done;
  int moveY, titleY, bodyY, doneY, readoutY;
  int centreX, centreW;
};

Layout layoutFor(const GfxRenderer& r) {
  Layout l;
  l.area = UITheme::getContentArea(r);
  const Rect& a = l.area;
  const int pad = D(r, PAD);
  const int box = D(r, BOX);
  const int half = D(r, BUTTON_GAP) / 2;
  const int cx = a.x + a.width / 2;
  const int topY = a.y + pad;
  const int bottomY = a.y + a.height - pad - box;
  const int midTop = topY + box;
  const int midBottom = bottomY;
  const int midY = (midTop + midBottom) / 2;
  const int leftX = a.x + pad;
  const int rightX = a.x + a.width - pad - box;

  int n = 0;
  const auto add = [&](const int x, const int y, const Edge edge, const int8_t direction, const Arrow arrow) {
    l.buttons[n++] = {Rect(x, y, box, box), edge, direction, arrow};
  };
  // Each pair: the first pushes the edge in (a bigger inset), the second pulls it out.
  add(cx - half - box, topY, Top, +1, Arrow::Down);
  add(cx + half, topY, Top, -1, Arrow::Up);
  add(cx - half - box, bottomY, Bottom, +1, Arrow::Up);
  add(cx + half, bottomY, Bottom, -1, Arrow::Down);
  add(leftX, midY - half - box, Left, +1, Arrow::Right);
  add(leftX, midY + half, Left, -1, Arrow::Left);
  add(rightX, midY - half - box, Right, +1, Arrow::Left);
  add(rightX, midY + half, Right, -1, Arrow::Right);

  l.centreX = leftX + box + D(r, CENTRE_PAD_X);
  l.centreW = rightX - D(r, CENTRE_PAD_X) - l.centreX;
  const int stack =
      D(r, MOVE_ICON + TITLE_LINE + TEXT_GAP + BODY_LINE * BODY_LINES + BOX + 2 * READOUT_LINE) + 3 * D(r, CENTRE_GAP);
  const int top = midTop + D(r, CENTRE_PAD_TOP);
  const int free = midBottom - D(r, CENTRE_PAD_BOTTOM) - top;
  int y = top + (free - stack) / 2;
  l.moveY = y;
  y += D(r, MOVE_ICON + CENTRE_GAP);
  l.titleY = y;
  l.bodyY = y + D(r, TITLE_LINE + TEXT_GAP);
  y += D(r, TITLE_LINE + TEXT_GAP + BODY_LINE * BODY_LINES + CENTRE_GAP);
  l.doneY = y;
  l.done = Rect(l.centreX, y, l.centreW, box);
  y += box + D(r, CENTRE_GAP);
  l.readoutY = y;
  return l;
}

const MaskArt& iconFor(const Arrow arrow) {
  switch (arrow) {
    case Arrow::Up:
      return icon_k_arrowUp;
    case Arrow::Down:
      return icon_k_arrowDown;
    case Arrow::Left:
      return icon_k_arrowLeft;
    case Arrow::Right:
    default:
      return icon_k_arrowRight;
  }
}

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

// Text in the secondary gray when the frame has grays, else ink.
void drawSecondary(const GfxRenderer& r, const int font, const int x, const int y, const char* text,
                   const EpdFontFamily::Style style) {
  r.drawText(font, x, y, text, true, style);
#if CROSSPOINT_GRAY_UI
  if (r.isGrayFrame()) r.tintGray(x, y, r.getTextWidth(font, text, style), r.getLineHeight(font), KaftShade::SECONDARY);
#endif
}

void drawCentred(const GfxRenderer& r, const int font, const Rect& slot, const char* text, const bool secondary,
                 const EpdFontFamily::Style style) {
  const int x = slot.x + (slot.width - r.getTextWidth(font, text, style)) / 2;
  const int y = slot.y + (slot.height - r.getLineHeight(font)) / 2;
  if (secondary) {
    drawSecondary(r, font, x, y, text, style);
  } else {
    r.drawText(font, x, y, text, true, style);
  }
}
}  // namespace

void ScreenOffsetActivity::onEnter() {
  Activity::onEnter();
  enterRevision = screeninsets::revision();
  requestUpdate();
}

void ScreenOffsetActivity::onExit() {
  if (screeninsets::revision() != enterRevision) screeninsets::save();
  Activity::onExit();
}

void ScreenOffsetActivity::loop() {
  using MappedButton = MappedInputManager::Button;
  if (mappedInput.wasReleased(MappedButton::Back) || mappedInput.wasReleased(MappedButton::Confirm)) {
    finish();
    return;
  }

  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return;
  const Layout l = layoutFor(renderer);
  if (contains(l.done, x, y)) {
    haptic_feedback::touchAction();
    finish();
    return;
  }
  for (const Button& b : l.buttons) {
    if (!contains(b.box, x, y)) continue;
    screeninsets::Insets in = screeninsets::current();
    const int delta = b.direction * STEP;
    uint8_t* edge = b.edge == Top ? &in.top : b.edge == Bottom ? &in.bottom : b.edge == Left ? &in.left : &in.right;
    const int next = std::clamp<int>(*edge + delta, 0, CrossPointSettings::MAX_SCREEN_INSET);
    if (next == *edge) return;  // already at the limit
    *edge = static_cast<uint8_t>(next);
    haptic_feedback::touchAction();
    screeninsets::set(in);
    requestUpdate();
    return;
  }
}

void ScreenOffsetActivity::render(RenderLock&&) {
  renderer.clearScreen();

  // Outside the insets the screen is ink: that is the part the case covers.
  {
    const GfxRenderer::PhysicalScope physical(renderer);
    int t = 0, rt = 0, b = 0, lf = 0;
    renderer.getOrientedViewableTRBL(&t, &rt, &b, &lf);
    const int w = renderer.getScreenWidth();
    const int h = renderer.getScreenHeight();
    renderer.fillRect(0, 0, w, t, true);
    renderer.fillRect(0, h - b, w, b, true);
    renderer.fillRect(0, t, lf, h - t - b, true);
    renderer.fillRect(w - rt, t, rt, h - t - b, true);
  }

  const Layout l = layoutFor(renderer);
  const int icon = D(renderer, ICON);
  for (const Button& b : l.buttons) {
    drawMaskArt(renderer, iconFor(b.arrow), KAFT_ICON_SRC, b.box.x + (b.box.width - icon) / 2,
                b.box.y + (b.box.height - icon) / 2, icon, true);
    inputfeedback::target(renderer, b.box);
  }

  const int move = D(renderer, MOVE_ICON);
  drawPackedMask(renderer, icon_k_arrowMove, l.centreX + (l.centreW - move) / 2, l.moveY, move, move,
                 MASK_SECONDARY_LEVEL);

  drawCentred(renderer, UI_12_FONT_ID, Rect(l.centreX, l.titleY, l.centreW, D(renderer, TITLE_LINE)),
              tr(STR_SCREEN_OFFSET), false, BOLD);
  const auto lines = renderer.wrappedText(UI_SMALL_FONT_ID, tr(STR_SCREEN_OFFSET_HINT), l.centreW, BODY_LINES);
  for (size_t i = 0; i < lines.size(); ++i) {
    drawCentred(
        renderer, UI_SMALL_FONT_ID,
        Rect(l.centreX, l.bodyY + static_cast<int>(i) * D(renderer, BODY_LINE), l.centreW, D(renderer, BODY_LINE)),
        lines[i].c_str(), true, EpdFontFamily::REGULAR);
  }

  inputfeedback::target(renderer, l.done);
  renderer.fillRoundedRect(l.done.x, l.done.y, l.done.width, l.done.height, D(renderer, RADIUS), Color::Black);
  const int doneW = renderer.getTextWidth(UI_SMALL_FONT_ID, tr(STR_DONE), BOLD);
  renderer.drawText(UI_SMALL_FONT_ID, l.done.x + (l.done.width - doneW) / 2,
                    l.done.y + (l.done.height - renderer.getLineHeight(UI_SMALL_FONT_ID)) / 2, tr(STR_DONE), false,
                    BOLD);

  const screeninsets::Insets now = screeninsets::current();
  char line[48];
  snprintf(line, sizeof(line), tr(STR_SCREEN_OFFSET_TOP_BOTTOM), now.top, now.bottom);
  drawCentred(renderer, UI_CAPTION_FONT_ID, Rect(l.centreX, l.readoutY, l.centreW, D(renderer, READOUT_LINE)), line,
              true, BOLD);
  snprintf(line, sizeof(line), tr(STR_SCREEN_OFFSET_LEFT_RIGHT), now.left, now.right);
  drawCentred(renderer, UI_CAPTION_FONT_ID,
              Rect(l.centreX, l.readoutY + D(renderer, READOUT_LINE), l.centreW, D(renderer, READOUT_LINE)), line, true,
              BOLD);

  renderer.displayBuffer();
}
