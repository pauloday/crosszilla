#include "MailFromActivity.h"

#include "components/ThemedRowList.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

void MailFromActivity::onEnter() {
  UiListActivity::onEnter();
  RenderLock lock(*this);
  items_.clear();
  for (size_t i = 0; i < all_.size(); ++i) {
    fui::ListItem item;
    item.label = all_[i].name.c_str();
    item.subtitle = all_[i].address.c_str();
    item.actionValue = static_cast<int16_t>(i);
    items_.push_back(item);
    if (rowChosen(static_cast<int>(i))) nav.requestSelection(static_cast<int>(i));
  }
}

void MailFromActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount()) return;
  app.clearTapFlash();
  {
    RenderLock lock(*this);
    from_ = all_[index].address;
  }
  finish();
}

void MailFromActivity::buildScreen(UiScreen& screen) {
  setThemedListMargins(renderer, screen);
  fui::ListProps props;
  prepareThemedRows(props);
  props.items = items_.data();
  props.count = static_cast<uint16_t>(items_.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  syncListViewport(screen, props);
  drawRows(screen, props);
}
