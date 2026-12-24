#include "WifiSwitch.h"

#include <Arduino.h>
#include <WiFi.h>

namespace wifiswitch {

bool isOn() { return WiFi.getMode() != WIFI_MODE_NULL; }

void turnOff() {
  if (!isOn()) return;
  WiFi.disconnect(false);
  delay(30);
  WiFi.mode(WIFI_OFF);
}

}  // namespace wifiswitch
