#pragma once

#include "activities/Activity.h"
#include "btfiles/FileReceiver.h"

// Receives files over Bluetooth while it is open.
class BluetoothFilesActivity final : public Activity {
 public:
  BluetoothFilesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("BluetoothFiles", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return shown_.state == btfiles::State::Receiving; }

 private:
  btfiles::Status shown_;
  uint32_t shownAt_ = 0;
};
