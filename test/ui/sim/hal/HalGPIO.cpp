#include "HalGPIO.h"

#include <GfxRenderer.h>

#include <algorithm>
#include <cmath>

#include "HalDisplay.h"
#include "Sim.h"

HalGPIO gpio;

extern GfxRenderer renderer;  // main.cpp

namespace {

constexpr int W = HalDisplay::DISPLAY_WIDTH;
constexpr int H = HalDisplay::DISPLAY_HEIGHT;
constexpr int TAP_SLOP = 28;
constexpr int SWIPE_MIN = 60;
constexpr unsigned long SWIPE_MAX_MS = 700;
constexpr unsigned long LONG_PRESS_MS = 500;
constexpr unsigned long HOME_LONG_PRESS_MS = 700;

// "pressed", "released" and the like hold for one pass of loop(): update() can run more than once in it.
struct Press {
  bool down = false, pressed = false, released = false;
  unsigned long since = 0;
};
Press buttons[7];
bool pageKeyPressed = false;

struct : Press {
  bool tapped = false, longPressed = false, longDone = false;
} homeKey;

struct : Press {
  float x0 = 0, y0 = 0, x = 0, y = 0;  // 0..1 on the panel as it is built in
  bool moved = false, cancelled = false, ignored = false;
  bool longPressed = false, longDone = false;
  unsigned long heldMs = 0;
} finger;

bool lastUsb = false, usbChanged = false;

uint8_t buttonOf(const sim::Key key) {
  switch (key) {
    case sim::Key::Previous:
      return HalGPIO::BTN_UP;
    case sim::Key::Next:
      return HalGPIO::BTN_DOWN;
    case sim::Key::Power:
      return HalGPIO::BTN_POWER;
    default:
      return HalGPIO::BTN_CONFIRM;
  }
}

void press(Press& what) {
  what.down = what.pressed = true;
  what.since = millis();
}

void release(Press& what) {
  if (!what.down) return;
  what.down = false;
  what.released = true;
}

void place(float x, float y) {
  const auto turn = renderer.getOrientation();
  float px = x, py = y;
  if (turn == GfxRenderer::Portrait) px = y, py = H - 1 - x;
  if (turn == GfxRenderer::PortraitInverted) px = W - 1 - y, py = x;
  if (turn == GfxRenderer::LandscapeClockwise) px = W - 1 - x, py = H - 1 - y;
  finger.x = std::clamp(px / (W - 1), 0.0f, 1.0f);
  finger.y = std::clamp(py / (H - 1), 0.0f, 1.0f);
}

bool furtherThan(const int distance) {
  return std::abs(finger.x - finger.x0) * W > distance || std::abs(finger.y - finger.y0) * H > distance;
}

bool start(float& nx, float& ny) {
  nx = finger.x0;
  ny = finger.y0;
  return true;
}

}  // namespace

namespace sim {

void touchDown(const float x, const float y) {
  finger = {};
  place(x, y);
  finger.x0 = finger.x;
  finger.y0 = finger.y;
  press(finger);
}

void touchMove(const float x, const float y) {
  if (!finger.down) return;
  place(x, y);
  if (furtherThan(TAP_SLOP)) finger.moved = true;
}

void touchUp() {
  if (finger.down) finger.heldMs = millis() - finger.since;
  release(finger);
}

void keyDown(const Key key) {
  if (key == Key::Home) {
    press(homeKey);
    homeKey.longDone = false;
    return;
  }
  press(buttons[buttonOf(key)]);
  if (key == Key::Previous || key == Key::Next) pageKeyPressed = true;
}

void keyUp(const Key key) {
  if (key != Key::Home) return release(buttons[buttonOf(key)]);
  homeKey.tapped = homeKey.down && !homeKey.longDone;
  release(homeKey);
}

void beginPass() {
  for (Press* what : {&buttons[0], &buttons[1], &buttons[2], &buttons[3], &buttons[4], &buttons[5], &buttons[6],
                      static_cast<Press*>(&homeKey), static_cast<Press*>(&finger)}) {
    what->pressed = what->released = false;
  }
  pageKeyPressed = homeKey.tapped = homeKey.longPressed = finger.longPressed = false;
}

}  // namespace sim

void HalGPIO::update() {
  const unsigned long now = millis();
  if (finger.down && !finger.moved && !finger.longDone && now - finger.since >= LONG_PRESS_MS) {
    finger.longDone = finger.longPressed = true;
  }
  if (homeKey.down && !homeKey.longDone && now - homeKey.since >= HOME_LONG_PRESS_MS) {
    homeKey.longDone = homeKey.longPressed = true;
  }
  usbChanged = sim::usbConnected() != lastUsb;
  lastUsb = sim::usbConnected();
}

bool HalGPIO::isPressed(const uint8_t button) const { return button < 7 && buttons[button].down; }
bool HalGPIO::wasPressed(const uint8_t button) const { return button < 7 && buttons[button].pressed; }
bool HalGPIO::wasReleased(const uint8_t button) const { return button < 7 && buttons[button].released; }
bool HalGPIO::wasAnyPressed() const {
  return std::any_of(std::begin(buttons), std::end(buttons), [](const Press& b) { return b.pressed; });
}
bool HalGPIO::wasAnyReleased() const {
  return std::any_of(std::begin(buttons), std::end(buttons), [](const Press& b) { return b.released; });
}
unsigned long HalGPIO::getHeldTime() const {
  unsigned long longest = 0;
  for (const Press& button : buttons) {
    if (button.down) longest = std::max(longest, millis() - button.since);
  }
  return longest;
}
unsigned long HalGPIO::getPowerButtonHeldTime() const {
  return buttons[BTN_POWER].down ? millis() - buttons[BTN_POWER].since : 0;
}
bool HalGPIO::wasCapacitivePagePressed() const { return pageKeyPressed; }
bool HalGPIO::isCapacitivePagePressed(const uint8_t button) const {
  return (button == BTN_UP || button == BTN_DOWN) && buttons[button].down;
}

bool HalGPIO::isTouchDown() const { return finger.down; }
bool HalGPIO::wasHomeKeyPressed() const { return homeKey.pressed; }
bool HalGPIO::wasHomeKeyTapped() const { return homeKey.tapped; }
bool HalGPIO::wasHomeKeyLongPressed() const { return homeKey.longPressed; }

bool HalGPIO::wasTouchDown(float& nx, float& ny) const { return finger.pressed && start(nx, ny); }
bool HalGPIO::wasTouchReleased() const { return finger.released; }
bool HalGPIO::wasTouchTap(float& nx, float& ny) const {
  return finger.released && !finger.moved && !finger.cancelled && !finger.ignored && start(nx, ny);
}
bool HalGPIO::isTouchTapCandidate(float& nx, float& ny, unsigned long& heldMs) const {
  heldMs = finger.down ? millis() - finger.since : 0;
  return finger.down && !finger.moved && !finger.cancelled && !finger.ignored && start(nx, ny);
}
bool HalGPIO::wasTouchLongPress(float& nx, float& ny) const {
  return finger.longPressed && !finger.cancelled && !finger.ignored && start(nx, ny);
}
bool HalGPIO::wasTouchReleasedAt(float& nx, float& ny) const {
  nx = finger.x;
  ny = finger.y;
  return finger.released;
}
bool HalGPIO::isTouchHeldAt(float& nx, float& ny) const {
  nx = finger.x;
  ny = finger.y;
  return finger.down && !finger.ignored;
}
void HalGPIO::cancelTap() { finger.cancelled = true; }
void HalGPIO::suppressTouchContact() { finger.ignored = finger.down || finger.released; }
unsigned long HalGPIO::lastTouchHeldMs() const { return finger.heldMs; }
bool HalGPIO::wasSwipe(float& nxStart, float& nyStart, float& nxEnd, float& nyEnd) const {
  if (!finger.released || finger.ignored || finger.heldMs > SWIPE_MAX_MS || !furtherThan(SWIPE_MIN)) return false;
  nxEnd = finger.x;
  nyEnd = finger.y;
  return start(nxStart, nyStart);
}
bool HalGPIO::wasTouchActivity() const { return finger.pressed || finger.released; }

bool HalGPIO::isUsbConnected() const { return sim::usbConnected(); }
bool HalGPIO::wasUsbStateChanged() const { return usbChanged; }
HalGPIO::WakeupReason HalGPIO::getWakeupReason() const {
  return sim::wokenByKey() ? WakeupReason::PowerButton : WakeupReason::Other;
}
