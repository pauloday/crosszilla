#pragma once

#include <BoardConfig.h>  // FREEINK_CAP_HAPTIC

#include <atomic>
#include <cstdint>

#if FREEINK_CAP_HAPTIC && !CROSSPOINT_EMULATED
#include <HapticManager.h>
#endif

// Application-owned feedback policy; the SDK owns motor timing and PWM.
class HalHaptics {
  // Persisted Low, Medium and High gains also select the Plus software PWM timings.
  static constexpr uint8_t gain(uint8_t level) { return level == 0 ? 153 : level == 1 ? 191 : 224; }
  // Stock Plus tap durations. Long presses keep their double-pulse pattern.
  static uint32_t pulseMs(uint8_t level) { return level == 0 ? 35 : level == 1 ? 50 : 70; }

  // The vibration test screen is open: only testPulse() moves the motor.
  static inline std::atomic<bool> testing_{false};

 public:
  static void setTesting(bool on) { testing_ = on; }

  // One push of `ms` at full drive, whatever the vibration settings are.
  static void testPulse(uint32_t ms) {
#if FREEINK_CAP_HAPTIC && !CROSSPOINT_EMULATED
    auto& motor = HapticManager::getInstance();
    motor.setEnabled(true);
    motor.setIntensity(255);
    if (motor.begin()) motor.pulse(ms);
#else
    (void)ms;
#endif
  }

  static void longPress(bool enabled, uint8_t intensity) {
#if FREEINK_CAP_HAPTIC && !CROSSPOINT_EMULATED
    if (!enabled || testing_) return;
    auto& motor = HapticManager::getInstance();
    motor.setEnabled(true);
    motor.setIntensity(gain(intensity));
    // A double pulse distinguishes recognition from the initial touch pulse.
    // The SDK copies this fixed pattern and plays it without blocking input.
    static constexpr HapticManager::Step pattern[] = {{45, 255}, {55, 0}, {45, 255}};
    if (motor.begin()) motor.play(pattern, 3);
#else
    (void)enabled;
    (void)intensity;
#endif
  }

  // A timer that is up. Longer than any feedback, so that it is felt through a table or a bag.
  static void alarm(uint8_t intensity) {
#if FREEINK_CAP_HAPTIC && !CROSSPOINT_EMULATED
    auto& motor = HapticManager::getInstance();
    motor.setEnabled(true);
    motor.setIntensity(gain(intensity));
    static constexpr HapticManager::Step pattern[] = {{350, 255}, {150, 0}, {350, 255}};
    if (motor.begin()) motor.play(pattern, 3);
#else
    (void)intensity;
#endif
  }

  static void feedback(bool enabled, bool pressed, uint8_t intensity) {
#if FREEINK_CAP_HAPTIC && !CROSSPOINT_EMULATED
    if (testing_) return;
    auto& motor = HapticManager::getInstance();
    motor.setEnabled(enabled);
    // Initialize lazily: Off does not allocate a timer or attach PWM.
    if (enabled && pressed && motor.begin()) {
      motor.setIntensity(gain(intensity));
      motor.pulse(pulseMs(intensity));
    }
#else
    (void)enabled;
    (void)pressed;
    (void)intensity;
#endif
  }
};
