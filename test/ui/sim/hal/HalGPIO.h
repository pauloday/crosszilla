#pragma once
#include <Arduino.h>
#include <BatteryMonitor.h>
#include <BoardConfig.h>
#include <InputManager.h>

// One finger and the five keys. sim::touchDown() and the others move them.
class HalGPIO {
 public:
  void begin() {}
  void update();
  void prepareForDeepSleep() {}

  bool isPressed(uint8_t button) const;
  bool wasPressed(uint8_t button) const;
  bool wasReleased(uint8_t button) const;
  bool wasAnyPressed() const;
  bool wasAnyReleased() const;
  unsigned long getHeldTime() const;
  unsigned long getPowerButtonHeldTime() const;
  bool isPowerButtonPhysicallyPressed() const { return isPressed(BTN_POWER); }
  bool rawInputActive() const { return isTouchDown() || wasAnyPressed(); }
  bool wasCapacitivePagePressed() const;
  bool isCapacitivePagePressed(uint8_t button) const;

  bool hasTouch() const { return true; }
  bool isTouchDown() const;
  bool wasHomeKeyPressed() const;
  bool wasHomeKeyTapped() const;
  bool wasHomeKeyLongPressed() const;
  bool wasTouchTap(float& nx, float& ny) const;
  bool wasTouchDown(float& nx, float& ny) const;
  bool wasTouchReleased() const;
  bool wasTouchReleasedAt(float& nx, float& ny) const;
  bool isTouchTapCandidate(float& nx, float& ny, unsigned long& heldMs) const;
  bool isTouchHeldAt(float& nx, float& ny) const;
  bool wasTouchLongPress(float& nx, float& ny) const;
  void cancelTap();
  void suppressTouchContact();
  void discardBufferedTouch() {}
  uint32_t touchFrameTime() const { return millis(); }
  unsigned long lastTouchHeldMs() const;
  bool wasSwipe(float& nxStart, float& nyStart, float& nxEnd, float& nyEnd) const;
  bool wasPinch(float&) const { return false; }
  bool wasTouchActivity() const;

  bool isUsbConnected() const;
  bool wasUsbStateChanged() const;

  enum class WakeupReason { PowerButton, AfterFlash, Other };
  WakeupReason getWakeupReason() const;

  static constexpr uint8_t BTN_BACK = 0;
  static constexpr uint8_t BTN_CONFIRM = 1;
  static constexpr uint8_t BTN_LEFT = 2;
  static constexpr uint8_t BTN_RIGHT = 3;
  static constexpr uint8_t BTN_UP = 4;
  static constexpr uint8_t BTN_DOWN = 5;
  static constexpr uint8_t BTN_POWER = 6;
};

extern HalGPIO gpio;
