#include <BatteryMonitor.h>
#include <HalGPIO.h>
#include <HalWiredAudioPort.h>
#include <Logging.h>
#include <PowerManager.h>
#include <esp_sleep.h>
#include <freertos/idf_additions.h>

#include <atomic>

// Global HalGPIO instance
HalGPIO gpio;

namespace {
// Charger/gauge reads are I2C behind the shared bus lock, which episodically
// stalls for hundreds of ms while the panel refreshes. Polling them from the
// main loop stalled input routing, so a background task owns them and
// isUsbConnected() consumes the cached snapshot (the same shape as the SDK's
// buffered touch sampler).
constexpr uint32_t USB_POLL_MS = 500;
std::atomic<bool> usbPollStop{false};
std::atomic<bool> usbPollRunning{false};
std::atomic<bool> usbPolledValid{false};
std::atomic<bool> usbPolledConnected{false};

bool readUsbFromBattery() {
  static const BatteryMonitor battery;
  bool known = false;
  const bool present = battery.isExternalPowerPresent(&known);
  if (known) return present;
  return battery.isCharging();
}

void usbPollTaskEntry(void*) {
  unsigned long polledAt = 0;
  while (!usbPollStop.load()) {
    const unsigned long now = millis();
    if (static_cast<int32_t>(now - polledAt) >= static_cast<int32_t>(USB_POLL_MS)) {
      polledAt = now;
      static const BatteryMonitor battery;
      bool known = false;
      const bool present = battery.isExternalPowerPresent(&known);
      // The reader's own 5 V for wired earphones is not a cable. A failed read keeps the last
      // answer: USB Drive ends when the cable is out, so a guess could cut a copy short.
      if (known) {
        usbPolledConnected = !wiredport::boosting() && present;
      } else if (!usbPolledValid) {
        usbPolledConnected = battery.isCharging();
      }
      usbPolledValid = true;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
  usbPollRunning = false;
  // Only stopped before deep sleep. Park rather than delete: a stack placed with
  // xTaskCreateWithCaps cannot be freed by its own task.
  vTaskSuspend(nullptr);
}

}  // namespace

void HalGPIO::begin() {
  inputMgr.begin();
  if (!inputMgr.beginBufferedTouch()) LOG_ERR("GPIO", "Touch sampler unavailable; using main-loop polling");
  usbPollStop = false;
  usbPollRunning = true;
  // One cached I2C read per 500ms. Measured peak 1.1KB on the S31; the
  // traced worst case (charger-read failure falling back to the gauge,
  // extra I2C transactions but no added depth) runs ~1.5KB. 2KB holds
  // ~1.4x that worst case.
  // Stack in PSRAM: internal DMA memory is what Wi-Fi needs to join.
  if (xTaskCreateWithCaps(usbPollTaskEntry, "usb_poll", 2048, nullptr, 2, nullptr, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) !=
          pdPASS &&
      xTaskCreate(usbPollTaskEntry, "usb_poll", 2048, nullptr, 2, nullptr) != pdPASS) {
    usbPollRunning = false;
    LOG_ERR("GPIO", "USB poller unavailable; using main-loop reads");
  }
}

void HalGPIO::update() {
  if (!inputMgr.isTouchPressed()) tapCancelled = false;  // its release has been seen
  inputMgr.update();
  const uint8_t pageButtons = inputMgr.capacitivePageButtonMask();
  capacitivePagePressed = (pageButtons & ~previousCapacitivePageButtons) != 0;
  previousCapacitivePageButtons = pageButtons;
  const bool connected = isUsbConnected();
  usbStateChanged = (connected != lastUsbConnected);
  lastUsbConnected = connected;
}

bool HalGPIO::wasUsbStateChanged() const { return usbStateChanged; }

bool HalGPIO::isPressed(uint8_t buttonIndex) const { return inputMgr.isPressed(buttonIndex); }

void HalGPIO::prepareForDeepSleep() {
  if (usbPollRunning.load()) {
    usbPollStop = true;
    while (usbPollRunning.load()) vTaskDelay(pdMS_TO_TICKS(1));
  }
  if (!inputMgr.prepareForDeepSleep()) LOG_ERR("GPIO", "Failed to put touch controller to sleep");
}

bool HalGPIO::wasPressed(uint8_t buttonIndex) const { return inputMgr.wasPressed(buttonIndex); }

bool HalGPIO::wasAnyPressed() const { return inputMgr.wasAnyPressed(); }

bool HalGPIO::wasReleased(uint8_t buttonIndex) const { return inputMgr.wasReleased(buttonIndex); }

bool HalGPIO::wasAnyReleased() const { return inputMgr.wasAnyReleased(); }

bool HalGPIO::rawInputActive() {
  if (inputMgr.isPowerButtonPhysicallyPressed()) return true;
  if (inputMgr.touchContactPending()) return true;
  return digitalRead(BoardConfig::ACTIVE.input.confirm) == LOW;
}

unsigned long HalGPIO::getHeldTime() const { return inputMgr.getHeldTime(); }

unsigned long HalGPIO::getPowerButtonHeldTime() const { return inputMgr.getPowerButtonHeldTime(); }

bool HalGPIO::hasTouch() const { return inputMgr.hasTouch(); }

bool HalGPIO::wasHomeKeyPressed() const { return inputMgr.wasHomeKeyPressed(); }

bool HalGPIO::wasHomeKeyTapped() const { return inputMgr.wasHomeKeyTapped(); }

bool HalGPIO::wasHomeKeyLongPressed() const { return inputMgr.wasHomeKeyLongPressed(); }

bool HalGPIO::wasTouchTap(float& nx, float& ny) const {
  return !tapCancelled && inputMgr.wasTouchTap(nx, ny);
}

bool HalGPIO::wasTouchDown(float& nx, float& ny) const {
  return inputMgr.wasTouchPressedAt(nx, ny);
}

bool HalGPIO::wasTouchReleased() const {
  return inputMgr.wasTouchReleased();
}

bool HalGPIO::isTouchTapCandidate(float& nx, float& ny, unsigned long& heldMs) const {
  return !tapCancelled && inputMgr.isTouchTapCandidate(nx, ny, heldMs);
}

bool HalGPIO::isTouchHeldAt(float& nx, float& ny) const {
  return inputMgr.isTouchHeldAt(nx, ny);
}

bool HalGPIO::wasTouchLongPress(float& nx, float& ny) const {
  return !tapCancelled && inputMgr.wasTouchLongPress(nx, ny);
}

void HalGPIO::suppressTouchContact() { inputMgr.suppressTouchContact(); }

unsigned long HalGPIO::lastTouchHeldMs() const {
  return inputMgr.lastTouchHeldMs();
}

bool HalGPIO::wasSwipe(float& nxStart, float& nyStart, float& nxEnd, float& nyEnd) const {
  return inputMgr.wasSwipe(nxStart, nyStart, nxEnd, nyEnd);
}

bool HalGPIO::wasPinch(float& scale) const {
  float nx = 0.0f;
  float ny = 0.0f;
  unsigned long durationMs = 0;
  return inputMgr.wasMultiTouchPinch(scale, nx, ny, durationMs);
}

bool HalGPIO::wasTouchActivity() const {
  return inputMgr.wasTouchActivity();
}

bool HalGPIO::isUsbConnected() const {
  if (usbPolledValid.load()) return usbPolledConnected.load();
  return readUsbFromBattery();
}

HalGPIO::WakeupReason HalGPIO::getWakeupReason() const {
  const auto wakeupCause = esp_sleep_get_wakeup_cause();
  const auto resetReason = esp_reset_reason();

  if (resetReason == ESP_RST_DEEPSLEEP &&
      (wakeupCause == ESP_SLEEP_WAKEUP_GPIO || wakeupCause == ESP_SLEEP_WAKEUP_EXT1)) {
    return WakeupReason::PowerButton;
  }
  // The Plus sleeps powered off, and its power switch cuts power even on USB;
  // plugging USB in does not turn it back on (measured), so a cold boot with
  // USB connected is the power key too.
  if (wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED && resetReason == ESP_RST_POWERON) {
    return WakeupReason::PowerButton;
  }
  if (wakeupCause == ESP_SLEEP_WAKEUP_UNDEFINED && resetReason == ESP_RST_UNKNOWN && isUsbConnected()) {
    return WakeupReason::AfterFlash;
  }
  return WakeupReason::Other;
}
