#include "CrashActivity.h"

#include <algorithm>

#include <GfxRenderer.h>
#include <HalSystem.h>
#include <I18n.h>

#include "HapticFeedback.h"
#include "activities/boot_sleep/StatusScreen.h"
#include "fontIds.h"
#include "images/ScreenArt.h"

void CrashActivity::onEnter() {
  Activity::onEnter();

  panicMessage = HalSystem::getPanicInfo(false);
  if (panicMessage.empty()) {
    panicMessage = tr(STR_CRASH_NO_REASON);
  }

  requestUpdateAndWait();
}

// To the book list, not to what was open: that may be what crashed.
void CrashActivity::loop() {
  int x = 0;
  int y = 0;
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    activityManager.goToLibrary();
  } else if (mappedInput.wasScreenTapped(x, y)) {
    haptic_feedback::touchAction();
    activityManager.goToLibrary();
  }
}

void CrashActivity::render(RenderLock&&) {
  renderer.clearScreen();

  const auto pageWidth = renderer.getScreenWidth();
  const auto pageHeight = renderer.getScreenHeight();

  // Top area: icon, title, note. Bottom panel: black, with the crash reason.
  // 422 design px down on the 4 Plus; on a shorter screen the panel keeps its
  // height (186 design px) and the top area gives way.
  const int panelTop = std::min(designToLogical(renderer, 422), pageHeight - designToLogical(renderer, 186));
  drawStatusScreen(renderer, {IconError, IconErrorW, IconErrorH}, {TitleCrash, TitleCrashW, TitleCrashH},
                   tr(STR_CRASH_REPORT_SAVED), panelTop);

  const int pad = designToLogical(renderer, 32);
  const int textWidth = pageWidth - 2 * pad;
  renderer.fillRect(0, panelTop, pageWidth, pageHeight - panelTop, true);
  renderer.drawText(UI_12_FONT_ID, pad, panelTop + pad, tr(STR_CRASH_REASON), false);

  const int lineHeight = renderer.getLineHeight(UI_10_FONT_ID);
  int y = panelTop + designToLogical(renderer, 66);
  for (const auto& line : renderer.wrappedText(UI_10_FONT_ID, panicMessage.c_str(), textWidth, 5)) {
    renderer.drawText(UI_10_FONT_ID, pad, y, line.c_str(), false);
    y += lineHeight;
  }

  renderer.displayBuffer();
}
