#pragma once

#include <Epub/Page.h>
#include <Epub/PageLink.h>
#include <I18n.h>

#include <functional>
#include <memory>
#include <vector>

#include "activities/Activity.h"

// Footnote reference selection overlaid on the current reader page. Each
// reference gets a dotted background and outline without redrawing its text.
// Direction buttons move between markers, Confirm jumps to that footnote,
// Back returns to the reader.
// A theme with a selection toolbar (Kaft) draws it like the text selection instead: the same flat
// highlight on the chosen link and a bar of Previous link / Open / Next link tiles at the bottom (top
// when the link is low on the page). A tap on a link chooses it; a tap elsewhere goes back.
class EpubReaderFootnoteSelectActivity final : public Activity {
 public:
  // The reader's status bar, drawn under the page when the toolbar sits at the top.
  void setStatusBar(std::function<void()> draw) { drawStatusBar = std::move(draw); }
  bool wantsGrayFrame() const override;
  void saveState(JsonObject state) const override { state["link"] = selected; }
  bool restoreState(JsonObjectConst state) override {
    RenderLock lock;
    if (const int link = state["link"] | 0; link >= 0 && link < static_cast<int>(footnoteLinks.size())) selected = link;
    return true;
  }

  explicit EpubReaderFootnoteSelectActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                            std::unique_ptr<Page> page, int marginLeft, int marginTop)
      : Activity("EpubReaderFootnoteSelect", renderer, mappedInput),
        page(std::move(page)),
        marginLeft(marginLeft),
        marginTop(marginTop) {}

 private:
  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  void buildFootnoteLinks();
  void performJump();
  bool drawHighlightWithSnapshot();
  void drawHints() const;
  bool themed() const;
  void renderThemed();
  void loopThemedTouch();

  std::unique_ptr<Page> page;
  const int marginLeft;
  const int marginTop;

  struct FootnoteLink {
    const PageLink* link;
    const FootnoteEntry* footnote;
  };
  std::vector<FootnoteLink> footnoteLinks;
  int selected = 0;

  // Differential highlight repaint: pixels under the current highlight box.
  static constexpr size_t SNAPSHOT_CAPACITY = 4096;
  std::unique_ptr<uint8_t[]> snapshot;
  int16_t snapshotX = 0;
  int16_t snapshotY = 0;
  int16_t snapshotW = 0;
  int16_t snapshotH = 0;
  int snapshotIdx = -1;

  unsigned long lastHorizontalMoveTime = 0;
  std::function<void()> drawStatusBar;
};
