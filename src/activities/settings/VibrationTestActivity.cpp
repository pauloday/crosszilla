#include "VibrationTestActivity.h"

#include <HalHaptics.h>

#include <cstdio>

#include "components/ThemedRowList.h"
#include "components/UITheme.h"

namespace fui = freeink::ui;

void VibrationTestActivity::onEnter() {
  UiListActivity::onEnter();
  for (int i = 0; i < ITEM_COUNT; ++i) {
    snprintf(labels_[i], sizeof(labels_[i]), "%u ms", static_cast<unsigned>(LENGTHS_MS[i]));
    rowItems_[i].label = labels_[i];
    rowItems_[i].actionValue = static_cast<int16_t>(i);
  }
  HalHaptics::setTesting(true);
}

void VibrationTestActivity::onExit() {
  HalHaptics::setTesting(false);
  UiListActivity::onExit();
}

void VibrationTestActivity::activateIndex(const int index) {
  if (index >= 0 && index < ITEM_COUNT) HalHaptics::testPulse(LENGTHS_MS[index]);
}

void VibrationTestActivity::buildScreen(UiScreen& screen) {
  fui::ListProps props;
  prepareThemedRows(props);
  setThemedListMargins(renderer, screen);
  props.items = rowItems_;
  props.count = ITEM_COUNT;
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  syncListViewport(screen, props);
  drawRows(screen, props);
}
