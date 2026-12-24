#include "WifiSwitch.h"

#include <Arduino.h>
#include <Logging.h>
#include <WiFi.h>

#include "WifiCredentialStore.h"
#include "activities/RenderLock.h"

namespace wifiswitch {

namespace {
bool switchedOn = false;
uint32_t joinStarted = 0;
constexpr uint32_t JOIN_MS = 20000;
}  // namespace

bool isOn() { return WiFi.getMode() != WIFI_MODE_NULL; }

bool turnedOn() { return switchedOn && isOn(); }

Start turnOn() {
  {
    RenderLock lock;  // the card is read
    WIFI_STORE.loadFromFile();
  }
  auto network = WIFI_STORE.findCredential(WIFI_STORE.getLastConnectedSsid());
  if (!network) network = WIFI_STORE.getCredentialAt(0);
  if (!network) return Start::NoNetwork;

  WiFi.persistent(false);  // the saved networks are ours, not the SDK's
  if (!WiFi.mode(WIFI_STA)) {
    LOG_ERR("WIFI", "Wi-Fi did not start");
    WiFi.mode(WIFI_OFF);
    return Start::Failed;
  }
  // As the Wi-Fi screen joins: of several access points, the strongest.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  if (network->password.empty()) {
    WiFi.begin(network->ssid.c_str());
  } else {
    WiFi.begin(network->ssid.c_str(), network->password.c_str());
  }
  switchedOn = true;
  joinStarted = millis();
  return Start::Ok;
}

bool joining() {
  if (!turnedOn() || millis() - joinStarted >= JOIN_MS) return false;
  const wl_status_t status = WiFi.status();
  return status != WL_CONNECTED && status != WL_NO_SSID_AVAIL && status != WL_CONNECT_FAILED;
}

void turnOff() {
  switchedOn = false;
  if (!isOn()) return;
  WiFi.disconnect(false);
  delay(30);
  WiFi.mode(WIFI_OFF);
}

}  // namespace wifiswitch
