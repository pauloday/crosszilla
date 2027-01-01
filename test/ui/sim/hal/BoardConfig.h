#pragma once

#include <cstdint>

// What the firmware reads from the SDK's BoardConfig.h, which needs the chip's headers. One device: the E-Ink 4 Plus.
#define FREEINK_LOG_TRANSPORT_HWCDC 0
#define FREEINK_LOG_TRANSPORT_ROM_PRINTF 1
#define FREEINK_LOG_TRANSPORT FREEINK_LOG_TRANSPORT_HWCDC
#define FREEINK_CAP_HAPTIC 1
#define FREEINK_CAP_TOUCH 1
#define FREEINK_CAP_FRONTLIGHT 1
#define FREEINK_CAP_WARMLIGHT 1
#define FREEINK_MCU_C3 0

namespace BoardConfig {

enum class Board {
  XteinkX4,
  XteinkX3,
  XteinkX3Uc8279,
  XteinkX4Pro,
  XteinkX4Classic,
  Sticky,
  PaperMono,
  MetalioEInk4,
  MetalioEInk4Plus,
  EegoA4,
  Picco,
  OnePage,
};

enum class InputStyle : uint8_t {
  XteinkAdcLadder,
  DigitalButtons,
  DigitalConfirmBackHold,
  DigitalConfirmPowerHold,
  DigitalFiveKey,
  DigitalTwoButton,
  OnePageAdcLadder,
};

enum class DisplayController {
  SSD1677 = 0,
  UC8253 = 2,
  ED2208 = 3,
  LgfxEpd = 4,
  IT8951 = 5,
  UC8279 = 6,
  UC8179 = 7,
  UC8279C = 8,
  Epdiy = 9,
};

enum class TouchController : uint8_t {
  None,
  Chsc6x,
  Gt911,
  Ft5x06,
  Ft6336u,
  Gslx680,
  Cst816s,
  Tma525c
};

struct TouchConfig {
  TouchController controller = TouchController::None;
};

struct ViewableInsets {
  uint8_t top = 9;
  uint8_t right = 3;
  uint8_t bottom = 3;
  uint8_t left = 3;
};

inline constexpr int8_t PIN_UNASSIGNED = -1;

struct BoardProfile {
  Board board;
  const char *name;
  InputStyle inputStyle;
  DisplayController displayController;
  uint8_t displayControllerVariant;
  struct {
    int8_t up;
    int8_t down;
    int8_t toggleSwitch = -1;
    int8_t back = -1;
    int8_t power = -1;
  } input;
  ViewableInsets viewableInsets = {};
  uint16_t displayWidth = 800;
  uint16_t displayHeight = 480;
  TouchConfig touch = {};
  int8_t headerOffsetY = 0;
  uint8_t cornerRadius = 0;
  uint8_t bottomCornerRadius = 0;
  int8_t statusBarOffsetY = 0;
  int8_t tabBarOffsetY = 0;
  uint8_t tabBarHeightPct = 100;
  uint8_t tabBarWidthPct = 100;
  uint8_t wifiMaxTxPower = 0;
  float uiScale = 1.0f;
  uint16_t pixelsPerInch = 0;
};

inline constexpr BoardProfile METALIO_EINK4_PLUS = {
    .board = Board::MetalioEInk4Plus,
    .name = "metalio_eink4_plus",
    .inputStyle = InputStyle::DigitalButtons,
    .displayController = DisplayController::Epdiy,
    .displayControllerVariant = 0,
    .input = {-1, -1},
    .viewableInsets = {2, 2, 12, 2},
    .displayWidth = 1216,
    .displayHeight = 684,
    .touch = {TouchController::Ft6336u},
    .wifiMaxTxPower = 60,
    .uiScale = 1.5f,
    .pixelsPerInch = 297};

inline constexpr BoardProfile DEFAULT_DEVICE = METALIO_EINK4_PLUS;
inline BoardProfile ACTIVE = DEFAULT_DEVICE;

inline bool isMetalioEInk4Plus() { return true; }
inline bool hasTouch() { return true; }
inline bool hasHomeKey() { return true; }
inline bool hasHorizontalKeys() { return false; }
inline bool hasPwmFrontlight() { return true; }
inline bool hasI2cFrontlight() { return false; }
inline void holdPowerRails() {}

} // namespace BoardConfig

namespace freeink::metalioplus {
inline bool powerKeyHeld() { return true; }
} // namespace freeink::metalioplus
