#pragma once

#include <HalGPIO.h>

#include "util/HomeButtonInput.h"
#include "util/PowerButtonClickInput.h"
#include "util/PowerButtonInput.h"
#include "util/RemoteButtonInput.h"

class CrossPointSettings;
class GfxRenderer;
namespace freeink {
namespace ui {
enum class ScreenEdge : uint8_t;
}
}  // namespace freeink

class MappedInputManager {
 public:
  // Delay for legacy tap-candidate selection and the keyboard's hold router.
  // FUI uses wasScreenTouchPressed() directly so pressed feedback is not held
  // back by this dwell. The keyboard subtracts it from its long-press thresholds.
  static const unsigned long TOUCH_DOWN_SELECT_DELAY_MS;

  enum class Button {
    Back,
    Confirm,
    Left,
    Right,
    Up,
    Down,
    Power,
    PageBack,
    PageForward,
    NavNext,
    NavPrevious,
    ScreenLeft,
    ScreenRight,
    ScreenUp,
    ScreenDown
  };
  enum class SwipeDir { None, Left, Right, Up, Down };

  MappedInputManager(HalGPIO& gpio, const GfxRenderer& renderer) : gpio(gpio), renderer(renderer) {}

  // Blocking transfer loops pump physical input themselves. Defer configured
  // Home-key actions so the next main-loop pass can dispatch them, while the
  // current action remains available for immediate Home cancellation.
  void update(bool deferHomeButtonAction = false) const;
  bool powerSleepClick() const { return powerSleepFrame; }
  bool wasPowerSingleClick() const {
    return powerSingleClickFrame || (wasReleased(Button::Power) && wasShortPowerReleased());
  }
  void resetPowerButtonInput() const {
    powerButtonClickInput.reset();
    powerSingleClickFrame = false;
    powerSleepFrame = false;
    deferredPowerSleepFrame = false;
  }
  bool isPowerHeld() const {
#ifdef SIMULATOR
    return gpio.isPressed(HalGPIO::BTN_POWER);
#else
    return gpio.isPressed(HalGPIO::BTN_POWER) || gpio.isPowerButtonPhysicallyPressed();
#endif
  }
  void beginPowerInput(bool suppressHold, bool held) {
    powerButtonInput.begin(suppressHold, held);
    resetPowerButtonInput();
  }
  bool wasShortPowerReleased() const {
    return gpio.wasReleased(HalGPIO::BTN_POWER) && powerButtonInput.wasShortReleased();
  }
  bool powerSleepRequested() const { return powerButtonInput.shouldSleep(); }
  bool wasPowerReleaseConsumed() const { return powerButtonInput.wasReleaseConsumed(); }
  void consumePowerGesture() const {
    powerButtonInput.consume();
    resetPowerButtonInput();
  }
  bool suppressPowerAfterRestart() const { return isPowerHeld() && powerButtonInput.suppressesHold(); }
  bool injectRemoteClick(RemoteButton button);
  bool hasRemoteClick() const { return remoteInput.button != RemoteButton::None; }
  bool wasPressed(Button button) const;
  bool wasReleased(Button button) const;
  // One-shot threshold event while the button is down; consumes its release.
  bool wasLongPressed(Button button, unsigned long thresholdMs) const;
  bool consumeSuppressedRelease() const;
  bool isPressed(Button button) const;
  bool hasTouch() const;
  // Ownership changed: queued touches must not activate the incoming screen.
  void discardBufferedTouch() const;
  bool wasScreenTapped(int& x, int& y) const;
  // Immediate press edge for drag handles, without the row-selection dwell.
  bool wasScreenTouchPressed(int& x, int& y) const;
  bool wasScreenTouchDown(int& x, int& y) const;
  // For typing: takes the next finger that has landed, also while another one is still down. False when
  // there is none, and always on boards whose touch controller cannot tell; there, use wasScreenTapped().
  // The lift is still reported as a tap when it was the only finger.
  bool takeScreenContact(int& x, int& y) const;
  // One-shot long-press from the SDK touch classifier, fired WHILE the finger
  // is still down (stationary contact held past the SDK threshold). Consuming
  // it suppresses the remainder of the contact — its continued hold and its
  // release edge — so the ensuing finger lift can't also tap-dismiss the popup
  // the long-press opened. The SDK owns that latch and self-clears it once the
  // contact ends.
  bool wasScreenLongPress(int& x, int& y) const;
  // Two-finger pinch on release (multi-touch boards): scale < 1 in, > 1 out.
  bool wasPinch(float& scale) const { return gpio.wasPinch(scale); }
  // From when a second finger joins one that is down, also one that was dragging, until both are up: where they were at
  // first, the one that was there before first. wasPinch() wants both to land together.
  bool isTouchPairHeld(int& x1, int& y1, int& x2, int& y2) const;
  // The same, but where they are now.
  bool touchPairAt(int& x1, int& y1, int& x2, int& y2) const;
  // Then once: scale < 1 closer together, > 1 further apart, 1 as they were.
  bool wasTouchPairReleased(float& scale) const;
  bool isScreenTouchHeld(int& x, int& y) const;
  // The same, and in the pass in which the finger lifts: where it was last.
  bool lastScreenTouch(int& x, int& y) const;
  // The finger left what it landed on: no tap and no long press comes from this contact.
  void cancelTap() const { gpio.cancelTap(); }
  // The finger that is down has done its work: nothing more comes from it, and its lift is no tap on what it opened.
  void suppressTouchContact() const { gpio.suppressTouchContact(); }
  // Raw release edge, also true when the contact ended in a swipe or drag-off
  // (which wasScreenTapped never reports). InputSnapshot builders forward it
  // off-target so FreeInkUI routing clears its pressed-element state.
  bool wasScreenTouchReleased() const;

  // Combined touch interaction for a band of equal rows with caller-supplied
  // geometry — the shared hit-test for lists the theme helpers above do not
  // cover (custom row heights, option prompts, menus). Down = a held
  // tap-candidate is on a row (update the selection highlight); Tap = a tap
  // released on one (activate). rowHeight limits the hit to the top rowHeight
  // px of each step (0 = the full step, no gap band).
  enum class RowTouch : uint8_t { None, Down, Tap };

  // travelY: vertical distance the finger moved, in screen pixels (never negative).
  SwipeDir wasSwipe(int* startX = nullptr, int* startY = nullptr, int* travelY = nullptr) const;
  // Back = left-to-right swipe anchored at the left edge. Public so swipe-mode
  // page turns (reader) can exclude it from a plain SwipeDir::Right.
  bool wasBackGesture() const;
  // A tap on the header back button alone (not the edge swipe).
  bool wasHeaderBackTap() const;
  // A short Home-key tap exits; a bottom-edge swipe is intentionally unused.
  // The reader menu remains on its existing top-edge gesture and middle tap.
  bool wasHomeGesture() const;
  // Configured one-frame action, independent of the gesture that triggered it.
  HomeButtonAction homeButtonAction() const { return homeAction; }
  void resetHomeButtonInput() const {
    homeButtonInput.reset();
    shortcutKey.input.reset();
    for (auto& key : frontKeys) key.input.reset();
    deferredHomeAction = HomeButtonAction::Ignore;
  }
  bool wasMenuGesture() const;
  // Top-edge down-swipe opens the control center on touch boards.
  // ActivityManager consumes it before activity input.
  bool wasLightPanelGesture() const;
  unsigned long getHeldTime() const;

  // True when the control axis is flipped relative to the physical buttons: always on touch boards,
  // or when button-only boards opt in, while the screen is currently INVERTED / LANDSCAPE_CCW.
  [[nodiscard]] bool isNavDirectionSwapped() const;

 private:
  HalGPIO& gpio;
  // Logical-to-physical button mapping depends on what the user is actually looking at: when the
  // screen is rendered rotated, the directional buttons must flip to match. The renderer is the only
  // authority on the *live* orientation (the reader rotates it and restores portrait on exit), so we
  // read it here instead of CrossPointSettings.orientation, which is just the persisted reader
  // preference and stays "rotated" even while portrait UI like home/settings is on screen.
  const GfxRenderer& renderer;

  // A key whose tap, double tap and long press each have an action.
  struct GestureKey {
    HomeButtonInput input;
    bool longFired = false;
  };
  HomeButtonAction updateGestureKey(GestureKey& key, uint8_t hardwareButton,
                                    uint8_t CrossPointSettings::* const* fields) const;
  // Left or Right for a page action of a front key.
  Button frontPageButton(HomeButtonAction action) const;
  bool isFrontPageClick(Button button) const;
  Button mapScreenDirection(Button button) const;
  bool areSidePageButtonsSwapped() const;
  bool mapButton(Button button, bool (HalGPIO::*fn)(uint8_t) const) const;
  // SDK edge classification (fui::edgeSwipe) + the shared decode/held-time
  // bookkeeping; the wrappers below give each edge its board meaning.
  bool wasEdgeSwipe(freeink::ui::ScreenEdge edge) const;
  bool wasTopEdgeDownSwipe() const;
  // Fetch the pending swipe (if any) and map both endpoints to logical screen coords
  bool decodeSwipe(int& sx, int& sy, int& ex, int& ey) const;
  bool wasPowerConfirmClick() const;
  void rememberTouchHeldTime() const;
  void suppressNextRelease(Button button) const;

#ifdef SIMULATOR
  mutable bool simContactTaken = false;  // see takeScreenContact()
#endif
  mutable RemoteButtonInput remoteInput;
  mutable HomeButtonInput homeButtonInput;
  // Metalio E-Ink4-Plus side shortcut key (BOOT, read as BTN_CONFIRM).
  mutable GestureKey shortcutKey;
  mutable GestureKey frontKeys[2];  // the keys right of Home, left one first
  // This frame's page turn by a front key that also has a double tap or a long press.
  mutable HomeButtonAction frontPageAction = HomeButtonAction::Ignore;
  mutable PowerButtonInput powerButtonInput;
  mutable PowerButtonClickInput powerButtonClickInput;
  mutable bool powerSingleClickFrame = false;
  mutable bool powerSleepFrame = false;
  mutable bool deferredPowerSleepFrame = false;
  mutable HomeButtonAction homeAction = HomeButtonAction::Ignore;
  mutable HomeButtonAction deferredHomeAction = HomeButtonAction::Ignore;
  mutable bool touchHeldOverrideValid = false;
  mutable unsigned long touchHeldOverrideMs = 0;
  mutable unsigned long touchHeldOverrideAt = 0;
  mutable uint16_t longPressFiredButtons = 0;
  mutable uint16_t suppressedReleaseButtons = 0;
};
