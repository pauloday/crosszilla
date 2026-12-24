#include "EpubReaderFootnoteSelectActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/UITheme.h"

namespace {
constexpr unsigned long WORD_REPEAT_START_MS = 500;
constexpr unsigned long WORD_REPEAT_INTERVAL_MS = 500;
}  // namespace

void EpubReaderFootnoteSelectActivity::onEnter() {
  Activity::onEnter();
  buildFootnoteLinks();
  requestUpdate();
}

void EpubReaderFootnoteSelectActivity::buildFootnoteLinks() {
  footnoteLinks.clear();
  footnoteLinks.reserve(page->footnotes.size());

  // Match each footnote entry to its PageLink on this page. Footnote links
  // and footnote entries share the same href, so we can cross-reference them.
  for (const auto& footnote : page->footnotes) {
    const auto link = std::find_if(page->links.begin(), page->links.end(), [&footnote](const PageLink& candidate) {
      return strcmp(candidate.href, footnote.href) == 0;
    });
    if (link != page->links.end()) {
      footnoteLinks.push_back({&*link, &footnote});
    }
  }
}

void EpubReaderFootnoteSelectActivity::performJump() {
  if (footnoteLinks.empty()) return;
  ActivityResult result;
  result.data = FootnoteResult{footnoteLinks[selected].footnote->href};
  setResult(std::move(result));
  finish();
}

bool EpubReaderFootnoteSelectActivity::wantsGrayFrame() const {
  return !(page && page->hasImages());
}

// Figma "Dictionary: choosing a word with buttons" (473:18237): the link is only highlighted on the
// page, with no bar. A tap on a link selects it, a tap on the selected link opens it, a tap
// anywhere else goes back to the page.
void EpubReaderFootnoteSelectActivity::loopThemedTouch() {
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return;
  const int slop = UITheme::getMetrics().verticalSpacing / 2;
  const int minWidth = UITheme::getMetrics().minTouchHeight;
  for (int i = 0; i < static_cast<int>(footnoteLinks.size()); ++i) {
    if (footnoteLinks[i].link->contains(x - marginLeft, y - marginTop, slop, minWidth)) {
      if (i == selected) {
        performJump();
      } else {
        selected = i;
        requestUpdate();
      }
      return;
    }
  }
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

void EpubReaderFootnoteSelectActivity::renderThemed() {
  renderer.clearScreen();
  if (page) {
    page->render(renderer, SETTINGS.getReaderFontId(), marginLeft, marginTop);
  }
  if (drawStatusBar) drawStatusBar();
  if (!footnoteLinks.empty()) {
    const PageLink* link = footnoteLinks[selected].link;
    GUI.drawSelectionFill(renderer, Rect{link->x + marginLeft, link->y + marginTop, link->width, link->height});
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void EpubReaderFootnoteSelectActivity::loop() {
  if (mappedInput.hasTouch()) loopThemedTouch();
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return;
  }

  if ((mappedInput.wasReleased(MappedInputManager::Button::Confirm) || mappedInput.wasPowerSingleClick()) &&
      !footnoteLinks.empty()) {
    performJump();
    return;
  }

  if (footnoteLinks.empty()) return;

  const bool hasNext = selected + 1 < static_cast<int>(footnoteLinks.size());
  const unsigned long now = millis();
  const bool repeat =
      mappedInput.getHeldTime() >= WORD_REPEAT_START_MS && now - lastHorizontalMoveTime >= WORD_REPEAT_INTERVAL_MS;
  const bool moveLeft = mappedInput.wasPressed(MappedInputManager::Button::ScreenLeft) ||
                        (repeat && mappedInput.isPressed(MappedInputManager::Button::ScreenLeft));
  const bool moveRight = mappedInput.wasPressed(MappedInputManager::Button::ScreenRight) ||
                         (repeat && mappedInput.isPressed(MappedInputManager::Button::ScreenRight));
  if ((moveLeft || mappedInput.wasPressed(MappedInputManager::Button::ScreenUp)) && selected > 0) {
    selected--;
    if (moveLeft) lastHorizontalMoveTime = now;
    requestUpdate();
  } else if ((moveRight || mappedInput.wasPressed(MappedInputManager::Button::ScreenDown)) && hasNext) {
    selected++;
    if (moveRight) lastHorizontalMoveTime = now;
    requestUpdate();
  }
}

void EpubReaderFootnoteSelectActivity::render(RenderLock&&) { renderThemed(); }
