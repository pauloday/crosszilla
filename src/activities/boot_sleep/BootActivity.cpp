#include "BootActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "fontIds.h"
#include "StatusScreen.h"
#include "images/ScreenArt.h"

void BootActivity::onEnter() {
  Activity::onEnter();

  const auto pageHeight = renderer.getScreenHeight();

  renderer.clearScreen();
  drawStatusScreen(renderer, {IconBoot, IconBootW, IconBootH}, {TitleBoot, TitleBootW, TitleBootH}, tr(STR_BOOTING));
  renderer.drawCenteredText(SMALL_FONT_ID, pageHeight - designToLogical(renderer, 34),
                            "Version " CROSSPOINT_VERSION);
  renderer.displayBuffer();
}
