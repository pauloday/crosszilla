#include "QrDisplayActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "util/QrUtils.h"

void QrDisplayActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

void QrDisplayActivity::onExit() { Activity::onExit(); }

void QrDisplayActivity::loop() {
  int x = 0;
  int y = 0;
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
      mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    finish();
    return;
  }
  if (mappedInput.wasScreenTapped(x, y)) {
    haptic_feedback::touchAction();
    finish();
    return;
  }
}

void QrDisplayActivity::render(RenderLock&&) {
  renderer.clearScreen();
  auto metrics = UITheme::getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_PAGE_AS_QR), nullptr);

  // Figma Page as QR 473:19052: the code, 25 px from the sides, centred between the header divider
  // and the bottom of the screen.
  const Rect safe = UITheme::getContentArea(renderer);
  const int top = safe.y + metrics.topPadding + metrics.headerHeight;
  const int side = designToLogical(renderer, 25);
  const int bottom = safe.y + safe.height;
  QrUtils::drawQrCode(renderer, Rect(safe.x + side, top, safe.width - 2 * side, bottom - top), textPayload);

  renderer.displayBuffer();
}
