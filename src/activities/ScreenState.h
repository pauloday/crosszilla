#pragma once

#include <ArduinoJson.h>

#include <cstdint>
#include <string>
#include <vector>

class OptionPopup;

// What the reader keeps of the open screens while it is off, so that it starts where it was left: every screen of the
// stack, what is open over it, and what was typed.
//
// A sheet or a screen opened from another one reports back to it through a callback, which cannot be stored. So each
// screen remembers the steps that opened what is over it, and takes them again on start: the callbacks are then the
// real ones.
//
// The manager drives this: ActivityManager::keepScreens() and restoreScreens(). A screen takes part with
// Activity::saveState(), restoreState(), restoreMenu(), settle() and repeat().
namespace screenstate {

struct Step {
  enum class Kind : uint8_t {
    Row,        // a tap on row `index` of a list
    LongPress,  // a long press on it
    Action,     // something of the screen's own: its number is the screen's
    Quick,      // a screen of the quick settings
    Choice      // option `index` of the sheet that the steps before opened
  };
  Kind kind = Kind::Row;
  int32_t index = 0;
  std::string what;  // the item it was about (a title or path), to find it again or to see that it is gone
};
using Steps = std::vector<Step>;

// The sheets report here (loop task). The one that is open, or null.
void sheetShown(OptionPopup* sheet);
void sheetGone(const OptionPopup* sheet);
OptionPopup* openSheet();
void noteChoice(int index);

// Screens that cannot be entered again on their own: a running connection, transfer or update. The reader starts with
// the screen under them.
bool canReturnTo(const std::string& screen);

bool write(const JsonDocument& doc);
bool read(JsonDocument& doc);
// Reads the kept screens and forgets them, so that a screen that fails to open is not tried again on the next start.
bool take(JsonDocument& doc);
void discard();

void toJson(const Steps& steps, JsonArray out);
Steps fromJson(JsonArrayConst in);

}  // namespace screenstate
