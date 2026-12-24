#include "WikiIndexActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "components/ThemedRowList.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

void WikiIndexActivity::onEnter() {
  UiListActivity::onEnter();
  const auto mains = std::count_if(sections_.begin(), sections_.end(), [](const Section& s) { return !s.child; });
  char text[40];
  snprintf(text, sizeof(text), tr(STR_WIKI_SECTIONS), static_cast<int>(mains));
  count_ = mains == 1 ? tr(STR_WIKI_ONE_SECTION) : text;
  items_.resize(sections_.size());
  for (size_t i = 0; i < sections_.size(); ++i) {
    items_[i].label = sections_[i].title.c_str();
    items_[i].value = sections_[i].page.c_str();
    items_[i].actionValue = static_cast<int16_t>(i);
  }
  nav.selected = std::max(current_, 0);
  requestUpdate();
}

void WikiIndexActivity::buildScreen(UiScreen& screen) {
  setThemedListMargins(renderer, screen);
  fui::ListProps props;
  props.items = items_.data();
  props.count = static_cast<uint16_t>(items_.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  const bool themed = prepareThemedRows(props);
  syncListViewport(screen, props);
  drawRows(screen, props, themed);
}

void WikiIndexActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount()) return;
  app.clearTapFlash();
  setResult(PageResult{static_cast<uint32_t>(index)});
  finish();
}

void WikiIndexActivity::onBackButton() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

void WikiIndexActivity::drawChrome() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight}, title_.c_str(),
                 count_.c_str());
}
