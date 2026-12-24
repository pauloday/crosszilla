#pragma once
#include <I18n.h>
#include <VectorFontSupport.h>

#include <atomic>
#include <functional>
#include <span>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "SettingsSection.h"
#include "activities/UiListActivity.h"
#include "components/OptionPopup.h"

enum class SettingType { TOGGLE, ENUM, ACTION, VALUE, STRING };

enum class SettingAction {
  None,
  ClockSettings,
  KOReaderSync,
  OPDSBrowser,
  Network,
  Bluetooth,
  ClearCache,
  RefreshLibrary,
  CheckForUpdates,
  SdFirmwareUpdate,
  Language,
  KeyboardLayouts,
  UiFont,
  UiFontScale,
  ControlsSide,
  ControlsHaptic,
  OpenUiFont,
  OpenSleepScreen,
  OpenAutoWarmth,
  OpenScreenOffset,
  About,
#if FREEINK_DEVICE_EEGO_A4
  CalibrateDisplay,
#endif
};

struct SettingInfo {
  StrId nameId;
  SettingType type;
  uint8_t CrossPointSettings::* valuePtr = nullptr;
  std::vector<StrId> enumValues;
  std::span<const StrId> staticEnumValues;
  std::vector<std::string> enumStringValues;  // runtime alternative to StrId enumValues (for SD card fonts etc.)
  SettingAction action = SettingAction::None;

  struct ValueRange {
    uint8_t min;
    uint8_t max;
    uint8_t step;
  };
  ValueRange valueRange = {};

  const char* key = nullptr;             // JSON API key (nullptr for ACTION types)
  StrId category = StrId::STR_NONE_OPT;  // Category for web UI grouping
  bool obfuscated = false;               // Save/load via base64 obfuscation (passwords)
  bool inTextSettings = false;           // Surfaced in the Text Settings screen; hidden from the flat Reader list

  bool deviceHidden = false;  // Persisted and on the web page, but no row on the device (another screen owns it)
  bool webHidden = false;  // Persisted normally, but omitted from the generic Web Settings API

  // Direct char[] string fields (for settings stored in CrossPointSettings)
  size_t stringOffset = 0;
  size_t stringMaxLen = 0;

  // Dynamic accessors (for settings stored outside CrossPointSettings, e.g. KOReaderCredentialStore)
  std::function<uint8_t()> valueGetter;
  std::function<void(uint8_t)> valueSetter;
  std::function<std::string()> stringGetter;
  std::function<void(const std::string&)> stringSetter;

  SettingInfo& withObfuscated() {
    obfuscated = true;
    return *this;
  }

  SettingInfo& withTextSettings() {
    inTextSettings = true;
    return *this;
  }

  SettingInfo& withDeviceHidden() {
    deviceHidden = true;
    return *this;
  }

  SettingInfo& withWebHidden() {
    webHidden = true;
    return *this;
  }

  std::span<const StrId> enumLabels() const {
    return staticEnumValues.empty() ? std::span<const StrId>(enumValues) : staticEnumValues;
  }

  static SettingInfo Toggle(StrId nameId, uint8_t CrossPointSettings::* ptr, const char* key = nullptr,
                            StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::TOGGLE;
    s.valuePtr = ptr;
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo Enum(StrId nameId, uint8_t CrossPointSettings::* ptr, std::vector<StrId> values,
                          const char* key = nullptr, StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::ENUM;
    s.valuePtr = ptr;
    s.enumValues = std::move(values);
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo StaticEnum(StrId nameId, uint8_t CrossPointSettings::* ptr, std::span<const StrId> values,
                                const char* key = nullptr, StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::ENUM;
    s.valuePtr = ptr;
    s.staticEnumValues = values;
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo Action(StrId nameId, SettingAction action) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::ACTION;
    s.action = action;
    return s;
  }

  static SettingInfo Value(StrId nameId, uint8_t CrossPointSettings::* ptr, const ValueRange valueRange,
                           const char* key = nullptr, StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::VALUE;
    s.valuePtr = ptr;
    s.valueRange = valueRange;
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo String(StrId nameId, const char* ptr, size_t maxLen, const char* key = nullptr,
                            StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::STRING;
    s.stringOffset = (size_t)ptr - (size_t)&SETTINGS;
    s.stringMaxLen = maxLen;
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo DynamicEnum(StrId nameId, std::vector<StrId> values, std::function<uint8_t()> getter,
                                 std::function<void(uint8_t)> setter, const char* key = nullptr,
                                 StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::ENUM;
    s.enumValues = std::move(values);
    s.valueGetter = std::move(getter);
    s.valueSetter = std::move(setter);
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo DynamicString(StrId nameId, std::function<std::string()> getter,
                                   std::function<void(const std::string&)> setter, const char* key = nullptr,
                                   StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::STRING;
    s.stringGetter = std::move(getter);
    s.stringSetter = std::move(setter);
    s.key = key;
    s.category = category;
    return s;
  }
};

// The page a SettingsActivity shows: a section's own rows (Root), or one of
// the small screens a row of it opens.
enum class SettingsGroup : uint8_t { Root, Haptic, UiFont, SleepScreen, AutoWarmth };

// The rows of one SettingsSection (Figma "Settings / <section>"): Kaft list rows
// with the value or a toggle at the right. A toggle flips on tap; a row with
// choices opens a full-screen radio list (ButtonChoiceActivity); other rows open
// their screen. The list scrolls.
class SettingsActivity final : public UiListActivity {
  static constexpr freeink::ui::ActionId ACTION_FOOTER = ACTION_USER;

  const SettingsSection section;
  const SettingsGroup group;
  std::vector<SettingInfo> settings;

  // The clear cache confirmation and the UI font error message.
  OptionPopup optionPopup;
  bool redrawPopupBackground = false;

  // Row structure (label/actionValue), rebuilt only when the setting list
  // changes; rowValues_ holds the live value text, refreshed every
  // buildScreen() by assigning into the existing strings.
  std::vector<std::string> rowValues_;
  std::vector<freeink::ui::ListItem> rowItems_;

  // Warmth in the Auto warmth header; the schedule can move it while the screen is open.
  std::atomic<uint8_t> shownWarmth_{0};

  // Choice made on a radio list, applied when it returns (-1 = none).
  int pendingChoice_ = -1;
  std::vector<std::string> fontChoices_;
  // Sleep screen labels, for the Display row's "Cover, crop" value.
  std::span<const StrId> sleepScreenLabels_;

  void rebuildSettings();
  void rebuildRowItems();
  void activateSetting(int index);
  // `defaultIndex` marks that row with "Default" (-1 = none).
  void openChoice(StrId title, std::vector<StrId> labels, int current, std::function<void(int)> apply,
                  int defaultIndex = -1);
  void openGroup(SettingsGroup target);
  void applyUiFont(int choice);
  void applyUiFontScale(int choice);
  void openValueChoice(const SettingInfo& setting);
  void openSleepTimeoutPicker();
  void confirmClearCache();
  void clearReadingCache();
  void syncQuickResumeTimeoutForSleepScreen(bool sleepScreenChanged, bool quickResumeTimeoutChanged);
  bool hasFooterButton() const;
  std::string settingValueText(const SettingInfo& setting) const;

  int listCount() const override { return static_cast<int>(rowItems_.size()); }
  bool rowValueMedium(int) const override { return true; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  bool handleCustomInput() override;
  const char* headerTitle() const override;
  void drawChrome() override;
  void drawFooter() override;

 public:
  SettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, SettingsSection section,
                   SettingsGroup group = SettingsGroup::Root);
  void onEnter() override;
  void render(RenderLock&& lock) override;
};
