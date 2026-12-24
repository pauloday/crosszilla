#pragma once

#include <HalStorage.h>

#include "activities/Activity.h"
#include "components/UiAppHost.h"

class UsbDriveActivity final : public Activity, private UiAppHost {
 public:
  // `from`: the place that opened it, where it leads back.
  UsbDriveActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const navstrip::Place from)
      : Activity("UsbDrive", renderer, mappedInput), UiAppHost(renderer), returnTo_(from) {}

  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  navstrip::Place place() const override { return returnTo_; }
  bool preventAutoSleep() override { return state == State::Connected || (!startFailed && state == State::IoError); }
  bool requiresExclusiveStorageLoop() const override { return true; }

 private:
  using State = UsbDriveState;

  static constexpr unsigned long HOST_WAIT_TIMEOUT_MS = 5UL * 60UL * 1000UL;
  static constexpr unsigned long START_FAILURE_TIMEOUT_MS = 30UL * 1000UL;
  static constexpr unsigned long FORCED_DISCONNECT_TIMEOUT_MS = 1000UL;
  static constexpr unsigned long HOST_SUSPEND_TIMEOUT_MS = 2000UL;
  // Three of HalGPIO's 500 ms charger polls, so one bad reading does not end a copy.
  static constexpr unsigned long CABLE_OUT_TIMEOUT_MS = 1500UL;
  static constexpr unsigned long RENDER_WAIT_TIMEOUT_MS = 5000UL;

  static void driveScreen(UiScreen& screen, void* user);
  void buildDriveScreen(UiScreen& screen) const;
  void drawMessage() const;
  // Only a restart gives the card back to the reader.
  void leave();

  navstrip::Place returnTo_;
  State state = State::Unsupported;
  bool preparing = true;
  bool startFailed = false;
  bool restartRequested = false;
  bool forcedDisconnectRequested = false;
  bool hostSuspendPending = false;
  bool cableOutPending = false;
  unsigned long hostWaitStartedAt = 0;
  unsigned long startFailureStartedAt = 0;
  unsigned long forcedDisconnectRequestedAt = 0;
  unsigned long hostSuspendStartedAt = 0;
  unsigned long cableOutStartedAt = 0;
};
