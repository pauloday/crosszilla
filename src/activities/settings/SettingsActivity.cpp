#include "SettingsActivity.h"

#include <BlePageTurner.h>
#include <BoardConfig.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <HalFrontlight.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include <KOReaderCredentialStore.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <iterator>

#include "AboutActivity.h"
#include "BleSettingsActivity.h"
#include "ButtonChoiceActivity.h"
#include "ButtonMappingActivity.h"
#include "ClockSettingsActivity.h"
#include "CrossPointSettings.h"
#include "KOReaderSettingsActivity.h"
#include "KeyboardLayoutsActivity.h"
#include "MappedInputManager.h"
#include "OpdsServerListActivity.h"
#include "OpdsServerStore.h"
#include "OtaUpdateActivity.h"
#include "ScreenOffsetActivity.h"
#include "SdCardFontSystem.h"
#include "SdFirmwareUpdateActivity.h"
#include "SettingsList.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/KeyboardLayoutSet.h"
#include "components/ThemedRowList.h"
#include "components/MaskIcon.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "components/UIThemeTokens.h"
#include "components/UiAppHelpers.h"
#include "fontIds.h"
#include "util/AutoWarmth.h"
#include "util/BookCacheUtils.h"
#include "util/PluginEvents.h"
#include "util/ScreenInsets.h"

namespace {
// Shown for "no UI font chosen" while the bundled Allo font is in use.
constexpr const char* kBundledUiFontLabel = "Allo";
constexpr int FOOTER_BAND = 72;  // design px: the Check for updates button with 16 px around it
constexpr int FOOTER_PAD = 16;
}  // namespace

namespace fui = freeink::ui;

namespace {
// Shared-list filtering for this board; false drops the row from the device UI
// (it stays in the shared list for the web settings API).
SettingsSection sectionFor(const SettingInfo& setting);

bool showOnDevice(const SettingInfo& setting) {
  if (sectionFor(setting) == SettingsSection::End) return false;
  if (setting.valuePtr == &CrossPointSettings::fadingFix && !CrossPointSettings::fadingFixSupported()) return false;
  // The reader menu owns the text settings, orientation and tap targets; the
  // control panel owns invert colors. They stay in the shared list so they
  // keep loading, saving and showing on the web settings page.
  if (setting.category == StrId::STR_CAT_READER && setting.inTextSettings) return false;
  if (setting.deviceHidden) return false;
  // Haptic intensity only matters while something vibrates (the value is kept).
  if (setting.valuePtr == &CrossPointSettings::hapticIntensity &&
      SETTINGS.vibration == CrossPointSettings::VIBRATION_OFF && !SETTINGS.vibrateOnType) {
    return false;
  }
  return true;
}
// End = not a row here: other categories (KOReader Sync, Status Bar, ...)
// only group the web UI; their rows live on their own sub-screens.
SettingsSection sectionFor(const SettingInfo& setting) {
  if (setting.valuePtr == &CrossPointSettings::libraryView ||
      setting.valuePtr == &CrossPointSettings::libraryUseMetadata ||
      setting.valuePtr == &CrossPointSettings::libraryRecentOpenedOnly ||
      setting.valuePtr == &CrossPointSettings::removeReadBooksFromRecents ||
      setting.valuePtr == &CrossPointSettings::moveFinishedToReadFolder) {
    return SettingsSection::Library;
  }
  if (setting.valuePtr == &CrossPointSettings::sleepTimeoutMinutes) return SettingsSection::Display;
  if (setting.category == StrId::STR_CAT_DISPLAY) return SettingsSection::Display;
  if (setting.category == StrId::STR_CAT_CONTROLS) return SettingsSection::Controls;
  if (setting.category == StrId::STR_CAT_SYSTEM) return SettingsSection::General;
  return SettingsSection::End;
}

// Controls rows that Button mapping owns (its own screens), and the haptic rows.
bool isButtonMappingSetting(const SettingInfo& setting) {
  const auto field = setting.valuePtr;
  const bool power =
      setting.key && (std::strcmp(setting.key, "shortPwrBtn") == 0 || std::strcmp(setting.key, "doublePwrBtn") == 0);
  return power || field == &CrossPointSettings::longPressButtonBehavior || field == &CrossPointSettings::sideButtonLayout ||
         field == &CrossPointSettings::sideButtonFollowOrientation;
}

bool isHapticSetting(const SettingInfo& setting) {
  return setting.valuePtr == &CrossPointSettings::vibration || setting.valuePtr == &CrossPointSettings::vibrateOnType ||
         setting.valuePtr == &CrossPointSettings::hapticIntensity;
}

bool isAutoWarmthHour(const SettingInfo& s) {
  return s.valuePtr == &CrossPointSettings::autoWarmthStartHour || s.valuePtr == &CrossPointSettings::autoWarmthPeakHour ||
         s.valuePtr == &CrossPointSettings::autoWarmthResetHour;
}

bool isAutoWarmthLevel(const SettingInfo& s) {
  return s.valuePtr == &CrossPointSettings::autoWarmthDayLevel || s.valuePtr == &CrossPointSettings::autoWarmthPeakLevel;
}

// Kaft's sleep screen labels, indexed by SLEEP_SCREEN_MODE. Only Book cover, Your own picture
// and Leave the page are offered (kaftSleepScreenChoices); the others never stay saved on Kaft.
std::vector<StrId> kaftSleepScreenLabels() {
  std::vector<StrId> labels(CrossPointSettings::SLEEP_SCREEN_MODE_COUNT, StrId::STR_SLEEP_BOOK_COVER);
  labels[CrossPointSettings::CUSTOM] = StrId::STR_SLEEP_OWN_PICTURE;
  labels[CrossPointSettings::TRANSPARENT_CUSTOM] = StrId::STR_SLEEP_OWN_PICTURE;
  labels[CrossPointSettings::QUICK_RESUME] = StrId::STR_SLEEP_LEAVE_PAGE;
  return labels;
}

constexpr uint8_t kaftSleepScreenChoices[] = {CrossPointSettings::COVER, CrossPointSettings::CUSTOM,
                                              CrossPointSettings::QUICK_RESUME};

bool isCoverSleepScreen() {
  return SETTINGS.sleepScreen == CrossPointSettings::COVER || SETTINGS.sleepScreen == CrossPointSettings::COVER_CUSTOM ||
         SETTINGS.sleepScreen == CrossPointSettings::COVER_TRANSPARENT;
}

// "Low" after another value reads "low": a leading capital followed by a
// lower-case letter is lowered, so "KOReader" stays as it is.
void appendLower(std::string& out, const char* text) {
  std::string part = text;
  if (part.size() > 1 && part[0] >= 'A' && part[0] <= 'Z' && part[1] >= 'a' && part[1] <= 'z') part[0] += 'a' - 'A';
  out += ", ";
  out += part;
}

const char* enumLabel(const SettingInfo& setting, const uint8_t value) {
  const auto labels = setting.enumLabels();
  return value < labels.size() ? I18N.get(labels[value]) : "";
}

// On/Off enums draw as a toggle.
bool isToggle(const SettingInfo& setting) {
  if (setting.type == SettingType::TOGGLE) return true;
  const auto labels = setting.enumLabels();
  return setting.type == SettingType::ENUM && setting.enumStringValues.empty() && labels.size() == 2 &&
         labels[0] == StrId::STR_STATE_OFF && labels[1] == StrId::STR_STATE_ON;
}

// Quick resume follows the sleep screen choice (syncQuickResumeTimeoutForSleepScreen). Shared by
// Display and its Sleep screen page, which are separate instances; set when Display opens.
bool preserveQuickResumeTimeoutOn = false;
bool quickResumeTimeoutAutoEnabled = false;

// Check for updates: the button under the System list where the designed rows are drawn on a touch
// screen, a list row everywhere else.
bool updatesAsButton(const MappedInputManager& input) {
  return !BoardConfig::isPicco() && input.hasTouch() && GUI.hasRowList();
}

// The Language list's second label: the English name, for finding a language whose own name you
// cannot read. Also the row label of a language whose own name Allo cannot draw. Left in English
// on purpose, so not in the translation files. Empty for English and Orangutan, whose own names
// already say it.
struct EnglishName {
  Language language;
  const char* name;
};
constexpr EnglishName ENGLISH_LANGUAGE_NAMES[] = {
    {Language::AR, "Arabic"},     {Language::AZ, "Azerbaijani"}, {Language::BE, "Belarusian"},
    {Language::BG, "Bulgarian"},  {Language::BS, "Bosnian"},     {Language::CA, "Catalan"},
    {Language::CAV, "Valencian"}, {Language::CS, "Czech"},       {Language::DA, "Danish"},
    {Language::DE, "German"},     {Language::ES, "Spanish"},     {Language::FA, "Persian"},
    {Language::FI, "Finnish"},    {Language::FR, "French"},      {Language::HE, "Hebrew"},
    {Language::HU, "Hungarian"},  {Language::ID, "Indonesian"},  {Language::IT, "Italian"},
    {Language::KK, "Kazakh"},     {Language::LT, "Lithuanian"},  {Language::NB, "Norwegian"},
    {Language::NL, "Dutch"},      {Language::P2, "Portuguese (Portugal)"},{Language::PL, "Polish"},
    {Language::PT, "Portuguese (Brazil)"},{Language::RO, "Romanian"},    {Language::RU, "Russian"},
    {Language::SI, "Slovenian"},  {Language::SK, "Slovak"},      {Language::SV, "Swedish"},
    {Language::TR, "Turkish"},    {Language::UK, "Ukrainian"},   {Language::VI, "Vietnamese"},
};

const char* englishLanguageName(const Language language) {
  for (const auto& entry : ENGLISH_LANGUAGE_NAMES) {
    if (entry.language == language) return entry.name;
  }
  return "";
}

// Device-only action rows added per section, beyond the shared list.
constexpr size_t EXTRA_ROWS_PER_SECTION = 8;
}  // namespace

void SettingsActivity::rebuildSettings() {
  // Pick up any fonts uploaded/deleted over the web server since the last
  // reader activity ran — otherwise the font-family picker shows stale list.
  sdFontSystem.refreshIfDirty();

  // The dictionary choice lives in the reader menu, so no folder scan is needed here.
  std::vector<DictionaryEntry> dictionaries;
  auto all = getSettingsList(&sdFontSystem.registry(), &dictionaries);
  std::vector<bool> used(all.size(), false);

  const auto inSection = [this](const SettingInfo& setting) {
    return sectionFor(setting) == section && showOnDevice(setting);
  };
  settings.clear();
  settings.reserve(EXTRA_ROWS_PER_SECTION + 8);

  const auto addAction = [this](const StrId name, const SettingAction action) {
    settings.push_back(SettingInfo::Action(name, action));
  };
  // Moves the shared-list row for `field` here (when this board shows it), optionally renamed.
  const auto take = [&](uint8_t CrossPointSettings::* field, const StrId rename = StrId::STR_NONE_OPT) {
    for (size_t i = 0; i < all.size(); ++i) {
      if (used[i] || all[i].valuePtr != field) continue;
      used[i] = true;
      if (!inSection(all[i])) return;
      if (rename != StrId::STR_NONE_OPT) all[i].nameId = rename;
      settings.push_back(std::move(all[i]));
      return;
    }
  };
  // Same for a row with no Settings section (its screen is reached through an action row).
  const auto takeAny = [&](uint8_t CrossPointSettings::* field) {
    for (size_t i = 0; i < all.size(); ++i) {
      if (used[i] || all[i].valuePtr != field) continue;
      used[i] = true;
      settings.push_back(std::move(all[i]));
      return;
    }
  };
  // Marks rows another screen owns, so the leftovers below skip them.
  const auto skip = [&](const auto& owned) {
    for (size_t i = 0; i < all.size(); ++i) {
      if (!used[i] && owned(all[i])) used[i] = true;
    }
  };
  // Any other shared-list row of this section, after the designed ones. Kaft shows only the
  // designed rows: a new shared setting needs a design first (it is logged here).
  const auto takeRest = [&]() {
    for (size_t i = 0; i < all.size(); ++i) {
      if (used[i] || !inSection(all[i])) continue;
      used[i] = true;
      if (GUI.hasRowList()) {
        LOG_DBG("SET", "no designed row for setting %s", all[i].key ? all[i].key : "?");
        continue;
      }
      settings.push_back(std::move(all[i]));
    }
  };

  switch (section) {
    case SettingsSection::General:
      // Language leads so a user stuck in an unfamiliar language finds it first.
      addAction(StrId::STR_LANGUAGE, SettingAction::Language);
      addAction(StrId::STR_KEYBOARD_LAYOUTS, SettingAction::KeyboardLayouts);
      // Clock configuration only exists where the RTC probe found hardware.
      if (halClock.isAvailable()) addAction(StrId::STR_CLOCK, SettingAction::ClockSettings);
      // The Picco's stock layout has one app slot (partitions_picco.csv), so it cannot update itself.
      if (!BoardConfig::isPicco()) addAction(StrId::STR_SD_FIRMWARE_UPDATE, SettingAction::SdFirmwareUpdate);
      takeAny(&CrossPointSettings::pluginsEnabled);
      addAction(StrId::STR_ABOUT, SettingAction::About);
      addAction(StrId::STR_CLEAR_READING_CACHE, SettingAction::ClearCache);
      if (!BoardConfig::isPicco() && !updatesAsButton(mappedInput)) {
        addAction(StrId::STR_CHECK_UPDATES, SettingAction::CheckForUpdates);
      }
      takeRest();
      break;

    case SettingsSection::Display:
      switch (group) {
        case SettingsGroup::UiFont:
          addAction(StrId::STR_READER_FONT_FAMILY, SettingAction::UiFont);  // the reader's wording
          addAction(StrId::STR_UI_SIZE, SettingAction::UiFontScale);
          take(&CrossPointSettings::uiTextWeight, StrId::STR_READER_TEXT_WEIGHT);
          break;
        case SettingsGroup::AutoWarmth:
          takeAny(&CrossPointSettings::autoWarmthEnabled);
          takeAny(&CrossPointSettings::autoWarmthDayLevel);
          takeAny(&CrossPointSettings::autoWarmthStartHour);
          takeAny(&CrossPointSettings::autoWarmthPeakHour);
          takeAny(&CrossPointSettings::autoWarmthPeakLevel);
          takeAny(&CrossPointSettings::autoWarmthResetHour);
          break;
        case SettingsGroup::SleepScreen:
          take(&CrossPointSettings::sleepScreen, StrId::STR_SHOW);
          // Fit and filter only change a cover sleep screen.
          if (isCoverSleepScreen()) {
            take(&CrossPointSettings::sleepScreenCoverMode, StrId::STR_SLEEP_COVER_FIT);
            take(&CrossPointSettings::sleepScreenCoverFilter, StrId::STR_SLEEP_COVER_FILTER_SHORT);
          }
          break;
        default: {
          if (autowarmth::available()) addAction(StrId::STR_AUTO_WARMTH, SettingAction::OpenAutoWarmth);
          addAction(StrId::STR_UI_FONT, SettingAction::OpenUiFont);
          if (UITheme::getInstance().isKaft()) {
            // Sleep screen choices directly on this screen, with Picture size under them
            // while one of the two picture choices is active.
            take(&CrossPointSettings::sleepScreen);
            if (!settings.empty() && settings.back().valuePtr == &CrossPointSettings::sleepScreen) {
              settings.back().staticEnumValues = {};
              settings.back().enumValues = kaftSleepScreenLabels();
            }
            if (SETTINGS.sleepScreen != CrossPointSettings::QUICK_RESUME) {
              take(&CrossPointSettings::sleepScreenCoverMode, StrId::STR_PICTURE_SIZE);
              if (!settings.empty() && settings.back().valuePtr == &CrossPointSettings::sleepScreenCoverMode) {
                settings.back().enumValues = {StrId::STR_PICTURE_SHOW_ALL, StrId::STR_PICTURE_FILL};
              }
            }
            addAction(StrId::STR_SCREEN_OFFSET, SettingAction::OpenScreenOffset);
          } else {
            // sleepScreen is a StaticEnum: the span points at a static table and outlives `all`.
            for (const auto& s : all) {
              if (s.valuePtr == &CrossPointSettings::sleepScreen) sleepScreenLabels_ = s.enumLabels();
            }
            addAction(StrId::STR_SLEEP_SCREEN, SettingAction::OpenSleepScreen);
          }
          take(&CrossPointSettings::sleepTimeoutMinutes);
          take(&CrossPointSettings::frontlightRestoreOnWake);
          take(&CrossPointSettings::quickResumeSleepScreen);
          take(&CrossPointSettings::refreshFrequency);
          skip([](const SettingInfo& s) {
            return s.valuePtr == &CrossPointSettings::uiTextWeight || s.valuePtr == &CrossPointSettings::sleepScreen ||
                   s.valuePtr == &CrossPointSettings::sleepScreenCoverMode ||
                   s.valuePtr == &CrossPointSettings::sleepScreenCoverFilter;
          });
          takeRest();
          break;
        }
      }
      break;

    case SettingsSection::Controls:
      if (group == SettingsGroup::Haptic) {
        take(&CrossPointSettings::vibration, StrId::STR_HAPTIC_WHEN);
        take(&CrossPointSettings::vibrateOnType);
        take(&CrossPointSettings::hapticIntensity, StrId::STR_HAPTIC_STRENGTH);
        break;
      }
      if (std::any_of(all.begin(), all.end(),
                      [&](const SettingInfo& s) { return inSection(s) && isButtonMappingSetting(s); })) {
        addAction(StrId::STR_BUTTON_MAPPING, SettingAction::ControlsSide);
      }
      if (UITheme::getInstance().isKaft()) {
        // Haptic rows directly on this screen, named to stand alone without the
        // submenu title; intensity only shows while something vibrates.
        take(&CrossPointSettings::vibration, StrId::STR_HAPTIC_WHEN);
        take(&CrossPointSettings::vibrateOnType);
        take(&CrossPointSettings::hapticIntensity);
      } else if (std::any_of(all.begin(), all.end(),
                             [&](const SettingInfo& s) { return inSection(s) && isHapticSetting(s); })) {
        addAction(StrId::STR_VIBRATION, SettingAction::ControlsHaptic);
      }
      skip([](const SettingInfo& s) { return isButtonMappingSetting(s) || isHapticSetting(s); });
      takeRest();
      break;

    case SettingsSection::Library:
      // takeRest() adds no undesigned rows on Kaft, so the list/grid choice is taken by name.
      take(&CrossPointSettings::libraryView);
      take(&CrossPointSettings::libraryUseMetadata);
      addAction(StrId::STR_LIBRARY_REBUILD, SettingAction::RefreshLibrary);
      // No rows on Kaft (still saved and on the web page): the Library shelves ignore the two recent-list
      // options, and moving finished books to /read is hidden until the owner decides on it.
      skip([](const SettingInfo& s) {
        return s.valuePtr == &CrossPointSettings::libraryRecentOpenedOnly ||
               s.valuePtr == &CrossPointSettings::removeReadBooksFromRecents ||
               s.valuePtr == &CrossPointSettings::moveFinishedToReadFolder;
      });
      takeRest();
      break;

    case SettingsSection::Network:
      addAction(StrId::STR_WIFI_NETWORKS, SettingAction::Network);
      if (bleturner::status().compiledIn) addAction(StrId::STR_BT_PAGE_TURNER, SettingAction::Bluetooth);
      addAction(StrId::STR_KOREADER_SYNC, SettingAction::KOReaderSync);
      addAction(StrId::STR_OPDS_SERVERS, SettingAction::OPDSBrowser);
      break;

    case SettingsSection::End:
      break;
  }
  rebuildRowItems();
}

SettingsActivity::SettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                   const SettingsSection section, const SettingsGroup group)
    : UiListActivity("Settings", renderer, mappedInput), section(section), group(group) {}

void SettingsActivity::onEnter() {
  UiListActivity::onEnter();
  app.on(ACTION_FOOTER, [](const fui::ActionEvent&, void* user) {
    auto* self = static_cast<SettingsActivity*>(user);
    self->app.clearTapFlash();
    self->startActivityForResult(std::make_unique<OtaUpdateActivity>(self->renderer, self->mappedInput),
                                 [](const ActivityResult&) { SETTINGS.saveToFile(); });
  }, this);

  if (group == SettingsGroup::Root) {
    preserveQuickResumeTimeoutOn =
        SETTINGS.quickResumeSleepScreen == CrossPointSettings::QUICK_RESUME_SLEEP_SCREEN::QUICK_RESUME_AFTER_TIMEOUT;
    quickResumeTimeoutAutoEnabled = false;
    syncQuickResumeTimeoutForSleepScreen(/*sleepScreenChanged=*/true, /*quickResumeTimeoutChanged=*/false);
  }

  rebuildSettings();
}

// Rebuilds rowValues_/rowItems_ (label + actionValue) for settings.
// Structural — call only when the setting list changes, never from
// buildScreen(), which only refreshes rowValues_ content and rowItems_[].value
// pointers in place.
void SettingsActivity::rebuildRowItems() {
  rowValues_.assign(settings.size(), std::string());
  rowItems_.clear();
  rowItems_.reserve(settings.size());
  for (size_t i = 0; i < settings.size(); i++) {
    fui::ListItem item;
    item.label = I18N.get(settings[i].nameId);
    item.actionValue = static_cast<int16_t>(i);
    if (settings[i].valuePtr == &CrossPointSettings::quickResumeSleepScreen) item.subtitle = tr(STR_QUICK_RESUME_DESC);
    rowItems_.push_back(item);
  }
}

const char* SettingsActivity::headerTitle() const {
  switch (group) {
    case SettingsGroup::Haptic:
      return tr(STR_VIBRATION);
    case SettingsGroup::UiFont:
      return tr(STR_UI_FONT);
    case SettingsGroup::SleepScreen:
      return tr(STR_SLEEP_SCREEN);
    case SettingsGroup::AutoWarmth:
      return tr(STR_AUTO_WARMTH);
    case SettingsGroup::Root:
      break;
  }
  return I18N.get(SETTINGS_SECTION_TITLES[static_cast<size_t>(section)]);
}

bool SettingsActivity::hasFooterButton() const {
  return section == SettingsSection::General && group == SettingsGroup::Root && updatesAsButton(mappedInput);
}

void SettingsActivity::activateIndex(const int index) {
  if (optionPopup.isActive()) return;
  // Most rows repaint a different surface (sub-activity, new value); a
  // lingering tap flash would gray an unrelated element.
  app.clearTapFlash();
  nav.selected = index;
  activateSetting(index);
  requestUpdate();
}

void SettingsActivity::drawChrome() {
  if (group != SettingsGroup::AutoWarmth) {
    UiListActivity::drawChrome();
    return;
  }
  const uint8_t warmth = Frontlight.warmth();
  shownWarmth_ = warmth;
  char value[8];
  snprintf(value, sizeof(value), "%u%%", warmth);
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawValueHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                      headerTitle(), value);
}

bool SettingsActivity::handleCustomInput() {
  if (group == SettingsGroup::AutoWarmth) {
    const uint8_t warmth = Frontlight.warmth();
    if (shownWarmth_.exchange(warmth) != warmth) requestUpdate();
  }
  return optionPopup.handleInput(mappedInput, [this] { requestUpdate(); });
}

// A full-screen radio list; `apply` runs when a choice is made, then the rows rebuild.
void SettingsActivity::openChoice(const StrId title, std::vector<StrId> labels, const int current,
                                  std::function<void(int)> apply, const int defaultIndex) {
  std::vector<std::string> values;
  if (defaultIndex >= 0 && defaultIndex < static_cast<int>(labels.size())) {
    values.resize(labels.size());
    values[defaultIndex] = tr(STR_DEFAULT_VALUE);
  }
  auto activity = makeUniqueNoThrow<ButtonChoiceActivity>(renderer, mappedInput, title, std::move(labels), current,
                                                          std::move(apply));
  if (!activity) {
    LOG_ERR("SET", "OOM: choice list");
    return;
  }
  activity->setValues(std::move(values));
  startActivityForResult(std::move(activity), [this](const ActivityResult&) {
    SETTINGS.saveToFile();
    rebuildSettings();
    requestUpdate();
  });
}

void SettingsActivity::openGroup(const SettingsGroup target) {
  // The activity stack owns the child until Back returns to this menu.
  auto activity = makeUniqueNoThrow<SettingsActivity>(renderer, mappedInput, section, target);
  if (!activity) {
    LOG_ERR("SET", "OOM: settings group (%u bytes)", static_cast<unsigned>(sizeof(SettingsActivity)));
    return;
  }
  startActivityForResult(std::move(activity), [this](const ActivityResult&) {
    rebuildSettings();
    requestUpdate();
  });
}

void SettingsActivity::activateSetting(const int selectedSetting) {
  mappedInput.resetHomeButtonInput();
  if (selectedSetting < 0 || selectedSetting >= static_cast<int>(settings.size())) {
    return;
  }

  const auto& setting = settings[selectedSetting];
  const bool sleepScreenChanged = setting.valuePtr == &CrossPointSettings::sleepScreen;
  const bool quickResumeTimeoutChanged = setting.valuePtr == &CrossPointSettings::quickResumeSleepScreen;

  if (setting.nameId == StrId::STR_TIME_TO_SLEEP) {
    openSleepTimeoutPicker();
    return;
  }

  if (isAutoWarmthHour(setting) || isAutoWarmthLevel(setting)) {
    openValueChoice(setting);
    return;
  }

  if (sleepScreenChanged && UITheme::getInstance().isKaft()) {
    std::vector<StrId> labels;
    int current = 0;
    for (size_t i = 0; i < std::size(kaftSleepScreenChoices); ++i) {
      labels.push_back(kaftSleepScreenLabels()[kaftSleepScreenChoices[i]]);
      if (SETTINGS.sleepScreen == kaftSleepScreenChoices[i]) current = static_cast<int>(i);
    }
    openChoice(setting.nameId, std::move(labels), current, [this](const int idx) {
      SETTINGS.sleepScreen = kaftSleepScreenChoices[idx];
      syncQuickResumeTimeoutForSleepScreen(/*sleepScreenChanged=*/true, /*quickResumeTimeoutChanged=*/false);
    });
    return;
  }

  if (setting.type == SettingType::TOGGLE && setting.valuePtr != nullptr) {
    SETTINGS.*(setting.valuePtr) = !(SETTINGS.*(setting.valuePtr));
    if (setting.valuePtr == &CrossPointSettings::autoWarmthEnabled) autowarmth::onSettingsChanged();
    if (setting.valuePtr == &CrossPointSettings::pluginsEnabled) {
      // Turning plugins on brings back a dismissed Plugin Hub install row.
      if (SETTINGS.pluginsEnabled) SETTINGS.pluginHubPromptHidden = 0;
      // Applies to event delivery now, not after a reboot.
      pluginevents::refreshSubscriptions();
    }
  } else if (setting.type == SettingType::ENUM && setting.valuePtr != nullptr) {
    const uint8_t currentValue = SETTINGS.*(setting.valuePtr);
    const auto enumLabels = setting.enumLabels();
    if (!isToggle(setting)) {
      const auto valuePtr = setting.valuePtr;
      const int defaultIndex = valuePtr == &CrossPointSettings::refreshFrequency ? CrossPointSettings::REFRESH_15 : -1;
      openChoice(
          setting.nameId, std::vector<StrId>(enumLabels.begin(), enumLabels.end()), currentValue,
          [this, valuePtr, sleepScreenChanged, quickResumeTimeoutChanged](const int idx) {
            SETTINGS.*valuePtr = static_cast<uint8_t>(idx);
            syncQuickResumeTimeoutForSleepScreen(sleepScreenChanged, quickResumeTimeoutChanged);
          },
          defaultIndex);
      return;
    }
    SETTINGS.*(setting.valuePtr) = (currentValue + 1) % static_cast<uint8_t>(enumLabels.size());
  } else if (setting.type == SettingType::ENUM && setting.valueGetter && setting.valueSetter) {
    const uint8_t cur = setting.valueGetter();
    if (!isToggle(setting)) {
      const auto valueSetter = setting.valueSetter;
      std::vector<StrId> labels(setting.enumLabels().begin(), setting.enumLabels().end());
      openChoice(setting.nameId, std::move(labels), cur, [valueSetter](const int idx) { valueSetter(idx); });
      return;
    }
    setting.valueSetter(cur ? 0 : 1);
  } else if (setting.type == SettingType::VALUE && setting.valuePtr != nullptr) {
    const int8_t currentValue = SETTINGS.*(setting.valuePtr);
    if (currentValue + setting.valueRange.step > setting.valueRange.max) {
      SETTINGS.*(setting.valuePtr) = setting.valueRange.min;
    } else {
      SETTINGS.*(setting.valuePtr) = currentValue + setting.valueRange.step;
    }
  } else if (setting.type == SettingType::ACTION) {
    auto resultHandler = [this](const ActivityResult&) {
      SETTINGS.saveToFile();
      rebuildSettings();
      requestUpdate();
    };

    switch (setting.action) {
      case SettingAction::ControlsSide: {
        // Button mapping: the device drawing and one row per button.
        auto activity = makeUniqueNoThrow<ButtonMappingActivity>(renderer, mappedInput);
        if (!activity) {
          LOG_ERR("SET", "OOM: Button mapping");
          return;
        }
        startActivityForResult(std::move(activity), [this](const ActivityResult&) { requestUpdate(); });
        return;
      }
      case SettingAction::ControlsHaptic:
        openGroup(SettingsGroup::Haptic);
        return;
      case SettingAction::OpenUiFont:
        openGroup(SettingsGroup::UiFont);
        return;
      case SettingAction::OpenSleepScreen:
        openGroup(SettingsGroup::SleepScreen);
        return;
      case SettingAction::OpenAutoWarmth:
        openGroup(SettingsGroup::AutoWarmth);
        return;
      case SettingAction::OpenScreenOffset:
        if (auto activity = makeUniqueNoThrow<ScreenOffsetActivity>(renderer, mappedInput)) {
          startActivityForResult(std::move(activity), resultHandler);
        } else {
          LOG_ERR("SETTINGS", "OOM: ScreenOffsetActivity");
        }
        return;
      case SettingAction::ClockSettings:
        if (auto activity = makeUniqueNoThrow<ClockSettingsActivity>(renderer, mappedInput)) {
          startActivityForResult(std::move(activity), resultHandler);
        } else {
          LOG_ERR("SETTINGS", "OOM: ClockSettingsActivity");
        }
        break;
      case SettingAction::KOReaderSync:
        startActivityForResult(std::make_unique<KOReaderSettingsActivity>(renderer, mappedInput), resultHandler);
        break;
      case SettingAction::OPDSBrowser:
        startActivityForResult(std::make_unique<OpdsServerListActivity>(renderer, mappedInput), resultHandler);
        break;
      case SettingAction::Network: {
        auto activity = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput, false);
        if (!activity) {
          LOG_ERR("SETTINGS", "OOM: WifiSelectionActivity");
          return;
        }
        startActivityForResult(std::move(activity), [](const ActivityResult&) {
          SETTINGS.saveToFile();
          // Every other WiFi consumer hands the radio to a session it owns;
          // these rows only save credentials, so nothing here would ever
          // release the driver's heap. The scan alone brings it up, so tear
          // down whether or not the user joined a network.
          if (WiFi.getMode() == WIFI_MODE_NULL) return;
          WiFi.disconnect(false);
          delay(30);
          // Unlike the onExit() teardowns, this runs from the loop task with
          // no lock held; the restart popup paints straight to the panel.
          RenderLock lock;
          silentRestartToSettings();
        });
        break;
      }
      case SettingAction::Bluetooth: {
        auto activity = makeUniqueNoThrow<BleSettingsActivity>(renderer, mappedInput);
        if (!activity) {
          LOG_ERR("SETTINGS", "OOM: BleSettingsActivity");
          return;
        }
        startActivityForResult(std::move(activity), resultHandler);
        break;
      }
      case SettingAction::ClearCache:
        confirmClearCache();
        return;
      case SettingAction::RefreshLibrary: {
        // Blocking, like the Library screen's own rebuild: the walk needs the
        // card to itself, so the render task stays locked out.
        RenderLock lock;
        statusline::show(renderer, tr(STR_STATUS_FINDING_BOOKS));
        library::BuildStats stats;
        const bool ok = library::buildLibraryIndex("/", stats, SETTINGS.libraryUseMetadata != 0);
        if (!ok) LOG_ERR("SET", "library index build failed");
        statusline::set(ok ? tr(STR_LIBRARY_REBUILD_DONE) : tr(STR_LIBRARY_REBUILD_FAILED), statusline::Tone::Note,
                        statusline::NOTE_MS);
        requestUpdate();
        break;
      }
      case SettingAction::CheckForUpdates:
        startActivityForResult(std::make_unique<OtaUpdateActivity>(renderer, mappedInput), resultHandler);
        break;
      case SettingAction::SdFirmwareUpdate:
        startActivityForResult(std::make_unique<SdFirmwareUpdateActivity>(renderer, mappedInput), resultHandler);
        break;
      case SettingAction::Language: {
        // A radio list of every language in its own name; the language changes once the list has closed.
        // On Kaft, a language whose own name Allo cannot draw is listed by its English name at the
        // bottom, not selectable. The active language always stays in the list proper.
        std::vector<std::string> names;
        std::vector<std::string> englishNames;
        std::vector<uint8_t> order;  // language index of each row
        names.reserve(getLanguageCount());
        englishNames.reserve(getLanguageCount());
        order.reserve(getLanguageCount());
        const auto active = static_cast<uint8_t>(I18N.getLanguage());
        const bool checkFont = UITheme::getInstance().isKaft();
        const auto supported = [active, checkFont](const uint8_t index) {
          return !checkFont || index == active || LANGUAGE_NAME_IN_UI_FONT[index];
        };
        int current = 0;
        for (const uint8_t index : SORTED_LANGUAGE_INDICES) {
          if (!supported(index)) continue;
          if (index == active) current = static_cast<int>(names.size());
          order.push_back(index);
          names.emplace_back(I18N.getLanguageName(static_cast<Language>(index)));
          englishNames.emplace_back(englishLanguageName(static_cast<Language>(index)));
        }
        const int supportedCount = static_cast<int>(names.size());
        for (const uint8_t index : SORTED_LANGUAGE_INDICES) {
          if (supported(index)) continue;
          const char* english = englishLanguageName(static_cast<Language>(index));
          order.push_back(index);
          names.emplace_back(english[0] ? english : I18N.getLanguageName(static_cast<Language>(index)));
          englishNames.emplace_back();
        }
        const bool anyUnsupported = static_cast<int>(names.size()) > supportedCount;
        pendingChoice_ = -1;
        auto activity = makeUniqueNoThrow<ButtonChoiceActivity>(renderer, mappedInput, StrId::STR_LANGUAGE,
                                                                std::move(names), current,
                                                                [this](const int idx) { pendingChoice_ = idx; });
        if (!activity) return;
        activity->setValues(std::move(englishNames));
        if (anyUnsupported) activity->setUnavailableFrom(supportedCount, StrId::STR_UNSUPPORTED_LANGUAGES);
        startActivityForResult(std::move(activity), [this, order = std::move(order)](const ActivityResult&) {
          const int choice = pendingChoice_;
          pendingChoice_ = -1;
          if (choice >= 0 && choice < static_cast<int>(order.size())) {
            const uint8_t langIndex = order[choice];
            {
              RenderLock lock(*this);
              I18N.setLanguage(static_cast<Language>(langIndex));
            }
            SETTINGS.language = langIndex;
            SETTINGS.saveToFile();
          }
          // Row labels are translated once in rebuildRowItems(), so a language switch needs the rebuild.
          rebuildSettings();
          requestUpdate();
        });
        return;
      }
      case SettingAction::UiFont: {
        const auto& families = sdFontSystem.registry().getFamilies();
        fontChoices_.clear();
        fontChoices_.reserve(families.size() + 1);
        // Metalio builds ship Allo: the built-in row is "Allo", a variable font. A card
        // family of the same name would be a second "Allo", so it is left out.
        constexpr bool builtinAllo = CrossPointSettings::BUILTIN_FONT_NAME == StrId::STR_ALLO_FONT;
        std::vector<std::string> values;
        std::vector<UIIcon> marks;
        fontChoices_.emplace_back(builtinAllo                        ? tr(STR_ALLO_FONT)
                                  : sdFontSystem.usingBundledUiFont() ? kBundledUiFontLabel
                                                                      : tr(STR_DEFAULT_VALUE));
        values.emplace_back(builtinAllo ? tr(STR_VARIABLE_FONT) : "");
        marks.push_back(UIIcon::None);
        int current = 0;
        for (const auto& fam : families) {
          if (!SdCardFontSystem::supportsUiFont(fam)) continue;
          if (builtinAllo && strcasecmp(fam.name.c_str(), tr(STR_ALLO_FONT)) == 0) continue;
          if (fam.name == sdFontSystem.activeUiFontName()) current = static_cast<int>(fontChoices_.size());
          fontChoices_.push_back(fam.name);
          values.emplace_back(fam.variable ? tr(STR_VARIABLE_FONT) : "");
          marks.push_back(UIIcon::None);
        }
        pendingChoice_ = -1;
        auto activity = makeUniqueNoThrow<ButtonChoiceActivity>(renderer, mappedInput, StrId::STR_READER_FONT_FAMILY,
                                                                fontChoices_, current,
                                                                [this](const int idx) { pendingChoice_ = idx; });
        if (!activity) return;
        activity->setValues(std::move(values));
        activity->setTrailingIcons(std::move(marks));
        // The font is applied here, after the list has closed, so this screen redraws in it.
        startActivityForResult(std::move(activity), [this](const ActivityResult&) {
          if (pendingChoice_ >= 0) applyUiFont(pendingChoice_);
          pendingChoice_ = -1;
          fontChoices_.clear();
          fontChoices_.shrink_to_fit();
          requestUpdate();
        });
        return;
      }
      case SettingAction::UiFontScale: {
        std::vector<std::string> options;
        for (int pct = 75; pct <= 125; pct += 5) options.push_back(std::to_string(pct) + "%");
        pendingChoice_ = -1;
        auto activity = makeUniqueNoThrow<ButtonChoiceActivity>(renderer, mappedInput, StrId::STR_UI_FONT_SIZE,
                                                                std::move(options), (SETTINGS.uiFontScale - 75) / 5,
                                                                [this](const int idx) { pendingChoice_ = idx; });
        if (!activity) return;
        startActivityForResult(std::move(activity), [this](const ActivityResult&) {
          if (pendingChoice_ >= 0) applyUiFontScale(pendingChoice_);
          pendingChoice_ = -1;
          requestUpdate();
        });
        return;
      }
      case SettingAction::KeyboardLayouts:
        if (auto activity = makeUniqueNoThrow<KeyboardLayoutsActivity>(renderer, mappedInput)) {
          startActivityForResult(std::move(activity), resultHandler);
        } else {
          LOG_ERR("SETTINGS", "OOM: KeyboardLayoutsActivity");
        }
        break;
      case SettingAction::About:
        if (auto activity = makeUniqueNoThrow<AboutActivity>(renderer, mappedInput)) {
          startActivityForResult(std::move(activity), nullptr);
        } else {
          LOG_ERR("SETTINGS", "OOM: AboutActivity");
        }
        break;
      case SettingAction::None:
        break;
    }
    return;  // Results are handled in the result handler.
  } else {
    return;
  }

  syncQuickResumeTimeoutForSleepScreen(sleepScreenChanged, quickResumeTimeoutChanged);
  SETTINGS.saveToFile();
  // Rows can appear or disappear with a change (e.g. the footnote-back toggle).
  const int keep = nav.selected;
  rebuildSettings();
  nav.selected = keep;
}

// Auto warmth hours and levels: a radio list of every hour, or of levels in 10% steps.
void SettingsActivity::openValueChoice(const SettingInfo& setting) {
  const auto field = setting.valuePtr;
  const bool hour = isAutoWarmthHour(setting);
  std::vector<std::string> options;
  char buf[16];
  for (int v = setting.valueRange.min; v <= setting.valueRange.max; v += setting.valueRange.step) {
    if (hour) {
      autowarmth::formatHour(static_cast<uint8_t>(v), buf, sizeof(buf));
    } else {
      snprintf(buf, sizeof(buf), "%d%%", v);
    }
    options.emplace_back(buf);
  }
  const int step = setting.valueRange.step > 0 ? setting.valueRange.step : 1;
  const int min = setting.valueRange.min;
  pendingChoice_ = -1;
  auto activity = makeUniqueNoThrow<ButtonChoiceActivity>(renderer, mappedInput, setting.nameId, std::move(options),
                                                          (SETTINGS.*field - min + step / 2) / step,
                                                          [this](const int idx) { pendingChoice_ = idx; });
  if (!activity) return;
  startActivityForResult(std::move(activity), [this, field, min, step](const ActivityResult&) {
    if (pendingChoice_ >= 0) {
      SETTINGS.*field = static_cast<uint8_t>(min + pendingChoice_ * step);
      SETTINGS.saveToFile();
      autowarmth::onSettingsChanged();
    }
    pendingChoice_ = -1;
    rebuildSettings();
    requestUpdate();
  });
}

// An action sheet over Settings; a tap outside, Back or a swipe down closes it.
void SettingsActivity::confirmClearCache() {
  const char* const options[] = {tr(STR_CLEAR_BUTTON)};
  RenderLock lock(*this);
  optionPopup.showMessage(tr(STR_CLEAR_READING_CACHE), tr(STR_CLEAR_CACHE_WARNING_2), options, 1, -1,
                          [this](int) { clearReadingCache(); });
}

void SettingsActivity::clearReadingCache() {
  // One frame closes the sheet and shows the status, before the card work blocks.
  {
    RenderLock lock(*this);
    statusline::set(tr(STR_CLEARING_CACHE));
  }
  requestUpdateAndWait();
  RenderLock lock(*this);
  const bool ok = clearAllBookCaches();
  statusline::set(ok ? tr(STR_CACHE_CLEARED) : tr(STR_CLEAR_CACHE_FAILED), statusline::Tone::Note, statusline::NOTE_MS);
  requestUpdate();
}

void SettingsActivity::applyUiFont(const int choice) {
  if (choice < 0 || choice >= static_cast<int>(fontChoices_.size())) return;
  const char* name = choice == 0 ? "" : fontChoices_[choice].c_str();
  bool applied;
  {
    RenderLock lock;
    if (strcmp(name, sdFontSystem.activeUiFontName()) == 0 && strcmp(name, SETTINGS.uiFontFamilyName) == 0) return;
    char previous[sizeof(SETTINGS.uiFontFamilyName)];
    snprintf(previous, sizeof(previous), "%s", sdFontSystem.activeUiFontName());
    applied = sdFontSystem.applyUiFont(renderer, name);
    if (!applied && previous[0] != '\0') sdFontSystem.applyUiFont(renderer, previous);
    resetUi();
    if (!applied) {
      const char* const errorOptions[] = {tr(STR_OK_BUTTON)};
      optionPopup.showMessage("", tr(STR_UI_FONT_LOAD_FAILED), errorOptions, 1, 0, nullptr);
      redrawPopupBackground = true;
    }
  }
  if (!applied) return;
  if (strcmp(name, SETTINGS.uiFontFamilyName) != 0) {
    snprintf(SETTINGS.uiFontFamilyName, sizeof(SETTINGS.uiFontFamilyName), "%s", name);
    SETTINGS.saveToFile();
  }
  rebuildSettings();
}

void SettingsActivity::applyUiFontScale(const int choice) {
  const auto pct = static_cast<uint8_t>(75 + choice * 5);
  const uint8_t previous = SETTINGS.uiFontScale;
  if (pct == previous || pct > 125) return;
  SETTINGS.uiFontScale = pct;
  {
    RenderLock lock;
    char active[sizeof(SETTINGS.uiFontFamilyName)];
    snprintf(active, sizeof(active), "%s", sdFontSystem.activeUiFontName());
    if (!sdFontSystem.applyUiFont(renderer, active)) {
      SETTINGS.uiFontScale = previous;
      sdFontSystem.applyUiFont(renderer, active);
      resetUi();
      const char* const errorOptions[] = {tr(STR_OK_BUTTON)};
      optionPopup.showMessage("", tr(STR_UI_FONT_LOAD_FAILED), errorOptions, 1, 0, nullptr);
      redrawPopupBackground = true;
      return;
    }
    resetUi();
  }
  SETTINGS.saveToFile();
  rebuildSettings();
}

void SettingsActivity::syncQuickResumeTimeoutForSleepScreen(bool sleepScreenChanged, bool quickResumeTimeoutChanged) {
  if (quickResumeTimeoutChanged) {
    preserveQuickResumeTimeoutOn =
        SETTINGS.quickResumeSleepScreen == CrossPointSettings::QUICK_RESUME_SLEEP_SCREEN::QUICK_RESUME_AFTER_TIMEOUT;
    quickResumeTimeoutAutoEnabled = false;
  }

  if (SETTINGS.sleepScreen == CrossPointSettings::SLEEP_SCREEN_MODE::QUICK_RESUME) {
    if (SETTINGS.quickResumeSleepScreen != CrossPointSettings::QUICK_RESUME_SLEEP_SCREEN::QUICK_RESUME_AFTER_TIMEOUT) {
      SETTINGS.quickResumeSleepScreen = CrossPointSettings::QUICK_RESUME_SLEEP_SCREEN::QUICK_RESUME_AFTER_TIMEOUT;
      quickResumeTimeoutAutoEnabled = !preserveQuickResumeTimeoutOn;
    } else if (sleepScreenChanged && !preserveQuickResumeTimeoutOn) {
      quickResumeTimeoutAutoEnabled = true;
    }
    return;
  }

  if (sleepScreenChanged && quickResumeTimeoutAutoEnabled && !preserveQuickResumeTimeoutOn) {
    SETTINGS.quickResumeSleepScreen = CrossPointSettings::QUICK_RESUME_SLEEP_SCREEN::QUICK_RESUME_NEVER;
    quickResumeTimeoutAutoEnabled = false;
  }
}

// Time to sleep: a radio list of common times and Never, plus the saved time if it is another one.
void SettingsActivity::openSleepTimeoutPicker() {
  static constexpr uint8_t PRESETS[] = {1, 2, 5, 10, 15, 20, 30, CrossPointSettings::SLEEP_TIMEOUT_NEVER_MINUTES};
  std::vector<uint8_t> minutes(std::begin(PRESETS), std::end(PRESETS));
  const uint8_t saved = std::min(SETTINGS.sleepTimeoutMinutes, CrossPointSettings::SLEEP_TIMEOUT_NEVER_MINUTES);
  if (std::find(minutes.begin(), minutes.end(), saved) == minutes.end()) {
    minutes.insert(std::upper_bound(minutes.begin(), minutes.end() - 1, saved), saved);
  }
  std::vector<std::string> labels;
  labels.reserve(minutes.size());
  int current = 0;
  for (const uint8_t m : minutes) {
    if (m == saved) current = static_cast<int>(labels.size());
    if (m >= CrossPointSettings::SLEEP_TIMEOUT_NEVER_MINUTES) {
      labels.emplace_back(tr(STR_SLEEP_NEVER));
    } else {
      char buf[24];
      snprintf(buf, sizeof(buf), tr(STR_SLEEP_TIMER_VALUE_FORMAT), static_cast<unsigned>(m));
      labels.emplace_back(buf);
    }
  }
  auto activity = makeUniqueNoThrow<ButtonChoiceActivity>(
      renderer, mappedInput, StrId::STR_TIME_TO_SLEEP, std::move(labels), current,
      [minutes](const int idx) {
        if (idx >= 0 && idx < static_cast<int>(minutes.size())) SETTINGS.sleepTimeoutMinutes = minutes[idx];
      });
  if (!activity) return;
  startActivityForResult(std::move(activity), [this](const ActivityResult&) {
    SETTINGS.saveToFile();
    requestUpdate();
  });
}

std::string SettingsActivity::settingValueText(const SettingInfo& setting) const {
  char buf[48];
  switch (setting.action) {
    case SettingAction::UiFont:
    case SettingAction::OpenUiFont: {
      const char* name = sdFontSystem.activeUiFontName();
      if (name[0] != '\0') return name;
      if (CrossPointSettings::BUILTIN_FONT_NAME == StrId::STR_ALLO_FONT) return tr(STR_ALLO_FONT);
      return sdFontSystem.usingBundledUiFont() ? kBundledUiFontLabel : tr(STR_DEFAULT_VALUE);
    }
    case SettingAction::UiFontScale:
      return std::to_string(SETTINGS.uiFontScale) + "%";
    case SettingAction::RefreshLibrary:
      return tr(STR_TAP_TO_REFRESH);
    case SettingAction::OpenScreenOffset: {
      const screeninsets::Insets in = screeninsets::current();
      char t[8], b[8], l[8], r[8];
      screeninsets::formatDesignPx(in.top, t, sizeof(t));
      screeninsets::formatDesignPx(in.bottom, b, sizeof(b));
      screeninsets::formatDesignPx(in.left, l, sizeof(l));
      screeninsets::formatDesignPx(in.right, r, sizeof(r));
      snprintf(buf, sizeof(buf), tr(STR_SCREEN_OFFSET_VALUE), t, b, l, r);
      return buf;
    }
    case SettingAction::OpenAutoWarmth: {
      if (!SETTINGS.autoWarmthEnabled) return tr(STR_STATE_OFF);
      char from[12], to[12];
      autowarmth::formatHour(SETTINGS.autoWarmthStartHour, from, sizeof(from));
      autowarmth::formatHour(SETTINGS.autoWarmthPeakHour, to, sizeof(to));
      // The warmth the light is at now, which the schedule moves, not the saved one.
      snprintf(buf, sizeof(buf), "%s \xe2\x80\x93 %s, %d%%", from, to, Frontlight.warmth());  // en dash
      return buf;
    }
    case SettingAction::Language:
      return I18N.getLanguageName(I18N.getLanguage());
    case SettingAction::KeyboardLayouts: {
      std::string list;
      const uint16_t mask = keyboard_layouts::enabled();
      for (uint8_t i = 0; i < keyboard_layouts::COUNT; ++i) {
        if (!(mask & keyboard_layouts::bitAt(i))) continue;
        if (!list.empty()) list += ", ";
        list += I18N.getLanguageName(keyboard_layouts::ALL[i].language);
      }
      return list;
    }
    case SettingAction::ClockSettings:
      snprintf(buf, sizeof(buf), tr(STR_N_OPTIONS), ClockSettingsActivity::ITEM_COUNT);
      return buf;
    case SettingAction::ControlsSide:
      snprintf(buf, sizeof(buf), tr(STR_N_OPTIONS), ButtonMappingActivity::buttonCount());
      return buf;
    case SettingAction::ControlsHaptic: {
      const bool touchOff = SETTINGS.vibration == CrossPointSettings::VIBRATION_OFF;
      if (touchOff && !SETTINGS.vibrateOnType) return tr(STR_STATE_OFF);
      static constexpr StrId WHEN[] = {StrId::STR_VIBRATION_TOUCH, StrId::STR_VIBRATION_TOUCH_PAGE};
      static constexpr StrId STRENGTH[] = {StrId::STR_HAPTIC_LOW, StrId::STR_HAPTIC_MEDIUM, StrId::STR_HAPTIC_HIGH};
      std::string text =
          touchOff ? tr(STR_HAPTIC_TYPING_ONLY) : I18N.get(WHEN[std::min<uint8_t>(SETTINGS.vibration, 1)]);
      appendLower(text, I18N.get(STRENGTH[std::min<uint8_t>(SETTINGS.hapticIntensity, 2)]));
      return text;
    }
    case SettingAction::OpenSleepScreen: {
      const auto labels = sleepScreenLabels_;
      std::string text = SETTINGS.sleepScreen < labels.size() ? I18N.get(labels[SETTINGS.sleepScreen]) : "";
      if (isCoverSleepScreen()) {
        appendLower(text, I18N.get(SETTINGS.sleepScreenCoverMode ? StrId::STR_CROP : StrId::STR_FIT));
      }
      return text;
    }
    case SettingAction::Bluetooth:
      if (!SETTINGS.ble.enabled) return tr(STR_STATE_OFF);
      if (bleturner::status().connected && SETTINGS.ble.peerName[0]) return SETTINGS.ble.peerName;
      return tr(STR_STATE_ON);
    case SettingAction::KOReaderSync:
      return KOREADER_STORE.getUsername();
    case SettingAction::OPDSBrowser: {
      const int count = static_cast<int>(OPDS_STORE.getCount());
      if (count == 1) return tr(STR_ONE_SERVER);
      snprintf(buf, sizeof(buf), tr(STR_N_SERVERS), count);
      return buf;
    }
    default:
      break;
  }
  if (setting.type == SettingType::ENUM && setting.valuePtr != nullptr) {
    // A corrupt/migrated settings byte must not index past the enum table.
    return enumLabel(setting, SETTINGS.*(setting.valuePtr));
  }
  if (setting.type == SettingType::ENUM && setting.valueGetter) {
    const uint8_t value = setting.valueGetter();
    if (!setting.enumStringValues.empty() && value < setting.enumStringValues.size()) {
      return setting.enumStringValues[value];
    }
    return enumLabel(setting, value);
  }
  if (setting.type == SettingType::VALUE && setting.valuePtr != nullptr) {
    if (isAutoWarmthHour(setting)) {
      autowarmth::formatHour(SETTINGS.*(setting.valuePtr), buf, sizeof(buf));
      return buf;
    }
    if (isAutoWarmthLevel(setting)) {
      snprintf(buf, sizeof(buf), "%u%%", static_cast<unsigned>(SETTINGS.*(setting.valuePtr)));
      return buf;
    }
    if (setting.nameId == StrId::STR_TIME_TO_SLEEP) {
      if (SETTINGS.sleepTimeoutMinutes >= CrossPointSettings::SLEEP_TIMEOUT_NEVER_MINUTES) {
        return tr(STR_SLEEP_NEVER);
      }
      snprintf(buf, sizeof(buf), tr(STR_SLEEP_TIMER_VALUE_FORMAT),
               static_cast<unsigned int>(SETTINGS.*(setting.valuePtr)));
      return buf;
    }
    return std::to_string(SETTINGS.*(setting.valuePtr));
  }
  return "";
}

void SettingsActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getInstance().getMetrics();
  fui::ListProps props;
  const bool themed = prepareThemedRows(props);

  // rowItems_ (label/actionValue) was built by rebuildRowItems(); only the
  // live value text needs refreshing here, by assigning into the existing
  // rowValues_ strings (no vector growth).
  for (size_t i = 0; i < settings.size(); i++) {
    const auto& setting = settings[i];
    if (isToggle(setting) && (setting.valuePtr || setting.valueGetter)) {
      const bool checked = setting.valuePtr ? SETTINGS.*(setting.valuePtr) != 0 : setting.valueGetter() != 0;
      rowValues_[i].clear();
      GUI.setCheckboxRow(rowItems_[i], checked);
    } else {
      rowValues_[i] = settingValueText(setting);
      rowItems_[i].value = rowValues_[i].empty() ? nullptr : rowValues_[i].c_str();
    }
  }

  if (!themed) {
    // Content below the GUI.drawHeader band, above the button hints.
    screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                  static_cast<int16_t>(metrics.buttonHintsHeight), 0});
    screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
    props.items = rowItems_.data();
    props.count = static_cast<uint16_t>(rowItems_.size());
    props.action = ACTION_ROW;
    props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
    props.valueInset = 8;
    props.labelText = mappedInput.hasTouch() ? screen.theme().bodyText : screen.theme().smallText;
    props.labelText.maxLines = 2;
    syncListViewport(screen, props);
    screen.list(props);
    return;
  }

  setThemedListMargins(renderer, screen);

  if (hasFooterButton()) {
    const fui::Rect band = screen.takeBottom(static_cast<int16_t>(designToLogical(renderer, FOOTER_BAND)));
    const int pad = designToLogical(renderer, FOOTER_PAD);
    const fui::Rect button{static_cast<int16_t>(band.x + pad), static_cast<int16_t>(band.y + pad),
                           static_cast<int16_t>(band.width - 2 * pad), static_cast<int16_t>(band.height - 2 * pad)};
    fui::State state = fui::StateNormal;
    screen.frame().hit(button, ACTION_FOOTER, 0, fui::InputTouch, state);
    state = screen.frame().stateFor(ACTION_FOOTER, 0, state);
    const bool pressed = fui::hasState(state, fui::StateActive) || fui::hasState(state, fui::StateFocused);
    GUI.drawWideButton(renderer, Rect{button.x, button.y, button.width, button.height}, tr(STR_CHECK_UPDATES),
                       pressed);
  }

  props.items = rowItems_.data();
  props.count = static_cast<uint16_t>(rowItems_.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  // The last row keeps its line, as in the design.
  syncListViewport(screen, props);
  drawRows(screen, props, themed);
}

void SettingsActivity::drawFooter() {
  const int selected = nav.selected;
  const bool picker =
      selected >= 0 && selected < static_cast<int>(settings.size()) && !isToggle(settings[selected]);
  const auto labels =
      mappedInput.mapLabels(tr(STR_BACK), picker ? tr(STR_SELECT) : tr(STR_TOGGLE), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void SettingsActivity::render(RenderLock&& lock) {
  if (std::exchange(redrawPopupBackground, false) && optionPopup.isActive()) {
    renderer.clearScreen();
    drawChrome();
    renderUi();
  }
  if (optionPopup.processRender(renderer, mappedInput)) return;
  UiListActivity::render(std::move(lock));
}
