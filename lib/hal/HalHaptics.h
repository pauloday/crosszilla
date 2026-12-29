#pragma once

#include <BoardConfig.h>  // FREEINK_CAP_HAPTIC

#include <cstdint>

#if FREEINK_CAP_HAPTIC && !CROSSPOINT_EMULATED
#include <HapticManager.h>
#endif

// Application-owned feedback policy; the SDK owns motor timing and PWM.
class HalHaptics {
  // The drive of the timer alarm: these select the Plus software PWM timings.
  static constexpr uint8_t alarmGain(uint8_t ms) { return ms < 40 ? 153 : ms < 60 ? 191 : 224; }
  // Each of the two pulses of a long press, 20 to 45 ms for a touch of 20 to 70 ms.
  static constexpr uint32_t longPressMs(uint8_t ms) { return ms <= 20 ? ms : 20 + (ms - 20) / 2; }

 public:
  static void longPress(bool enabled, uint8_t ms) {
#if FREEINK_CAP_HAPTIC && !CROSSPOINT_EMULATED
    if (!enabled) return;
    auto& motor = HapticManager::getInstance();
    motor.setEnabled(true);
    motor.setIntensity(255);
    // A double pulse distinguishes recognition from the initial touch pulse.
    // The SDK copies the pattern and plays it without blocking input.
    const HapticManager::Step pattern[] = {{longPressMs(ms), 255}, {55, 0}, {longPressMs(ms), 255}};
    if (motor.begin()) motor.play(pattern, 3);
#else
    (void)enabled;
    (void)ms;
#endif
  }

  // A timer that is up. Longer than any feedback, so that it is felt through a table or a bag.
  static void alarm(uint8_t ms) {
#if FREEINK_CAP_HAPTIC && !CROSSPOINT_EMULATED
    auto& motor = HapticManager::getInstance();
    motor.setEnabled(true);
    motor.setIntensity(alarmGain(ms));
    static constexpr HapticManager::Step pattern[] = {{350, 255}, {150, 0}, {350, 255}};
    if (motor.begin()) motor.play(pattern, 3);
#else
    (void)ms;
#endif
  }

  // `ms`: how long the motor runs, at full drive.
  static void feedback(bool enabled, bool pressed, uint8_t ms) {
#if FREEINK_CAP_HAPTIC && !CROSSPOINT_EMULATED
    auto& motor = HapticManager::getInstance();
    motor.setEnabled(enabled);
    // Initialize lazily: Off does not allocate a timer or attach PWM.
    if (enabled && pressed && motor.begin()) {
      motor.setIntensity(255);
      motor.pulse(ms);
    }
#else
    (void)enabled;
    (void)pressed;
    (void)ms;
#endif
  }
};
