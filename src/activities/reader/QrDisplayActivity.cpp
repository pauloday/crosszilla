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
  auto metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_PAGE_AS_QR), nullptr);

  if (GUI.hasRowList()) {
    // Figma Page as QR 473:19052: the code, 25 px from the sides, centred between the header divider
    // and the bottom of the screen.
    const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
    const int top = safe.y + metrics.topPadding + metrics.headerHeight;
    const int side = designToLogical(renderer, 25);
    const int bottom = safe.y + safe.height;
    QrUtils::drawQrCode(renderer, Rect(safe.x + side, top, safe.width - 2 * side, bottom - top), textPayload);
  } else {
    const int availableWidth = pageWidth - 40;
    const int availableHeight =
        pageHeight - metrics.topPadding - metrics.headerHeight - metrics.verticalSpacing * 2 - 40;
    const int startY = metrics.topPadding + metrics.headerHeight + metrics.verticalSpacing;
    QrUtils::drawQrCode(renderer, Rect(20, startY, availableWidth, availableHeight), textPayload);
  }

  const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);

  renderer.displayBuffer();
}
