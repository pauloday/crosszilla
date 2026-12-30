#include "ConnectionFilesActivity.h"

#include <I18n.h>

#include "ConnectionText.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "util/ShortDate.h"

namespace fui = freeink::ui;

void ConnectionFilesActivity::onEnter() {
  UiListActivity::onEnter();
  ActivityResult nothing;
  nothing.isCancelled = true;
  setResult(std::move(nothing));
  RenderLock lock(*this);
  files_ = connections::Connections::files();
  about_.clear();
  changed_.clear();
  items_.clear();
  for (const auto& file : files_) {
    about_.push_back(connections::summary(file));
    changed_.push_back(shortdate::heading(file.changed));
  }
  for (size_t i = 0; i < files_.size(); ++i) {
    fui::ListItem item;
    item.label = files_[i].name.c_str();
    item.subtitle = about_[i].c_str();
    item.value = changed_[i].c_str();
    item.actionValue = static_cast<int16_t>(i);
    items_.push_back(item);
    if (rowChosen(static_cast<int>(i))) nav.requestSelection(static_cast<int>(i));
  }
}

void ConnectionFilesActivity::activateIndex(const int index) {
  if (index < 0 || index >= listCount()) return;
  app.clearTapFlash();
  {
    RenderLock lock(*this);
    connections_.choose(files_[index].name);
  }
  setResult(ActivityResult{});
  finish();
}

void ConnectionFilesActivity::buildScreen(UiScreen& screen) {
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
