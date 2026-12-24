#include "HalWiredAudioPort.h"

#if defined(ARDUINO_ARCH_ESP32) && FREEINK_DEVICE_METALIO_EINK4_PLUS && CROSSFADE_AUDIO

#include <Arduino.h>
#include <BoardConfig.h>
#include <I2cBusLock.h>
#include <Logging.h>
#include <Wire.h>

#include <atomic>
#include <mutex>

namespace {
// CX25601N registers, from the vendor firmware's driver (boards/common/power/cx25601n).
constexpr uint8_t CHARGER_ADDR = 0x6B;
constexpr uint8_t REG_IOTG = 0x0A;   // 16-bit, little endian: output current limit in [11:4], 20 mA steps
constexpr uint8_t REG_VOTG = 0x0C;   // 16-bit: output voltage in [12:6], 80 mV steps
constexpr uint8_t REG_CTRL1 = 0x16;  // bit 5 charging on, bit 4 high impedance, [1:0] watchdog (0 = off)
constexpr uint8_t REG_CTRL3 = 0x18;  // bit 6 boost on
constexpr uint8_t REG_FAULT = 0x1F;  // bit 7 set while the port has no 5 V
constexpr uint8_t CTRL1_CHARGE = 1u << 5;
constexpr uint8_t CTRL1_HIZ = 1u << 4;
constexpr uint8_t CTRL1_WATCHDOG = 0x03;
constexpr uint8_t CTRL3_BOOST = 1u << 6;
constexpr uint8_t FAULT_NO_VBUS = 1u << 7;
constexpr uint16_t BOOST_MV = 5040;
constexpr uint16_t BOOST_LIMIT_MA = 300;  // earphones and small DACs draw under 100 mA
constexpr unsigned long NO_DEVICE_MS = 60000;

std::mutex portMutex;
std::atomic<bool> boostOn{false};
bool routed = false;
unsigned long lastDeviceAt = 0;

bool readReg(const uint8_t reg, uint8_t& value) {
  const freeink::I2cBusLock busLock;
  Wire.beginTransmission(CHARGER_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(CHARGER_ADDR, uint8_t(1), uint8_t(true)) != 1) return false;
  value = Wire.read();
  return true;
}

bool updateBits(const uint8_t reg, const uint8_t mask, const uint8_t bits) {
  const freeink::I2cBusLock busLock;
  uint8_t value = 0;
  if (!readReg(reg, value)) return false;
  const uint8_t next = (value & ~mask) | (bits & mask);
  if (next == value) return true;
  Wire.beginTransmission(CHARGER_ADDR);
  Wire.write(reg);
  Wire.write(next);
  return Wire.endTransmission() == 0;
}

bool updateField16(const uint8_t reg, const uint16_t mask, const uint16_t bits) {
  return updateBits(reg, mask & 0xFF, bits & 0xFF) && updateBits(reg + 1, mask >> 8, bits >> 8);
}

bool stopBoost() {
  const bool off = updateBits(REG_CTRL3, CTRL3_BOOST, 0);
  const bool charging = updateBits(REG_CTRL1, CTRL1_CHARGE, CTRL1_CHARGE);
  if (off) boostOn = false;
  return off && charging;
}

void startBoostIfUnpowered() {
  if (boostOn.load()) return;
  uint8_t fault = 0;
  if (!readReg(REG_FAULT, fault)) {
    LOG_ERR("PORT", "Charger does not answer: earphones get no power");
    return;
  }
  if (!(fault & FAULT_NO_VBUS)) {
    LOG_INF("PORT", "USB-C port is powered from outside");
    return;
  }
  // The vendor driver's order: charging and high impedance off, voltage and limit, then the boost. The watchdog would
  // reset the registers, and the boost with them, 40 s later.
  const bool ok = updateBits(REG_CTRL1, CTRL1_CHARGE | CTRL1_HIZ | CTRL1_WATCHDOG, 0) &&
                  updateField16(REG_VOTG, 0x7Fu << 6, (BOOST_MV / 80) << 6) &&
                  updateField16(REG_IOTG, 0xFFu << 4, (BOOST_LIMIT_MA / 20) << 4) &&
                  updateBits(REG_CTRL3, CTRL3_BOOST, CTRL3_BOOST);
  if (!ok) {
    LOG_ERR("PORT", "Could not power the USB-C port");
    stopBoost();
    return;
  }
  boostOn = true;
  delay(30);  // boost start-up (vendor OTG_ENTRY_DELAY_MS)
  LOG_INF("PORT", "USB-C port powered from the battery");
}

void releaseLocked() {
  if (boostOn.load() && !stopBoost()) LOG_ERR("PORT", "Could not switch the USB-C port's power off");
  if (routed) freeink::metalioplus::routeUsbToOtg(false);
  routed = false;
}
}  // namespace

namespace wiredport {

void begin() {
  if (!BoardConfig::isMetalioEInk4Plus()) return;
  std::lock_guard<std::mutex> lock(portMutex);
  if (!routed) {
    freeink::metalioplus::routeUsbToOtg(true);
    routed = true;
  }
  lastDeviceAt = millis();
  startBoostIfUnpowered();
}

void tick(const bool deviceConnected) {
  std::lock_guard<std::mutex> lock(portMutex);
  if (!routed) return;
  if (deviceConnected) {
    lastDeviceAt = millis();
  } else if (millis() - lastDeviceAt >= NO_DEVICE_MS) {
    LOG_INF("PORT", "No earphones found: port released");
    releaseLocked();
  }
}

void release() {
  std::lock_guard<std::mutex> lock(portMutex);
  releaseLocked();
}

void recoverAtBoot() {
  if (!BoardConfig::isMetalioEInk4Plus()) return;
  std::lock_guard<std::mutex> lock(portMutex);
  uint8_t ctrl3 = 0;
  if (readReg(REG_CTRL3, ctrl3) && (ctrl3 & CTRL3_BOOST)) stopBoost();
}

bool boosting() { return boostOn.load(); }

}  // namespace wiredport

#else

namespace wiredport {
void begin() {}
void tick(bool) {}
void release() {}
void recoverAtBoot() {}
bool boosting() { return false; }
}  // namespace wiredport

#endif
