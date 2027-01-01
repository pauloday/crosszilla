#include "WritingActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/ActivityManager.h"
#include "components/HeaderBackTapTarget.h"
#include "components/InputFeedback.h"
#include "components/MaskIcon.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "fontIds.h"

namespace {
// Design px, as the search line and the list of the wiki's home screen.
constexpr int CONTENT_TOP = 113;
constexpr int TITLE_TOP = 57;
constexpr int TITLE_HEIGHT = 48;
constexpr int BACK_BOX = 48;
constexpr int BACK_ICON = 24;
constexpr int CLOCK = 62;
}  // namespace

const char* WritingActivity::doneLabel() const { return tr(STR_SEND); }

Rect WritingActivity::contentArea() const {
  const Rect content = UITheme::getContentArea(renderer);
  // Sideways there is no room for more than the keys and what is typed.
  const int top = inLandscape() ? content.y : designToLogical(renderer, CONTENT_TOP);
  const int bottom = keysOpen() ? keyboardRect().y : content.y + content.height;
  return Rect(content.x, top, content.width, std::max(1, bottom - top));
}

void WritingActivity::drawAround() {
  header_ = Theme::LibraryHeaderLayout();
  if (inLandscape()) {
    HeaderBackTapTarget::clear();
    drawContent(contentArea());
    return;
  }
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  GUI.drawLibraryHeader(
      renderer,
      Rect{0, UITheme::getMetrics().topPadding, renderer.getScreenWidth(), GUI.libraryHeaderHeight(renderer)},
      /*divider=*/false, navstrip::Place::Wiki, header_, /*battery=*/true);
  const Rect back(0, D(TITLE_TOP), D(BACK_BOX), D(TITLE_HEIGHT));
  const int icon = D(BACK_ICON);
  drawMaskArt(renderer, icon_k_chevron_left, UI_ICON_SRC, back.x + (back.width - icon) / 2,
              back.y + (back.height - icon) / 2, icon, true);
  HeaderBackTapTarget::set(back.x, back.y, back.width, back.height);
  inputfeedback::target(renderer, back);
  constexpr auto BOLD = EpdFontFamily::BOLD;
  const std::string shown =
      renderer.truncatedText(UI_12_FONT_ID, title().c_str(), renderer.getScreenWidth() - back.width - D(CLOCK), BOLD);
  renderer.drawText(UI_12_FONT_ID, back.width, back.y + (back.height - renderer.getLineHeight(UI_12_FONT_ID)) / 2,
                    shown.c_str(), true, BOLD);
  const Rect area = contentArea();
  themeDottedHLine(renderer, area.x, area.y, area.width, D(1));
  drawContent(area);
}

bool WritingActivity::handleAround() {
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    Theme::LibraryHeaderLayout header;
    {
      RenderLock lock(*this);
      header = header_;
    }
    navstrip::Place place;
    if (header.placeAt(x, y, place)) {
      haptic_feedback::touchAction();
      if (place == navstrip::Place::Wiki) {
        finish();
      } else {
        activityManager.goToPlace(place);
      }
      return true;
    }
  }
  int startY = 0;
  using Dir = MappedInputManager::SwipeDir;
  const Dir swipe = mappedInput.wasSwipe(nullptr, &startY);
  const Rect area = contentArea();
  if (swipe == Dir::None || startY >= area.y + area.height) return false;
  turn(swipe == Dir::Left || swipe == Dir::Up ? 1 : -1);
  return true;
}
