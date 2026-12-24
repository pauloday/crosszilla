#include "StatusMessage.h"

#include <GfxRenderer.h>

#include <string>

#include "UiFontIds.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "fontIds.h"

namespace {
constexpr int MESSAGE_GAP = 8;  // design px between title and body
constexpr int SIDE_PAD = 16;
// Logical px below the bar where BaseTheme::drawProgressBar draws its percent label.
constexpr int BAR_LABEL_OFFSET = 15;
constexpr int BAND = 56;  // button 40 + 16 below it
constexpr int BODY_LINES = 4;
constexpr int TITLE_LINES = 2;

int lineCount(const GfxRenderer& renderer, int fontId, const char* text, int width, int maxLines,
              EpdFontFamily::Style style) {
  if (!text || *text == '\0') return 0;
  if (renderer.getTextWidth(fontId, text, style) <= width) return 1;
  return static_cast<int>(renderer.wrappedText(fontId, text, width, maxLines, style).size());
}
}  // namespace

Rect statusMessageArea(const GfxRenderer& renderer, const bool withButton, const bool withHeader) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, false, false);
  const int top = withHeader ? metrics.topPadding + metrics.headerHeight : safe.y;
  const int bottom = withButton ? statusButtonRect(renderer).y : safe.y + safe.height;
  return Rect{safe.x, top, safe.width, bottom - top};
}

Rect statusButtonRect(const GfxRenderer& renderer) {
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, false, false);
  const int band = designToLogical(renderer, BAND);
  const int pad = designToLogical(renderer, SIDE_PAD);
  return Rect{safe.x + pad, safe.y + safe.height - band, safe.width - 2 * pad, band - pad};
}

void drawStatusButton(GfxRenderer& renderer, const char* label) {
  GUI.drawStrongButton(renderer, statusButtonRect(renderer), label);
}

void drawMessageScreen(GfxRenderer& renderer, const MessageIcon icon, const char* title, const char* body,
                       const char* buttonLabel, const bool withHeader) {
  drawStatusMessage(renderer, statusMessageArea(renderer, buttonLabel != nullptr, withHeader), title, body, 0, icon);
  if (buttonLabel) drawStatusButton(renderer, buttonLabel);
}

int drawStatusMessage(GfxRenderer& renderer, const Rect& area, const char* title, const char* body,
                      const int reserveBelow, const MessageIcon icon) {
  if (icon != MessageIcon::None && UITheme::getInstance().isKaft()) {
    return GUI.drawEmptyState(renderer, area, icon, title ? title : "", body, nullptr, reserveBelow);
  }
  const int pad = designToLogical(renderer, SIDE_PAD);
  const int gap = designToLogical(renderer, MESSAGE_GAP);
  const int width = area.width - 2 * pad;
  const int titleLh = renderer.getLineHeight(UI_HEADING_FONT_ID);
  const int bodyLh = renderer.getLineHeight(UI_10_FONT_ID);

  const int titleLines = lineCount(renderer, UI_HEADING_FONT_ID, title, width, TITLE_LINES, EpdFontFamily::BOLD);
  const int bodyLines = lineCount(renderer, UI_10_FONT_ID, body, width, BODY_LINES, EpdFontFamily::REGULAR);
  const int titleH = titleLines * titleLh;
  const int bodyH = bodyLines * bodyLh;
  const int textH = titleH + (titleLines && bodyLines ? gap : 0) + bodyH;

  const int blockH = textH + reserveBelow;
  int y = area.y + (area.height - blockH) / 2;
  if (y < area.y) y = area.y;

  if (titleLines) {
    UITheme::drawCenteredWrappedText(renderer, Rect{area.x + pad, y, width, titleH}, UI_HEADING_FONT_ID, title,
                                     TITLE_LINES, true, EpdFontFamily::BOLD, UITheme::TextVerticalAlignment::TOP);
    y += titleH + (bodyLines ? gap : 0);
  }
  if (bodyLines) {
    UITheme::drawCenteredWrappedText(renderer, Rect{area.x + pad, y, width, bodyH}, UI_10_FONT_ID, body, BODY_LINES,
                                     true, EpdFontFamily::REGULAR, UITheme::TextVerticalAlignment::TOP);
    y += bodyH;
  }
  return y;
}

int statusProgressReserve(const GfxRenderer& renderer) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  // Gap above the bar, the bar, and the percent label the bar draws under itself.
  return designToLogical(renderer, SIDE_PAD) + metrics.progressBarHeight + renderer.getLineHeight(UI_10_FONT_ID) +
         BAR_LABEL_OFFSET;
}

StatusConfirm statusConfirmInput(const GfxRenderer& renderer, MappedInputManager& input) {
  if (input.wasPressed(MappedInputManager::Button::Back)) return StatusConfirm::Cancel;
  if (input.wasPressed(MappedInputManager::Button::Confirm)) return StatusConfirm::Confirm;
  int x = 0;
  int y = 0;
  if (!input.wasScreenTapped(x, y)) return StatusConfirm::None;
  const Rect button = statusButtonRect(renderer);
  if (x < button.x || x >= button.x + button.width || y < button.y || y >= button.y + button.height) {
    return StatusConfirm::None;
  }
  haptic_feedback::touchAction();
  return StatusConfirm::Confirm;
}

void drawStatusProgress(GfxRenderer& renderer, const Rect& area, const int y, const int percent) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const int pad = designToLogical(renderer, SIDE_PAD);
  GUI.drawProgressBar(renderer, Rect{area.x + pad, y + pad, area.width - 2 * pad, metrics.progressBarHeight}, percent,
                      100);
}
