#pragma once

#include <I18n.h>
#include <string>

#include "activities/Activity.h"
#include "network/CardSync.h"
#include "network/OtaUpdater.h"

// Check for updates, the round arrows on the files screen. One tap does all of it: the files of the library's git
// repository that changed (CardSync), then the firmware, from the library's own firmware.bin if a new one came with it,
// else from the project's newest release. New firmware restarts the reader.
class OtaUpdateActivity : public Activity {
  enum class State { WifiSelection, Running, Installing, Ended };

  State state = State::WifiSelection;
  OtaUpdater updater;
  bool cancelled = false;
  uint32_t polledAt = 0;
  uint32_t shownAt = 0;

  // What render() draws. percent -1: no bar.
  std::string title;
  std::string body;
  int percent = -1;

  void runUpdate();
  CardSync::Result syncLibrary(bool& firmwareChanged, size_t& changed);
  // Both restart the reader when they succeed; otherwise the reason is in `error`.
  void installFromCard(std::string& error);
  void installRelease(std::string& error);
  void show(State newState, std::string newTitle, std::string newBody, int newPercent = -1);
  void showPercent(int newPercent, std::string newBody);
  bool pollCancel();
  void restart();

 public:
  explicit OtaUpdateActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : Activity("OtaUpdate", renderer, mappedInput) {}
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  const char* wifiUse() const override { return tr(STR_CHECK_UPDATES); }
  bool preventAutoSleep() override { return state == State::Running || state == State::Installing; }
  bool skipLoopDelay() override { return true; }  // Prevent power-saving mode
};
