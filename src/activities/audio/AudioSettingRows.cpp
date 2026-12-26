#include "AudioSettingRows.h"

#include <Arduino.h>
#include <I18n.h>

#include <algorithm>

#include "SilentRestart.h"
#include "audio/AudioPlayer.h"
#include "audio/AudioSettings.h"
#include "audio/ListenRules.h"
#include "components/OptionPopup.h"
#ifndef SIMULATOR
#include "audio/LeAudioLink.h"
#include "btaudio/BluetoothRadio.h"
#endif

namespace {

constexpr uint8_t VOLUMES[] = {10, 15, 20, 25, 30, 40};
constexpr int VOLUME_COUNT = sizeof(VOLUMES) / sizeof(VOLUMES[0]);
// The link changes on its own while it connects: looked at this often, drawn at most every REDRAW_MS.
constexpr uint32_t POLL_MS = 300;
constexpr uint32_t REDRAW_MS = 1500;

audio::OutputRoute chosenRoute() { return audio::Output::routeFor(audio::settings().output); }
bool bluetoothChosen() { return chosenRoute() == audio::OutputRoute::LeAudio; }

const char* routeLabel(const audio::OutputRoute route) {
  return route == audio::OutputRoute::LeAudio   ? tr(STR_AUDIO_BLUETOOTH)
         : route == audio::OutputRoute::Speaker ? tr(STR_AUDIO_SPEAKER)
                                                : tr(STR_AUDIO_USB_C);
}

int volumeIndex() {
  for (int i = 0; i < VOLUME_COUNT; ++i) {
    if (VOLUMES[i] >= audio::settings().musicStartVolume) return i;
  }
  return VOLUME_COUNT - 1;
}

#ifndef SIMULATOR

audio::LeLinkStatus linkStatus() {
  audio::LeLinkStatus status;
  if (audio::LeLink* link = audio::defaultLeLink()) link->status(status);
  return status;
}

bool connected(const audio::LeLinkStatus& s) {
  const auto state = s.bud[0].state;
  return state == audio::LeBudState::Connected || state == audio::LeBudState::Starting ||
         state == audio::LeBudState::Streaming || state == audio::LeBudState::Stopping;
}

bool connecting(const audio::LeLinkStatus& s) {
  const auto state = s.bud[0].state;
  return s.reconnect == audio::LeReconnect::Looking || state == audio::LeBudState::Searching ||
         state == audio::LeBudState::Connecting || state == audio::LeBudState::Securing ||
         state == audio::LeBudState::Configuring;
}

const char* statusWord(const audio::LeLinkStatus& s) {
  if (s.wifi) return tr(STR_AUDIO_BLUETOOTH_WIFI_ON);
  if (!s.available) return s.why[0] ? s.why : tr(STR_AUDIO_NOT_AVAILABLE);
  if (connected(s)) return tr(STR_AUDIO_CONNECTED);
  if (connecting(s)) return tr(STR_CONNECTING);
  if (s.bud[0].notSeen) return tr(STR_AUDIO_DEVICE_NOT_FOUND);
  if (s.bud[0].state == audio::LeBudState::Failed) return tr(STR_AUDIO_COULD_NOT_CONNECT);
  return tr(STR_AUDIO_NOT_CONNECTED);
}

#endif

}  // namespace

void AudioSettingRows::rebuild() {
  int n = 0;
  Item items[MAX];
  items[n++] = Item::Output;
  items[n++] = Item::Volume;
#ifndef SIMULATOR
  if (bluetoothChosen()) {
    const auto status = linkStatus();
    if (status.saved) items[n++] = Item::Device;
    items[n++] = Item::Find;
    if (status.saved) items[n++] = Item::Forget;
  }
#endif
  std::copy(items, items + n, items_);
  count_ = n;
}

AudioSettingRows::Text AudioSettingRows::text(const int index) const {
  Text row;
  switch (items_[index]) {
    case Item::Output:
      row.title = tr(STR_AUDIO_OUTPUT);
      row.value = routeLabel(chosenRoute());
      break;
    case Item::Volume: {
      row.title = tr(STR_AUDIO_STARTING_VOLUME);
      row.value = std::to_string(VOLUMES[volumeIndex()]) + "%";
      break;
    }
#ifndef SIMULATOR
    case Item::Device: {
      const auto status = linkStatus();
      row.heading = tr(STR_AUDIO_BLUETOOTH);
      row.title = status.name;
      row.value = statusWord(status);
      break;
    }
    case Item::Find:
      if (index > 0 && items_[index - 1] != Item::Device) row.heading = tr(STR_AUDIO_BLUETOOTH);
      row.title = tr(STR_AUDIO_FIND_DEVICE);
      break;
    case Item::Forget:
      row.title = tr(STR_AUDIO_FORGET_DEVICE);
      break;
#endif
    default:
      break;
  }
  return row;
}

void AudioSettingRows::chooseOutput(const audio::OutputRoute route) {
  if (route == chosenRoute()) return;
#ifndef SIMULATOR
  // The USB port has been a host for earphones: only a restart gives back the memory the Bluetooth radio needs.
  if (route == audio::OutputRoute::LeAudio && audio::Output::get().usbHostStarted()) {
    audio::Player::get().pause();
    audio::Player::get().saveNow();
    audio::settings().output = 1;
    audio::saveSettings();
    silentRestartToAudio();
    return;
  }
#endif
  audio::Player::get().setOutputRoute(route);
}

void AudioSettingRows::pickVolume() {
  std::string labels[VOLUME_COUNT];
  const char* options[VOLUME_COUNT];
  for (int i = 0; i < VOLUME_COUNT; ++i) {
    labels[i] = std::to_string(VOLUMES[i]) + "%";
    options[i] = labels[i].c_str();
  }
  popup_.show(tr(STR_AUDIO_STARTING_VOLUME), options, VOLUME_COUNT, volumeIndex(), [this](const int i) {
    if (i >= 0 && i < VOLUME_COUNT) {
      audio::settings().musicStartVolume = audio::settings().bookStartVolume = VOLUMES[i];
      audio::saveSettings();
    }
    changed_();
  });
}

void AudioSettingRows::pickOutput() {
  using audio::OutputRoute;
  static OutputRoute routes[3];
  const char* options[3];
  int count = 0;
  int current = -1;
  for (const OutputRoute route : {OutputRoute::Speaker, OutputRoute::Usb, OutputRoute::LeAudio}) {
    if (!audio::Output::routeAvailable(route)) continue;
    if (route == chosenRoute()) current = count;
    routes[count] = route;
    options[count++] = routeLabel(route);
  }
  if (count < 2) return;
  popup_.show(tr(STR_AUDIO_OUTPUT), options, count, current, [this](const int i) {
    if (i >= 0) chooseOutput(routes[i]);
    changed_();
  });
}

void AudioSettingRows::activate(const int index) {
  switch (items_[index]) {
    case Item::Output:
      pickOutput();
      return;
    case Item::Volume:
      pickVolume();
      return;
#ifndef SIMULATOR
    case Item::Device: {
      const auto status = linkStatus();
      if (connected(status) || connecting(status)) {
        btaudio::off();
      } else {
        btaudio::connectAndPair();
      }
      return;
    }
    case Item::Find:
      findDevices_();
      return;
    case Item::Forget: {
      const auto status = linkStatus();
      const char* options[] = {tr(STR_AUDIO_FORGET_DEVICE), tr(STR_CANCEL)};
      popup_.show(status.name, options, 2, -1, [this](const int i) {
        if (i == 0) {
          if (audio::LeLink* link = audio::defaultLeLink()) link->forget();
        }
        changed_();
      });
      return;
    }
#endif
    default:
      return;
  }
}

bool AudioSettingRows::poll() {
#ifndef SIMULATOR
  const uint32_t now = millis();
  if (now - polledAt_ < POLL_MS) return false;
  polledAt_ = now;
  uint32_t face = 0;
  if (bluetoothChosen()) {
    const auto status = linkStatus();
    face = audio::rules::hashText(statusWord(status), audio::rules::hashText(status.name) + status.saved);
  }
  if (face == shown_ || now - drawnAt_ < REDRAW_MS) return false;
  shown_ = face;
  drawnAt_ = now;
  return true;
#else
  return false;
#endif
}
