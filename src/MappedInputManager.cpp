#include "MappedInputManager.h"

#include <BoardConfig.h>
#include <FreeInkUICore.h>
#include <GfxRenderer.h>
#include <HalHaptics.h>

#include <algorithm>
#include <cstdlib>
#include <iterator>

#include "CrossPointSettings.h"
#include "HomeButtonSettings.h"
#include "components/FocusVisibility.h"
#include "components/HeaderBackTapTarget.h"
#include "components/UITheme.h"

namespace {
// Same threshold as the vendor firmware's BOOT key (BOARD_BOOT_LONG_PRESS_MS).
constexpr unsigned long KEY_LONG_PRESS_MS = 500;

constexpr uint8_t FRONT_KEYS[] = {HalGPIO::BTN_LEFT, HalGPIO::BTN_RIGHT};

HomeButtonAction frontAction(const size_t key, const size_t gesture) {
  return static_cast<HomeButtonAction>(SETTINGS.*front_button::FIELDS[key][gesture]);
}

bool isPageAction(const HomeButtonAction action) {
  return action == HomeButtonAction::PreviousPage || action == HomeButtonAction::NextPage;
}

// A front key that does nothing but turn pages is a plain button: it acts when pressed and repeats while held.
bool isPlainPageKey(const size_t key) {
  return isPageAction(frontAction(key, 0)) && frontAction(key, 1) == HomeButtonAction::Ignore &&
         frontAction(key, 2) == HomeButtonAction::Ignore;
}
}  // namespace

namespace fui = freeink::ui;

const unsigned long MappedInputManager::TOUCH_DOWN_SELECT_DELAY_MS = 240;

void MappedInputManager::discardBufferedTouch() const {
  gpio.discardBufferedTouch();
  resetHomeButtonInput();
  touchHeldOverrideValid = false;
}

HomeButtonAction MappedInputManager::updateGestureKey(GestureKey& key, const uint8_t hardwareButton,
                                                      uint8_t CrossPointSettings::* const* const fields) const {
  const bool down = gpio.isPressed(hardwareButton);
  const bool held = down && !key.longFired && gpio.getHeldTime() >= KEY_LONG_PRESS_MS;
  if (held) key.longFired = true;
  const bool tapped = gpio.wasReleased(hardwareButton) && !key.longFired;
  if (!down) key.longFired = false;
  return key.input.update(millis(), tapped, held, false, gpio.wasPressed(hardwareButton),
                          static_cast<HomeButtonAction>(SETTINGS.*fields[0]),
                          static_cast<HomeButtonAction>(SETTINGS.*fields[1]),
                          static_cast<HomeButtonAction>(SETTINGS.*fields[2]));
}

MappedInputManager::Button MappedInputManager::frontPageButton(const HomeButtonAction action) const {
  // On a turned screen Left and Right trade places, which suits a previous/next pair. Two keys that turn
  // the same way must keep their direction, so theirs is swapped here to undo that.
  const bool pair = isPageAction(frontAction(0, 0)) && isPageAction(frontAction(1, 0)) &&
                    frontAction(0, 0) != frontAction(1, 0);
  const bool swap = isNavDirectionSwapped() && !pair;
  return (action == HomeButtonAction::NextPage) != swap ? Button::Right : Button::Left;
}

bool MappedInputManager::isFrontPageClick(const Button button) const {
  if (!isPageAction(frontPageAction)) return false;
  const Button click = frontPageButton(frontPageAction);
  if (button == click) return true;
  const bool forward = (click == Button::Right) != isNavDirectionSwapped();
  return button == (forward ? Button::NavNext : Button::NavPrevious);
}

void MappedInputManager::update(const bool deferHomeButtonAction) const {
  remoteInput.reset();
  frontPageAction = HomeButtonAction::Ignore;
  gpio.update();
#ifdef SIMULATOR
  simContactTaken = false;
#endif
  if (gpio.hasTouch()) {
    float nx, ny;
    if (wasPressed(Button::Up) || wasPressed(Button::Down) || wasPressed(Button::Left) || wasPressed(Button::Right) ||
        wasPressed(Button::Confirm)) {
      focusvis::setShown(true);
    } else if (gpio.wasTouchDown(nx, ny)) {
      focusvis::setShown(false);
    }
  }
  const bool powerHeld = gpio.isPressed(HalGPIO::BTN_POWER);
  const bool powerReleased = gpio.wasReleased(HalGPIO::BTN_POWER);
  powerButtonInput.update(isPowerHeld(), powerReleased,
                          (powerHeld || powerReleased) ? gpio.getPowerButtonHeldTime() : 0,
                          SETTINGS.getPowerButtonDuration());
  const bool pagePressed =
      SETTINGS.vibration == CrossPointSettings::VIBRATION_TOUCH_PAGE && gpio.wasCapacitivePagePressed();
  // Runs every frame, and "not enabled" stops a pulse: typing alone must keep the motor enabled.
  const bool motorInUse = SETTINGS.vibration != CrossPointSettings::VIBRATION_OFF || SETTINGS.vibrateOnType;
  HalHaptics::feedback(motorInUse, pagePressed, SETTINGS.hapticIntensity);
  homeAction = HomeButtonAction::Ignore;
  homeAction = homeButtonInput.update(gpio.touchFrameTime(), gpio.wasHomeKeyTapped(), gpio.wasHomeKeyLongPressed(),
                                      wasSwipe() != SwipeDir::None, gpio.wasHomeKeyPressed(),
                                      static_cast<HomeButtonAction>(SETTINGS.homeButtonTapAction),
                                      static_cast<HomeButtonAction>(SETTINGS.homeButtonDoubleTapAction),
                                      static_cast<HomeButtonAction>(SETTINGS.homeButtonLongPressAction));
  if (gpio.wasHomeKeyLongPressed() && homeAction != HomeButtonAction::Ignore) {
    HalHaptics::longPress(SETTINGS.vibration != CrossPointSettings::VIBRATION_OFF, SETTINGS.hapticIntensity);
  } else if (homeAction != HomeButtonAction::Ignore) {
    HalHaptics::feedback(SETTINGS.vibration != CrossPointSettings::VIBRATION_OFF, true, SETTINGS.hapticIntensity);
  }
  // The shortcut key runs the actions chosen for it, like the Home key.
  const auto shortcutAction = updateGestureKey(shortcutKey, HalGPIO::BTN_CONFIRM, shortcut_button::FIELDS);
  if (homeAction == HomeButtonAction::Ignore) homeAction = shortcutAction;
  // So do the front keys, unless mapButton() reads them as plain page buttons.
  for (size_t key = 0; key < std::size(FRONT_KEYS); ++key) {
    if (isPlainPageKey(key)) {
      frontKeys[key] = {};
      continue;
    }
    const auto action = updateGestureKey(frontKeys[key], FRONT_KEYS[key], front_button::FIELDS[key]);
    if (isPageAction(action)) {
      frontPageAction = action;
      focusvis::setShown(true);
    } else if (homeAction == HomeButtonAction::Ignore) {
      homeAction = action;
    }
  }
  powerSleepFrame = false;
  powerSingleClickFrame = false;
  const bool classifyPower = SETTINGS.doublePwrBtn != CrossPointSettings::IGNORE;
  if (classifyPower && !gpio.isPressed(HalGPIO::BTN_DOWN) && !powerButtonInput.suppressesHold() &&
      !wasPowerReleaseConsumed()) {
    const auto click = powerButtonClickInput.update(millis(), gpio.isPressed(HalGPIO::BTN_POWER),
                                                    wasShortPowerReleased(), gpio.getPowerButtonHeldTime());
    powerSingleClickFrame = click == PowerButtonClickInput::Click::Single;
    if (click != PowerButtonClickInput::Click::None) {
      const auto action = click == PowerButtonClickInput::Click::Double ? SETTINGS.doublePwrBtn : SETTINGS.shortPwrBtn;
      switch (action) {
        case CrossPointSettings::IGNORE:
          break;
        case CrossPointSettings::SLEEP:
          powerSleepFrame = true;
          break;
        case CrossPointSettings::PAGE_TURN:
          homeAction = HomeButtonAction::NextPage;
          break;
        case CrossPointSettings::FORCE_REFRESH:
          homeAction = HomeButtonAction::Refresh;
          break;
        case CrossPointSettings::FOOTNOTES:
          homeAction = HomeButtonAction::Footnotes;
          break;
        case CrossPointSettings::PWR_CONFIRM:
          homeAction = HomeButtonAction::Confirm;
          break;
        case CrossPointSettings::CREATE_CLIPPING:
          homeAction = HomeButtonAction::CreateClipping;
          break;
        case CrossPointSettings::PWR_BOOKMARK:
          homeAction = HomeButtonAction::Bookmark;
          break;
        case CrossPointSettings::PWR_SYNC:
          homeAction = HomeButtonAction::Sync;
          break;
        case CrossPointSettings::PWR_READER_MENU:
          homeAction = HomeButtonAction::ReaderMenu;
          break;
        case CrossPointSettings::PWR_FRONTLIGHT:
          homeAction = HomeButtonAction::ToggleFrontlight;
          break;
        case CrossPointSettings::PWR_PLAY_PAUSE:
          homeAction = HomeButtonAction::PlayPause;
          break;
        case CrossPointSettings::PWR_BOOK_OR_PAGE:
          homeAction = HomeButtonAction::BookOrPage;
          break;
      }
    }
  } else {
    powerButtonClickInput.reset();
  }
  // Without a double click action, a short power click runs its action at once.
  if (!classifyPower && homeAction == HomeButtonAction::Ignore && wasShortPowerReleased()) {
    switch (SETTINGS.shortPwrBtn) {
      case CrossPointSettings::PWR_BOOKMARK:
        homeAction = HomeButtonAction::Bookmark;
        break;
      case CrossPointSettings::PWR_SYNC:
        homeAction = HomeButtonAction::Sync;
        break;
      case CrossPointSettings::PWR_READER_MENU:
        homeAction = HomeButtonAction::ReaderMenu;
        break;
      case CrossPointSettings::PWR_FRONTLIGHT:
        homeAction = HomeButtonAction::ToggleFrontlight;
        break;
      case CrossPointSettings::PWR_PLAY_PAUSE:
        homeAction = HomeButtonAction::PlayPause;
        break;
      case CrossPointSettings::PWR_BOOK_OR_PAGE:
        homeAction = HomeButtonAction::BookOrPage;
        break;
      default:
        break;
    }
  }
  if (deferHomeButtonAction) {
    deferredPowerSleepFrame = deferredPowerSleepFrame || powerSleepFrame;
  } else {
    powerSleepFrame = powerSleepFrame || deferredPowerSleepFrame;
    deferredPowerSleepFrame = false;
  }
  if (deferHomeButtonAction) {
    // Keep the first action observed during a synchronous transfer. Home must
    // still be visible now so the transfer can cancel and unwind promptly.
    if (homeAction != HomeButtonAction::Ignore && deferredHomeAction == HomeButtonAction::Ignore) {
      deferredHomeAction = homeAction;
    }
  } else if (deferredHomeAction != HomeButtonAction::Ignore) {
    homeAction = deferredHomeAction;
    deferredHomeAction = HomeButtonAction::Ignore;
  }
  for (uint8_t value = 0; value <= static_cast<uint8_t>(Button::ScreenDown); ++value) {
    if (!isPressed(static_cast<Button>(value))) longPressFiredButtons &= ~(1u << value);
  }
}

bool MappedInputManager::isNavDirectionSwapped() const {
  const auto orientation = renderer.getOrientation();
  return (gpio.hasTouch() || SETTINGS.frontButtonFollowOrientation) &&
         (orientation == GfxRenderer::PortraitInverted || orientation == GfxRenderer::LandscapeCounterClockwise);
}

bool MappedInputManager::areSidePageButtonsSwapped() const {
  switch (renderer.getOrientation()) {
    case GfxRenderer::Portrait:
      return false;
    case GfxRenderer::PortraitInverted:
      return true;
    case GfxRenderer::LandscapeClockwise:
    case GfxRenderer::LandscapeCounterClockwise:
      return SETTINGS.sideButtonFollowOrientation;
  }
  return false;
}

MappedInputManager::Button MappedInputManager::mapScreenDirection(const Button button) const {
  // Rows follow GfxRenderer::Orientation's declared order.
  static constexpr Button directions[][4] = {
      {Button::Left, Button::Right, Button::Up, Button::Down},
      {Button::Down, Button::Up, Button::Left, Button::Right},
      {Button::Right, Button::Left, Button::Down, Button::Up},
      {Button::Up, Button::Down, Button::Right, Button::Left},
  };

  uint8_t direction = 0;
  switch (button) {
    case Button::ScreenLeft:
      direction = 0;
      break;
    case Button::ScreenRight:
      direction = 1;
      break;
    case Button::ScreenUp:
      direction = 2;
      break;
    case Button::ScreenDown:
      direction = 3;
      break;
    default:
      return button;
  }

  const uint8_t orientation =
      SETTINGS.frontButtonFollowOrientation ? static_cast<uint8_t>(renderer.getOrientation()) : 0;
  return directions[orientation][direction];
}

bool MappedInputManager::mapButton(const Button button, bool (HalGPIO::*fn)(uint8_t) const) const {
  const auto sideLayout = SETTINGS.sideButtonLayout;

  switch (button) {
    case Button::Back:
      // Logical Back maps to user-configured front button.
      return (gpio.*fn)(SETTINGS.frontButtonBack);
    case Button::Confirm:
      // The Plus's shortcut key reaches Confirm only through its configured actions.
      if (SETTINGS.frontButtonConfirm == HalGPIO::BTN_CONFIRM) return false;
      // Logical Confirm maps to user-configured front button.
      return (gpio.*fn)(SETTINGS.frontButtonConfirm);
    case Button::Left:
    case Button::Right:
      for (size_t key = 0; key < std::size(FRONT_KEYS); ++key) {
        if (isPlainPageKey(key) && frontPageButton(frontAction(key, 0)) == button && (gpio.*fn)(FRONT_KEYS[key])) {
          return true;
        }
      }
      return false;
    case Button::Up:
      // Side buttons remain fixed for Up/Down.
      return (gpio.*fn)(HalGPIO::BTN_UP);
    case Button::Down:
      // Side buttons remain fixed for Up/Down.
      return (gpio.*fn)(HalGPIO::BTN_DOWN);
    case Button::Power:
      // Power button bypasses remapping.
      return (gpio.*fn)(HalGPIO::BTN_POWER);
    case Button::PageBack:
      // Reader page navigation uses side buttons and can be swapped via settings.
      switch (sideLayout) {
        case CrossPointSettings::PREV_NEXT:
          return (gpio.*fn)(areSidePageButtonsSwapped() ? HalGPIO::BTN_DOWN : HalGPIO::BTN_UP);
        case CrossPointSettings::NEXT_PREV:
          return (gpio.*fn)(areSidePageButtonsSwapped() ? HalGPIO::BTN_UP : HalGPIO::BTN_DOWN);
        case CrossPointSettings::PREV_PREV:
          return (gpio.*fn)(HalGPIO::BTN_UP) || (gpio.*fn)(HalGPIO::BTN_DOWN);
        case CrossPointSettings::NEXT_NEXT:
        case CrossPointSettings::SIDE_BUTTONS_DISABLED:
        default:
          return false;
      }
    case Button::PageForward:
      // Reader page navigation uses side buttons and can be swapped via settings.
      switch (sideLayout) {
        case CrossPointSettings::PREV_NEXT:
          return (gpio.*fn)(areSidePageButtonsSwapped() ? HalGPIO::BTN_UP : HalGPIO::BTN_DOWN);
        case CrossPointSettings::NEXT_PREV:
          return (gpio.*fn)(areSidePageButtonsSwapped() ? HalGPIO::BTN_DOWN : HalGPIO::BTN_UP);
        case CrossPointSettings::NEXT_NEXT:
          return (gpio.*fn)(HalGPIO::BTN_UP) || (gpio.*fn)(HalGPIO::BTN_DOWN);
        case CrossPointSettings::PREV_PREV:
        case CrossPointSettings::SIDE_BUTTONS_DISABLED:
        default:
          return false;
      }
    case Button::NavNext:
      return isNavDirectionSwapped() ? (mapButton(Button::Up, fn) || mapButton(Button::Left, fn))
                                     : (mapButton(Button::Down, fn) || mapButton(Button::Right, fn));
    case Button::NavPrevious:
      return isNavDirectionSwapped() ? (mapButton(Button::Down, fn) || mapButton(Button::Right, fn))
                                     : (mapButton(Button::Up, fn) || mapButton(Button::Left, fn));
    case Button::ScreenLeft:
    case Button::ScreenRight:
    case Button::ScreenUp:
    case Button::ScreenDown:
      return mapButton(mapScreenDirection(button), fn);
  }

  return false;
}

namespace {
constexpr unsigned long TOUCH_HELD_OVERRIDE_WINDOW_MS = 250;
}  // namespace

bool MappedInputManager::hasTouch() const { return gpio.hasTouch(); }

void MappedInputManager::rememberTouchHeldTime() const {
  touchHeldOverrideValid = true;
  touchHeldOverrideMs = gpio.lastTouchHeldMs();
  touchHeldOverrideAt = millis();
}

bool MappedInputManager::wasScreenTapped(int& x, int& y) const {
  float nx = 0.0f;
  float ny = 0.0f;
  if (!gpio.wasTouchTap(nx, ny)) return false;
  int tapX = 0;
  int tapY = 0;
  renderer.tapToLogical(nx, ny, tapX, tapY);
  // A tap on the header back button is Button::Back (wasBackGesture), not a
  // screen tap: screens that route every tap (the keyboard's key router)
  // would otherwise swallow it before their Back check.
  if (HeaderBackTapTarget::contains(tapX, tapY)) return false;
  x = tapX;
  y = tapY;
  rememberTouchHeldTime();
  return true;
}

bool MappedInputManager::wasScreenTouchPressed(int& x, int& y) const {
  float nx = 0.0f;
  float ny = 0.0f;
  if (!gpio.wasTouchDown(nx, ny)) return false;
  renderer.tapToLogical(nx, ny, x, y);
  return true;
}

bool MappedInputManager::isTouchPairHeld(int& x1, int& y1, int& x2, int& y2) const {
#ifndef SIMULATOR
  float nx1 = 0.0f, ny1 = 0.0f, nx2 = 0.0f, ny2 = 0.0f;
  if (!gpio.isTouchPairHeld(nx1, ny1, nx2, ny2)) return false;
  renderer.tapToLogical(nx1, ny1, x1, y1);
  renderer.tapToLogical(nx2, ny2, x2, y2);
  return true;
#else
  return false;  // one pointer
#endif
}

bool MappedInputManager::touchPairAt(int& x1, int& y1, int& x2, int& y2) const {
#ifndef SIMULATOR
  float nx1 = 0.0f, ny1 = 0.0f, nx2 = 0.0f, ny2 = 0.0f;
  if (!gpio.touchPairAt(nx1, ny1, nx2, ny2)) return false;
  renderer.tapToLogical(nx1, ny1, x1, y1);
  renderer.tapToLogical(nx2, ny2, x2, y2);
  return true;
#else
  return false;  // one pointer
#endif
}

bool MappedInputManager::wasTouchPairReleased(float& scale) const {
#ifndef SIMULATOR
  return gpio.wasTouchPairReleased(scale);
#else
  return false;
#endif
}

bool MappedInputManager::takeScreenContact(int& x, int& y) const {
#ifndef SIMULATOR
  float nx = 0.0f;
  float ny = 0.0f;
  if (!gpio.takeTouchContact(nx, ny)) return false;
  renderer.tapToLogical(nx, ny, x, y);
  return true;
#else
  // The simulator has one pointer: it lands once, on the press edge.
  if (simContactTaken || !wasScreenTouchPressed(x, y)) return false;
  simContactTaken = true;
  return true;
#endif
}

bool MappedInputManager::wasScreenTouchDown(int& x, int& y) const {
  float nx = 0.0f;
  float ny = 0.0f;
  unsigned long heldMs = 0;
  if (!gpio.isTouchTapCandidate(nx, ny, heldMs)) return false;
  if (heldMs < TOUCH_DOWN_SELECT_DELAY_MS) return false;
  renderer.tapToLogical(nx, ny, x, y);
  return true;
}

bool MappedInputManager::wasScreenLongPress(int& x, int& y) const {
  float nx = 0.0f;
  float ny = 0.0f;
  if (!gpio.wasTouchLongPress(nx, ny)) return false;
  // Consuming the long-press implies acting on it: suppress the rest of the
  // contact so the finger lift can't also tap whatever the action opened.
  gpio.suppressTouchContact();
  renderer.tapToLogical(nx, ny, x, y);
  return true;
}

bool MappedInputManager::isScreenTouchHeld(int& x, int& y) const {
  // Live contact position while the finger is down (no tap-slop gate) — drag tracking.
  float nx = 0.0f;
  float ny = 0.0f;
  if (!gpio.isTouchHeldAt(nx, ny)) return false;
  renderer.tapToLogical(nx, ny, x, y);
  return true;
}

bool MappedInputManager::lastScreenTouch(int& x, int& y) const {
  float nx = 0.0f;
  float ny = 0.0f;
  if (!gpio.isTouchHeldAt(nx, ny) && !gpio.wasTouchReleasedAt(nx, ny)) return false;
  renderer.tapToLogical(nx, ny, x, y);
  return true;
}

bool MappedInputManager::wasScreenTouchReleased() const { return gpio.wasTouchReleased(); }

bool MappedInputManager::decodeSwipe(int& sx, int& sy, int& ex, int& ey) const {
  float nxs = 0.0f;
  float nys = 0.0f;
  float nxe = 0.0f;
  float nye = 0.0f;
  if (!gpio.wasSwipe(nxs, nys, nxe, nye)) return false;
  renderer.tapToLogical(nxs, nys, sx, sy);
  renderer.tapToLogical(nxe, nye, ex, ey);
  return true;
}

MappedInputManager::SwipeDir MappedInputManager::wasSwipe(int* startX, int* startY, int* travelY) const {
  int sx = 0;
  int sy = 0;
  int ex = 0;
  int ey = 0;
  if (!decodeSwipe(sx, sy, ex, ey)) return SwipeDir::None;
  if (startX) *startX = sx;
  if (startY) *startY = sy;
  if (travelY) *travelY = std::abs(ey - sy);
  switch (fui::swipeDirection(sx, sy, ex, ey)) {
    case fui::SwipeDir::Left:
      return SwipeDir::Left;
    case fui::SwipeDir::Right:
      return SwipeDir::Right;
    case fui::SwipeDir::Up:
      return SwipeDir::Up;
    case fui::SwipeDir::Down:
      return SwipeDir::Down;
    default:
      return SwipeDir::None;
  }
}

// Edge classification (which swipe counts as an edge gesture) lives in the
// SDK; only the MEANING of each edge — back, menu, home, light panel, and the
// home-key remap — is decided here.
bool MappedInputManager::wasEdgeSwipe(const freeink::ui::ScreenEdge edge) const {
  int sx = 0;
  int sy = 0;
  int ex = 0;
  int ey = 0;
  if (!decodeSwipe(sx, sy, ex, ey)) return false;
  const bool hit = fui::edgeSwipe(edge, sx, sy, ex, ey, renderer.getScreenWidth(), renderer.getScreenHeight());
  if (hit) rememberTouchHeldTime();
  return hit;
}

bool MappedInputManager::wasHeaderBackTap() const {
  float nx = 0.0f;
  float ny = 0.0f;
  if (!gpio.wasTouchTap(nx, ny)) return false;
  int tapX = 0;
  int tapY = 0;
  renderer.tapToLogical(nx, ny, tapX, tapY);
  return HeaderBackTapTarget::contains(tapX, tapY);
}

bool MappedInputManager::wasBackGesture() const {
  // Tap on the header back button (rect recorded by Theme::drawHeader;
  // empty on screens without one). Folded into Button::Back alongside the
  // swipe so every activity's existing Back handling picks it up.
  float nx = 0.0f;
  float ny = 0.0f;
  if (gpio.wasTouchTap(nx, ny)) {
    int tapX = 0;
    int tapY = 0;
    renderer.tapToLogical(nx, ny, tapX, tapY);
    if (HeaderBackTapTarget::contains(tapX, tapY)) {
      rememberTouchHeldTime();
      return true;
    }
  }
  // Back = left-to-right swipe starting near the left edge. Edge-anchored so that
  // mid-screen horizontal swipes stay available to activities that consume
  // SwipeDir::Left/Right (e.g. percent selection, image viewer).
  return wasEdgeSwipe(fui::ScreenEdge::Left);
}

bool MappedInputManager::wasTopEdgeDownSwipe() const { return wasEdgeSwipe(fui::ScreenEdge::Top); }

bool MappedInputManager::wasMenuGesture() const { return wasTopEdgeDownSwipe(); }

bool MappedInputManager::wasHomeGesture() const { return homeAction == HomeButtonAction::Home; }

bool MappedInputManager::wasLightPanelGesture() const { return wasTopEdgeDownSwipe(); }

bool MappedInputManager::wasPowerConfirmClick() const {
  if (!gpio.hasTouch() || SETTINGS.shortPwrBtn != CrossPointSettings::SHORT_PWRBTN::PWR_CONFIRM) return false;
  if (SETTINGS.doublePwrBtn != CrossPointSettings::IGNORE) return false;
  return wasShortPowerReleased();
}

bool MappedInputManager::injectRemoteClick(const RemoteButton button) {
  if (gpio.wasAnyPressed() || gpio.wasAnyReleased() || isPressed(Button::Confirm) || isPressed(Button::Back))
    return false;
  return remoteInput.click(button);
}

bool MappedInputManager::wasPressed(const Button button) const {
  if (button == Button::Confirm && remoteInput.button == RemoteButton::Confirm) return true;
  if (button == Button::Back && remoteInput.button == RemoteButton::Back) return true;
  if ((button == Button::NavNext || button == Button::Right) && remoteInput.button == RemoteButton::Next) return true;
  if ((button == Button::NavPrevious || button == Button::Left) && remoteInput.button == RemoteButton::Previous)
    return true;
  if (isFrontPageClick(button)) return true;
  if (button == Button::Confirm && homeAction == HomeButtonAction::Confirm) return true;
  if (button == Button::Back && wasBackGesture()) return true;
  if (button == Button::Confirm && wasPowerConfirmClick()) return true;
  return mapButton(button, &HalGPIO::wasPressed);
}

bool MappedInputManager::wasReleased(const Button button) const {
  if (button == Button::Power && SETTINGS.doublePwrBtn != CrossPointSettings::IGNORE) {
    return false;  // Classified clicks are dispatched once through homeAction.
  }
  if (button == Button::Confirm && remoteInput.button == RemoteButton::Confirm) return true;
  if (button == Button::Back && remoteInput.button == RemoteButton::Back) return true;
  if ((button == Button::NavNext || button == Button::Right) && remoteInput.button == RemoteButton::Next) return true;
  if ((button == Button::NavPrevious || button == Button::Left) && remoteInput.button == RemoteButton::Previous)
    return true;
  if (isFrontPageClick(button)) return true;
  if (button == Button::Confirm && homeAction == HomeButtonAction::Confirm) return true;
  if (button == Button::Back && wasBackGesture()) return true;
  if (button == Button::Confirm && wasPowerConfirmClick()) return true;
  return mapButton(button, &HalGPIO::wasReleased);
}

bool MappedInputManager::wasLongPressed(const Button button, const unsigned long thresholdMs) const {
  if (!isPressed(button)) return false;
  const uint16_t bit = 1u << static_cast<uint8_t>(button);
  if ((longPressFiredButtons & bit) != 0 || getHeldTime() < thresholdMs) return false;
  longPressFiredButtons |= bit;
  suppressNextRelease(button);
  if (mapButton(button, &HalGPIO::isCapacitivePagePressed)) {
    HalHaptics::longPress(SETTINGS.vibration == CrossPointSettings::VIBRATION_TOUCH_PAGE, SETTINGS.hapticIntensity);
  }
  return true;
}

void MappedInputManager::suppressNextRelease(const Button button) const {
  suppressedReleaseButtons |= 1u << static_cast<uint8_t>(button);
}

bool MappedInputManager::consumeSuppressedRelease() const {
  uint16_t released = 0;
  for (uint8_t value = 0; value <= static_cast<uint8_t>(Button::ScreenDown); ++value) {
    const uint16_t bit = 1u << value;
    if ((suppressedReleaseButtons & bit) != 0 && mapButton(static_cast<Button>(value), &HalGPIO::wasReleased)) {
      released |= bit;
    }
  }
  suppressedReleaseButtons &= ~released;
  return released != 0;
}

bool MappedInputManager::isPressed(const Button button) const { return mapButton(button, &HalGPIO::isPressed); }

unsigned long MappedInputManager::getHeldTime() const {
  // A mapped action has its own meaning, independent of the contact duration.
  if (hasRemoteClick() || homeAction != HomeButtonAction::Ignore || frontPageAction != HomeButtonAction::Ignore) {
    return 0;
  }
  if (!gpio.wasAnyPressed() && !gpio.wasAnyReleased() && touchHeldOverrideValid &&
      millis() - touchHeldOverrideAt <= TOUCH_HELD_OVERRIDE_WINDOW_MS) {
    return touchHeldOverrideMs;
  }
  touchHeldOverrideValid = false;
  return gpio.getHeldTime();
}

