#include "ClockSettingsActivity.h"

#include <GfxRenderer.h>
#include <HalClock.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <memory>

#include "ClockSyncActivity.h"
#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "ButtonChoiceActivity.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "util/Timezones.h"

namespace fui = freeink::ui;

namespace {
enum MenuItem {
  ITEM_TIMEZONE = 0,
  ITEM_DST,
  ITEM_FORMAT,
  ITEM_SHOW_ON_HOME,
  ITEM_SYNC,
};

const StrId menuNames[ClockSettingsActivity::ITEM_COUNT] = {
    StrId::STR_TIMEZONE,        StrId::STR_CLOCK_DST,      StrId::STR_CLOCK_FORMAT,
    StrId::STR_CLOCK_IN_HEADER, StrId::STR_CLOCK_SYNC_NOW,
};

const StrId dstNames[CrossPointSettings::CLOCK_DST_MODE_COUNT] = {StrId::STR_CLOCK_DST_AUTO, StrId::STR_STATE_ON,
                                                                  StrId::STR_STATE_OFF};
}  // namespace

ClockSettingsActivity::ClockSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : UiListActivity("ClockSettings", renderer, mappedInput) {}

void ClockSettingsActivity::onEnter() {
  UiListActivity::onEnter();
  for (int i = 0; i < ITEM_COUNT; i++) {
    rowItems_[i].label = I18N.get(menuNames[i]);
    rowItems_[i].actionValue = static_cast<int16_t>(i);
  }
}

const char* ClockSettingsActivity::headerTitle() const { return tr(STR_CLOCK); }

void ClockSettingsActivity::activateIndex(const int index) {
  nav.selected = index;
  app.clearTapFlash();
  switch (index) {
    case ITEM_TIMEZONE: {
      // A radio list of every zone (city or region, its UTC offset at the right).
      const size_t count = timezones::count();
      std::vector<std::string> names;
      std::vector<std::string> offsets;
      names.reserve(count);
      offsets.reserve(count);
      for (size_t i = 0; i < count; i++) {
        char offset[12];
        timezones::formatOffset(static_cast<uint8_t>(i), offset, sizeof(offset));
        names.emplace_back(timezones::table()[i].name);
        offsets.emplace_back(offset);
      }
      openChoice(StrId::STR_TIMEZONE, std::move(names), timezones::activeIndex(), [](const int idx) {
        SETTINGS.clockTimezone = static_cast<uint8_t>(idx);
        timezones::applyToClock();
      });
      if (choice_) choice_->setValues(std::move(offsets));
      startChoice();
      return;
    }
    case ITEM_DST: {
      std::vector<std::string> labels;
      for (const StrId id : dstNames) labels.emplace_back(I18N.get(id));
      openChoice(StrId::STR_CLOCK_DST, std::move(labels), SETTINGS.clockDst, [](const int idx) {
        SETTINGS.clockDst = static_cast<uint8_t>(idx);
        timezones::applyToClock();
      });
      startChoice();
      return;
    }
    case ITEM_FORMAT:
      openChoice(StrId::STR_CLOCK_FORMAT, {tr(STR_CLOCK_FORMAT_24H), tr(STR_CLOCK_FORMAT_12H)}, SETTINGS.clockFormat,
                 [](const int idx) { SETTINGS.clockFormat = static_cast<uint8_t>(idx); });
      startChoice();
      return;
    case ITEM_SHOW_ON_HOME:
      SETTINGS.clockShowInHeader = (SETTINGS.clockShowInHeader + 1) % 2;
      break;
    case ITEM_SYNC:
      if (auto activity = makeUniqueNoThrow<ClockSyncActivity>(renderer, mappedInput)) {
        startActivityForResult(std::move(activity), nullptr);
      } else {
        LOG_ERR("CLKSET", "OOM: ClockSyncActivity");
      }
      return;
    default:
      return;
  }
  SETTINGS.saveToFile();
  requestUpdate();
}

// Prepares the radio list for a row; startChoice() opens it (after optional row values are set).
void ClockSettingsActivity::openChoice(const StrId title, std::vector<std::string> labels, const int current,
                                       std::function<void(int)> apply) {
  choice_ = makeUniqueNoThrow<ButtonChoiceActivity>(renderer, mappedInput, title, std::move(labels), current,
                                                    std::move(apply));
  if (!choice_) LOG_ERR("CLKSET", "OOM: choice list");
}

void ClockSettingsActivity::startChoice() {
  if (!choice_) return;
  startActivityForResult(std::move(choice_), [this](const ActivityResult&) {
    SETTINGS.saveToFile();
    requestUpdate();
  });
}

void ClockSettingsActivity::buildScreen(UiScreen& screen) {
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

  // Every value is a flash/translation string or the member time buffer, so
  // the render pass allocates nothing.
  rowItems_[ITEM_TIMEZONE].value = timezones::table()[timezones::activeIndex()].name;
  const uint8_t dst = SETTINGS.clockDst < CrossPointSettings::CLOCK_DST_MODE_COUNT ? SETTINGS.clockDst : uint8_t{0};
  rowItems_[ITEM_DST].value = I18N.get(dstNames[dst]);
  rowItems_[ITEM_FORMAT].value = SETTINGS.clockFormat == 1 ? tr(STR_CLOCK_FORMAT_12H) : tr(STR_CLOCK_FORMAT_24H);
  GUI.setCheckboxRow(rowItems_[ITEM_SHOW_ON_HOME], SETTINGS.clockShowInHeader);
  // The sync row's value is the current time itself: it confirms the sync,
  // previews format/zone changes, and reads "Not Set" until the first sync.
  rowItems_[ITEM_SYNC].value =
      SETTINGS.clockHasBeenSynced && halClock.formatTime(syncTime_, sizeof(syncTime_), SETTINGS.clockFormat == 1)
          ? syncTime_
          : tr(STR_NOT_SET);

  props.items = rowItems_;
  props.count = ITEM_COUNT;
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.valueInset = 8;
  props.labelText = screen.theme().smallText;
  props.labelText.maxLines = 2;
  syncListViewport(screen, props);
  drawRows(screen, props, themed);
}
