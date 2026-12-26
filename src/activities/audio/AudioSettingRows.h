#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "audio/AudioOutput.h"

class OptionPopup;

// The rows of the audio settings, for the screens that have them (the settings list, and the audio settings that the
// player opens): where the sound goes, how loud it starts, and the Bluetooth headphones.
class AudioSettingRows {
 public:
  // `changed` runs after a choice: call rebuild() and draw. `findDevices` opens the list of Bluetooth devices.
  AudioSettingRows(OptionPopup& popup, std::function<void()> changed, std::function<void()> findDevices)
      : popup_(popup), changed_(std::move(changed)), findDevices_(std::move(findDevices)) {}

  struct Text {
    std::string title;
    std::string value;
    const char* heading = nullptr;
  };

  // The render task reads the rows: hold the render lock while a screen shows them.
  void rebuild();
  int count() const { return count_; }
  Text text(int index) const;
  // What row `index` is, on every start the same number.
  int key(int index) const { return static_cast<int>(items_[index]); }
  void activate(int index);
  // Loop task. True: the link to the headphones changed, so rebuild() and draw.
  bool poll();

 private:
  enum class Item : uint8_t { Output, Volume, Device, Find, Forget };
  void chooseOutput(audio::OutputRoute route);
  void pickOutput();
  void pickVolume();

  static constexpr int MAX = 8;
  OptionPopup& popup_;
  std::function<void()> changed_;
  std::function<void()> findDevices_;
  Item items_[MAX] = {};
  int count_ = 0;
  uint32_t shown_ = 0;
  uint32_t polledAt_ = 0;
  uint32_t drawnAt_ = 0;
};
