#include "RadioUse.h"

#include <BlePageTurner.h>
#include <I18n.h>

#include <Arduino.h>

#include <mutex>

#include "activities/ActivityManager.h"
#include "btfiles/FileReceiver.h"
#include "network/WifiSwitch.h"
#ifndef SIMULATOR
#include "audio/LeAudioLink.h"
#include "btaudio/BluetoothRadio.h"
#endif

namespace radiouse {

namespace {
constexpr uint32_t LOOK_MS = 300;

std::mutex mutex;
Use shown;
uint32_t version = 0;
uint32_t lookedAt = 0;

Use now() {
  if (wifiswitch::isOn()) {
    const char* screen = activityManager.wifiUse();
    return {Kind::Wifi, screen ? screen : tr(STR_WIFI), tr(STR_RADIO_OFF_ON_LEAVE)};
  }
  if (btfiles::status().state != btfiles::State::Off) {
    return {Kind::Files, tr(STR_FILE_TRANSFER), tr(STR_RADIO_OFF_ON_LEAVE)};
  }
#ifndef SIMULATOR
  if (audio::LeLink* link = audio::defaultLeLink(); link && link->radioUp()) {
    audio::LeLinkStatus status;
    link->status(status);
    const auto state = status.bud[0].state;
    const bool connected = state == audio::LeBudState::Connected || state == audio::LeBudState::Starting ||
                           state == audio::LeBudState::Streaming || state == audio::LeBudState::Stopping;
    return {Kind::Headphones, status.name[0] ? status.name : tr(STR_AUDIO_BLUETOOTH),
            connected ? tr(STR_RADIO_OFF_WHEN_SILENT) : tr(STR_CONNECTING)};
  }
#endif
  const auto turner = bleturner::status();
  if ((turner.running || turner.starting) && !turner.stopping) {
    return {Kind::PageTurner, tr(STR_BT_PAGE_TURNER),
            turner.connected ? tr(STR_RADIO_OFF_WITH_BOOK) : tr(STR_CONNECTING)};
  }
  return {};
}
}  // namespace

uint32_t refresh(const bool force) {
  if (force || millis() - lookedAt >= LOOK_MS) {
    lookedAt = millis();
    Use use = now();
    const std::lock_guard<std::mutex> lock(mutex);
    if (!(use == shown)) {
      shown = std::move(use);
      ++version;
    }
  }
  return version;
}

Use current() {
  const std::lock_guard<std::mutex> lock(mutex);
  return shown;
}

void end(const Kind kind) {
  switch (kind) {
    case Kind::Wifi:
      if (activityManager.wifiUse()) {
        activityManager.leaveFor(activityManager.place());
      } else {
        wifiswitch::turnOff();
      }
      break;
    case Kind::Headphones:
#ifndef SIMULATOR
      btaudio::off();
#endif
      break;
    case Kind::Files:
      activityManager.leaveFor(activityManager.place());
      break;
    case Kind::PageTurner:
      bleturner::stopForVisit();
      break;
    case Kind::None:
      break;
  }
}

}  // namespace radiouse
