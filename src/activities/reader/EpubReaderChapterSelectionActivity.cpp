#include "EpubReaderChapterSelectionActivity.h"

#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <I18n.h>

#include <string>

#include "MappedInputManager.h"
#include "components/MaskIcon.h"
#include "components/ThemedRowList.h"
#include "components/UIScale.h"
#include "components/UITheme.h"
#include "components/icons/kaftIcons.h"

namespace fui = freeink::ui;

namespace {
// Header X slot, from the Figma header: 48x40 design px, 4 px from the right
// edge, with the 24 px icon centred in it. The title row sits 8 px above the
// header divider.
struct CloseGeom {
  int x, y, w, h;
  int iconX, iconY, iconSize;
};

CloseGeom closeGeom(GfxRenderer& r) {
  const Rect header = UITheme::getInstance().getHeaderRect(r, true, false);
  int t = 0, right = 0, b = 0, left = 0;
  r.getOrientedViewableTRBL(&t, &right, &b, &left);
  const int rowH = designToLogical(r, 40);
  const int top = header.y + header.height - designToLogical(r, 1) - designToLogical(r, 4) - rowH;
  const int slotW = designToLogical(r, 48);
  const int slotX = header.x + header.width - right - designToLogical(r, 4) - slotW;
  const int size = designToLogical(r, 24);
  return CloseGeom{slotX, top, slotW, rowH, slotX + (slotW - size) / 2, top + (rowH - size) / 2, size};
}
}  // namespace

EpubReaderChapterSelectionActivity::EpubReaderChapterSelectionActivity(GfxRenderer& renderer,
                                                                       MappedInputManager& mappedInput,
                                                                       const std::shared_ptr<Epub>& epub,
                                                                       const int currentTocIndex)
    : UiListActivity("EpubReaderChapterSelection", renderer, mappedInput),
      epub(epub),
      currentTocIndex(currentTocIndex) {}

void EpubReaderChapterSelectionActivity::onEnter() {
  UiListActivity::onEnter();
  app.on(ACTION_CLOSE, &EpubReaderChapterSelectionActivity::closeTrampoline, this);

  // The reader underneath pins its page-render glyph arenas while this
  // overlay is up. clearCache() is heap-adaptive: below the retention floor
  // it frees them (the next page render's PrewarmScope rebuilds them at
  // normal page-turn cost), giving this list room to keep every row's
  // fallback glyphs resident — otherwise each repaint re-reads the visible
  // rows' glyphs from SD.
  if (auto* fcm = renderer.getFontCacheManager()) {
    fcm->clearCache();
  }

  if (!epub) {
    return;
  }

  // Start with the current chapter at the top of the viewport; the first
  // screen build pulls the viewport to it (ListNav follow-on-build) and
  // materializes the row window there (window.refresh in buildScreen).
  nav.selected = currentTocIndex;
}

void EpubReaderChapterSelectionActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount()) {
    return;
  }
  // The activated row leaves this screen (finish); a lingering flash would gray
  // an unrelated element on the next render.
  app.clearTapFlash();
  nav.selected = index;
  const auto tocItem = epub->getTocItem(index);
  if (tocItem.spineIndex == -1) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
  } else {
    setResult(ChapterResult{tocItem.spineIndex, tocItem.anchor});
    finish();
  }
}

bool EpubReaderChapterSelectionActivity::handleButtons() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    ActivityResult result;
    result.isCancelled = true;
    setResult(std::move(result));
    finish();
    return true;
  }

  if (!epub) {
    return true;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    activateIndex(nav.selected);
    return true;
  }

  return false;
}

void EpubReaderChapterSelectionActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  const Rect safe = UITheme::getInstance().getScreenSafeArea(renderer, true, false);
  // Content: the safe area minus the header band drawChrome paints the title in.
  screen.setContentMarginFromScreen(fui::Insets{
      static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
      static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
      static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), static_cast<int16_t>(safe.x)});
  // No spacer here: the Figma Chapters list starts directly under the header
  // divider (Navigation / Chapters, list 244:15602 at y=91 under Header 244:15600).

  // Header X, in the band drawChrome paints (outside the content margin).
  const CloseGeom close = closeGeom(renderer);
  screen.frame().hit(fui::Rect{static_cast<int16_t>(close.x), static_cast<int16_t>(close.y),
                               static_cast<int16_t>(close.w), static_cast<int16_t>(close.h)},
                     ACTION_CLOSE, 0, fui::InputTouch);

  if (!epub) {
    return;
  }
  if (listCount() == 0) {
    screen.centeredText(tr(STR_NO_CHAPTERS), screen.theme().bodyText);
    return;
  }

  fui::ListProps props;
  props.count = static_cast<uint16_t>(listCount());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  // Kaft draws designed rows (the reader menu's row style); other themes keep the SDK list.
  const bool themed = prepareThemedRows(props);
  syncListViewport(screen, props);
  // Materialize the row window for the final viewport (syncListViewport just
  // applied follow/clamping to nav.top) and hand the rows the window with its
  // absolute base index.
  window.refresh(renderer, *epub, nav.top, currentTocIndex);
  props.items = window.items;
  props.itemsWindowFirst = static_cast<uint16_t>(window.start);
  if (!themed) {
    drawRows(screen, props, themed);
    return;
  }
  // "You are here" is Medium in Figma (244:15893); other list values stay Regular.
  ThemedRowOptions options;
  options.subtitleLines = rowSubtitleLines();
  options.partialRow = themedPartialRow();
  options.valueMedium = [this](const int index) { return index == currentTocIndex; };
  drawThemedRows(screen, props, options);
}

void EpubReaderChapterSelectionActivity::drawChrome() {
  GUI.drawHeader(renderer, UITheme::getInstance().getHeaderRect(renderer, true, false), tr(STR_CHAPTERS));
  const CloseGeom close = closeGeom(renderer);
  drawMaskArt(renderer, icon_k_x, KAFT_ICON_SRC, close.iconX, close.iconY, close.iconSize);
}

void EpubReaderChapterSelectionActivity::closeTrampoline(const fui::ActionEvent&, void* user) {
  auto* self = static_cast<EpubReaderChapterSelectionActivity*>(user);
  self->app.clearTapFlash();
  // Not cancelled and no ChapterResult: the reader closes the menu.
  self->setResult(ActivityResult{});
  self->finish();
}
