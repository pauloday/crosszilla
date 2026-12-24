#pragma once

#include <Arduino.h>
#include <InputManager.h>

class HalGPIO {
#if CROSSPOINT_EMULATED == 0
  InputManager inputMgr;
#endif

  bool lastUsbConnected = false;
  bool usbStateChanged = false;
  uint8_t previousCapacitivePageButtons = 0;
  bool capacitivePagePressed = false;
  bool tapCancelled = false;

 public:
  HalGPIO() = default;

  // Start button GPIO and setup SPI for screen and SD card
  void begin();
  void prepareForDeepSleep();

  // Button input methods
  void update();
  bool isPressed(uint8_t buttonIndex) const;
  bool isPowerButtonPhysicallyPressed() const {
#if CROSSPOINT_EMULATED == 0
    return inputMgr.isPowerButtonPhysicallyPressed();
#else
    return isPressed(BTN_POWER);
#endif
  }
  bool wasPressed(uint8_t buttonIndex) const;
  bool wasAnyPressed() const;
  bool wasReleased(uint8_t buttonIndex) const;
  bool wasAnyReleased() const;
  unsigned long getHeldTime() const;
  unsigned long getPowerButtonHeldTime() const;
  // True when any button contact is closed right now, read straight from the
  // hardware (the power key or a button GPIO), without going through the debounced state.
  // Cheap enough to call every few ms.
  bool rawInputActive();
  // Any finger on the screen, also one whose gestures are ignored.
  bool isTouchDown() const { return inputMgr.isTouchPressed(); }
  // True once since the last call if the touch controller signalled a report
  // (GT911 INT edge). Lets an idle wait end on a touch as it does on a button.
  bool hasTouch() const;
  // Capacitive Home key reported by the touch controller. The tap
  // event fires on release and excludes a long hold.
  bool wasHomeKeyPressed() const;
  bool wasHomeKeyTapped() const;
  bool wasHomeKeyLongPressed() const;
  bool wasTouchTap(float& nx, float& ny) const;
  bool wasTouchDown(float& nx, float& ny) const;
  bool wasCapacitivePagePressed() const { return capacitivePagePressed; }
  bool isCapacitivePagePressed(uint8_t buttonIndex) const {
    return buttonIndex < 8 && (previousCapacitivePageButtons & (1u << buttonIndex)) != 0;
  }
  // Raw release edge, reported even when the contact was not a tap (swipe end,
  // drag-off). Snapshot builders forward it so interaction routing can clear
  // pressed state.
  bool wasTouchReleased() const;
  bool isTouchTapCandidate(float& nx, float& ny, unsigned long& heldMs) const;
  bool isTouchHeldAt(float& nx, float& ny) const;
  // On the release edge: where the finger was last.
  bool wasTouchReleasedAt(float& nx, float& ny) const { return inputMgr.wasTouchReleasedAt(nx, ny); }
  // The current contact is neither a tap nor a long press any more. It can still become a swipe.
  void cancelTap() { tapCancelled = true; }
  // One-shot long-press, fired by the SDK classifier while the finger is still
  // down (stationary contact held past its threshold). Position = touch-down
  // point. Callers that act on it should suppressTouchContact() so the lift
  // cannot also tap.
  bool wasTouchLongPress(float& nx, float& ny) const;
  // Ignore the remainder of the current contact (its continued hold and its
  // release edge). Self-clears once the contact ends.
  void suppressTouchContact();
  void discardBufferedTouch() { inputMgr.discardBufferedTouch(); }
  uint32_t touchFrameTime() const { return inputMgr.touchFrameTime(); }
  // Each finger as it lands, for typing; see InputManager::takeTouchContact().
  bool takeTouchContact(float& nx, float& ny) { return inputMgr.takeTouchContact(nx, ny); }
  unsigned long lastTouchHeldMs() const;
  bool wasSwipe(float& nxStart, float& nyStart, float& nxEnd, float& nyEnd) const;
  // Two-finger pinch on release: scale < 1 pinched in, > 1 spread apart.
  bool wasPinch(float& scale) const;
  // From when a second finger joins one that is down until both are up: where they were at first.
  bool isTouchPairHeld(float& nx1, float& ny1, float& nx2, float& ny2) const {
    return inputMgr.isTouchPairHeld(nx1, ny1, nx2, ny2);
  }
  // The same, but where they are now.
  bool touchPairAt(float& nx1, float& ny1, float& nx2, float& ny2) const {
    return inputMgr.touchPairAt(nx1, ny1, nx2, ny2);
  }
  // Then once: scale < 1 closer together, > 1 further apart, 1 as they were.
  bool wasTouchPairReleased(float& scale) const { return inputMgr.wasTouchPairReleased(scale); }
  bool wasTouchActivity() const;

  // Check if USB is connected
  bool isUsbConnected() const;

  // Returns true once per edge (plug or unplug) since the last update()
  bool wasUsbStateChanged() const;

  enum class WakeupReason { PowerButton, AfterFlash, Other };

  WakeupReason getWakeupReason() const;

  // Button indices
  static constexpr uint8_t BTN_BACK = 0;
  static constexpr uint8_t BTN_CONFIRM = 1;
  static constexpr uint8_t BTN_LEFT = 2;
  static constexpr uint8_t BTN_RIGHT = 3;
  static constexpr uint8_t BTN_UP = 4;
  static constexpr uint8_t BTN_DOWN = 5;
  static constexpr uint8_t BTN_POWER = 6;
};

extern HalGPIO gpio;
