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
// It is drawn like the text selection: the same flat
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

  unsigned long lastHorizontalMoveTime = 0;
  std::function<void()> drawStatusBar;
};
