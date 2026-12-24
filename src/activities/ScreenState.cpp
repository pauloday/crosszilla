#include "ScreenState.h"

#include <HalStorage.h>
#include <Logging.h>
#include <PersistableStore.h>

#include <algorithm>

#include "ActivityManager.h"
#include "components/OptionPopup.h"

namespace screenstate {
namespace {
constexpr char PATH[] = "/.crosspoint/screens.json";
OptionPopup* sheet_ = nullptr;
}  // namespace

void sheetShown(OptionPopup* sheet) { sheet_ = sheet; }

void sheetGone(const OptionPopup* sheet) {
  if (sheet_ == sheet) sheet_ = nullptr;
}

OptionPopup* openSheet() { return sheet_ && sheet_->isActive() ? sheet_ : nullptr; }

void noteChoice(const int index) { activityManager.noteChoice(index); }

bool canReturnTo(const std::string& screen) {
  static constexpr const char* const NO_RETURN[] = {"AudioDevices",
                                                    "AudioSleep",
                                                    "AudioTransfer",
                                                    "Boot",
                                                    "CalibreConnect",
                                                    "ClockSync",
                                                    "Crash",
                                                    "CrossPointWebServer",
                                                    "FullScreenMessage",
                                                    "KOReaderAuth",
                                                    "KOReaderSync",
                                                    "NetworkModeSelection",
                                                    "OtaUpdate",
                                                    "PluginHubInstall",
                                                    "SdFirmwareUpdate",
                                                    "Sleep",
                                                    "UsbDrive",
                                                    "WifiSelection"};
  return std::none_of(std::begin(NO_RETURN), std::end(NO_RETURN),
                      [&screen](const char* name) { return screen == name; });
}

bool write(const JsonDocument& doc) { return PersistableStoreBase::writeDocToFile(PATH, doc); }

bool read(JsonDocument& doc) { return Storage.exists(PATH) && PersistableStoreBase::readDocFromFile(PATH, doc); }

bool take(JsonDocument& doc) {
  if (!Storage.exists(PATH)) return false;
  const bool good = read(doc);
  // Kept when it cannot be removed, a bad screen would open on every start.
  return Storage.remove(PATH) && good;
}

void discard() {
  if (Storage.exists(PATH)) Storage.remove(PATH);
}

void toJson(const Steps& steps, JsonArray out) {
  for (const Step& step : steps) {
    JsonArray item = out.add<JsonArray>();
    item.add(static_cast<uint8_t>(step.kind));
    item.add(step.index);
    if (!step.what.empty()) item.add(step.what);
  }
}

Steps fromJson(const JsonArrayConst in) {
  Steps steps;
  for (const JsonArrayConst item : in) {
    const int kind = item[0] | -1;
    if (kind < 0 || kind > static_cast<int>(Step::Kind::Choice)) return {};
    steps.push_back({static_cast<Step::Kind>(kind), item[1] | 0, item[2] | ""});
  }
  return steps;
}

}  // namespace screenstate
