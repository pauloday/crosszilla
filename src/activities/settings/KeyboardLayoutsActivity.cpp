#include "KeyboardLayoutsActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>

#include "CrossPointSettings.h"
#include "I18nKeys.h"
#include "MappedInputManager.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"

namespace fui = freeink::ui;

void KeyboardLayoutsActivity::onEnter() {
  UiListActivity::onEnter();
  workingMask = keyboard_layouts::enabled();
  edited = false;

  for (int i = 0; i < keyboard_layouts::COUNT; ++i) {
    rowItems[i].label = I18N.getLanguageName(keyboard_layouts::ALL[i].language);
    rowItems[i].actionValue = static_cast<int16_t>(i);
  }
}

void KeyboardLayoutsActivity::saveState(const JsonObject state) const {
  UiListActivity::saveState(state);
  if (edited) state["layouts"] = workingMask;
}

bool KeyboardLayoutsActivity::restoreState(const JsonObjectConst state) {
  UiListActivity::restoreState(state);
  RenderLock lock(*this);
  edited = !state["layouts"].isNull();
  workingMask = state["layouts"] | workingMask;
  return true;
}

void KeyboardLayoutsActivity::onExit() {
  if (edited && workingMask != SETTINGS.keyboardLayouts) {
    SETTINGS.keyboardLayouts = workingMask;
    SETTINGS.saveToFile();
  }
  Activity::onExit();
}

const char* KeyboardLayoutsActivity::headerTitle() const { return tr(STR_KEYBOARD_LAYOUTS); }

bool KeyboardLayoutsActivity::isLocked(const uint8_t i) const {
  const uint16_t bit = keyboard_layouts::bitAt(i);
  if (!(workingMask & bit)) return false;
  const uint16_t without = static_cast<uint16_t>(workingMask & ~bit);
  return (without & keyboard_layouts::LATIN_BITS) == 0;
}

void KeyboardLayoutsActivity::activateIndex(int index) {
  nav.selected = index;
  // The row stays on screen with a new checkbox state; a lingering flash would
  // gray an unrelated row on the repaint below.
  app.clearTapFlash();

  if (isLocked(static_cast<uint8_t>(index))) {
    requestUpdate();
    return;
  }

  const uint16_t bit = keyboard_layouts::bitAt(static_cast<uint8_t>(index));
  workingMask = static_cast<uint16_t>(workingMask ^ bit);
  edited = true;
  requestUpdate();
}

void KeyboardLayoutsActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  fui::ListProps props;
  const bool themed = prepareThemedRows(props);
  if (themed) {
    setThemedListMargins(renderer, screen);
  } else {
    screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                  static_cast<int16_t>(metrics.buttonHintsHeight), 0});
    screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
  }

  for (int i = 0; i < keyboard_layouts::COUNT; ++i) {
    const uint8_t row = static_cast<uint8_t>(i);
    GUI.setCheckboxRow(rowItems[i], (workingMask & keyboard_layouts::bitAt(row)) != 0);
    if (isLocked(row)) {
      rowItems[i].toggle = false;
      rowItems[i].value = tr(STR_DEFAULT_VALUE);
    }
  }

  props.items = rowItems;
  props.count = static_cast<uint16_t>(keyboard_layouts::COUNT);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  syncListViewport(screen, props);
  drawRows(screen, props, themed);
}
