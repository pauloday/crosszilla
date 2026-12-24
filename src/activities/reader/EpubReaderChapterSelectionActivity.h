#pragma once
#include <Epub.h>

#include <memory>
#include <string>

#include "activities/UiListActivity.h"
#include "activities/reader/TocRowWindow.h"

class EpubReaderChapterSelectionActivity final : public UiListActivity {
  std::shared_ptr<Epub> epub;
  int currentTocIndex = 0;

  // Windowed rows: the window follows nav.top via itemsWindowFirst (see fui::ListProps), and refreshing it
  // also batch-prewarms the window's fallback glyphs (see TocRowWindow).
  TocRowWindow window;

  // Header X. It returns with no result, so the reader closes the menu and
  // goes back to the book (Back cancels and reopens the menu instead).
  static constexpr freeink::ui::ActionId ACTION_CLOSE = ACTION_USER;
  static void closeTrampoline(const freeink::ui::ActionEvent& event, void* user);

  // Total TOC items count
  int listCount() const override { return epub ? epub->getTocItemsCount() : 0; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  // Back cancels with a result and Confirm activates on RELEASE here, and a
  // missing epub swallows everything past Back.
  bool handleButtons() override;
  // Header is drawn inside the safe area (not full-width like the base).
  void drawChrome() override;

 public:
  explicit EpubReaderChapterSelectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                              const std::shared_ptr<Epub>& epub, int currentTocIndex);
  void onEnter() override;
};
