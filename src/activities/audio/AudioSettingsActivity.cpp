#include "AudioSettingsActivity.h"

#if CROSSFADE_AUDIO

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <cstring>

#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "audio/AudioOutput.h"
#include "audio/AudioSettings.h"
#include "audio/ListenRules.h"
#include "components/RadioNote.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"
#if CROSSFADE_AUDIO_LE
#include "leaudio/LeAudioRadio.h"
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

#if CROSSFADE_AUDIO_LE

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

void AudioSettingsActivity::onEnter() {
  rebuild();
  AudioRowsActivity::onEnter();
}

const char* AudioSettingsActivity::headerTitle() const { return tr(STR_AUDIO); }

void AudioSettingsActivity::rebuild() {
  int n = 0;
  Item items[MAX];
  items[n++] = Item::Output;
  items[n++] = Item::Volume;
#if CROSSFADE_AUDIO_LE
  if (bluetoothChosen()) {
    const auto status = linkStatus();
    if (status.saved) items[n++] = Item::Device;
    items[n++] = Item::Find;
    if (status.saved) items[n++] = Item::Forget;
  }
#endif
  RenderLock lock(*this);
  std::copy(items, items + n, items_);
  count_ = n;
}

void AudioSettingsActivity::fillRow(const int index, Row& row) {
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
#if CROSSFADE_AUDIO_LE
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
}

void AudioSettingsActivity::chooseOutput(const audio::OutputRoute route) {
  if (route == chosenRoute()) return;
#if CROSSFADE_AUDIO_LE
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
  rebuild();
}

void AudioSettingsActivity::pickVolume() {
  std::string labels[VOLUME_COUNT];
  const char* options[VOLUME_COUNT];
  for (int i = 0; i < VOLUME_COUNT; ++i) {
    labels[i] = std::to_string(VOLUMES[i]) + "%";
    options[i] = labels[i].c_str();
  }
  popup.show(tr(STR_AUDIO_STARTING_VOLUME), options, VOLUME_COUNT, volumeIndex(), [this](const int i) {
    if (i >= 0 && i < VOLUME_COUNT) {
      audio::settings().musicStartVolume = audio::settings().bookStartVolume = VOLUMES[i];
      audio::saveSettings();
    }
    requestUpdate();
  });
  requestUpdate();
}

void AudioSettingsActivity::activateIndex(const int index) {
  nav.selected = index;
  app.clearTapFlash();
  switch (items_[index]) {
    case Item::Output: {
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
      popup.show(tr(STR_AUDIO_OUTPUT), options, count, current, [this](const int i) {
        if (i >= 0) chooseOutput(routes[i]);
        requestUpdate();
      });
      break;
    }
    case Item::Volume:
      pickVolume();
      return;
#if CROSSFADE_AUDIO_LE
    case Item::Device: {
      const auto status = linkStatus();
      if (connected(status) || connecting(status)) {
        leaudio::off();
      } else {
        leaudio::connectAndPair();
      }
      break;
    }
    case Item::Find: {
      auto devices = makeUniqueNoThrow<AudioDevicesActivity>(renderer, mappedInput);
      if (!devices) {
        LOG_ERR("AUDIO", "OOM: Bluetooth devices");
        return;
      }
      startActivityForResult(std::move(devices), [this](const ActivityResult&) {
        rebuild();
        requestUpdate();
      });
      return;
    }
    case Item::Forget: {
      const auto status = linkStatus();
      const char* options[] = {tr(STR_AUDIO_FORGET_DEVICE), tr(STR_CANCEL)};
      popup.show(status.name, options, 2, -1, [this](const int i) {
        if (i == 0) {
          if (audio::LeLink* link = audio::defaultLeLink()) link->forget();
        }
        rebuild();
        requestUpdate();
      });
      break;
    }
#endif
    default:
      return;
  }
  requestUpdate();
}

void AudioSettingsActivity::work() {
#if CROSSFADE_AUDIO_LE
  const uint32_t now = millis();
  if (now - polledAt_ < POLL_MS) return;
  polledAt_ = now;
  uint32_t face = 0;
  if (bluetoothChosen()) {
    const auto status = linkStatus();
    face = audio::rules::hashText(statusWord(status), audio::rules::hashText(status.name) + status.saved);
  }
  if (face == shown_ || now - drawnAt_ < REDRAW_MS) return;
  shown_ = face;
  drawnAt_ = now;
  rebuild();
  requestUpdate();
#endif
}

#if CROSSFADE_AUDIO_LE

void AudioDevicesActivity::onEnter() {
  if (audio::LeLink* link = audio::defaultLeLink()) link->discover();
  read();
  AudioRowsActivity::onEnter();
}

void AudioDevicesActivity::onExit() {
  statusline::clear();
  AudioRowsActivity::onExit();
}

const char* AudioDevicesActivity::headerTitle() const { return tr(STR_AUDIO_BLUETOOTH); }

int AudioDevicesActivity::bottomBand() const { return radioNoteHeight(renderer, tr(STR_BT_RADIO_NOTE)); }

void AudioDevicesActivity::drawBottomBand(const Rect& area) { drawRadioNote(renderer, area, tr(STR_BT_RADIO_NOTE)); }

// True when the list differs from the one drawn.
bool AudioDevicesActivity::read() {
  audio::LeDevice found[MAX];
  int count = 0;
  const auto status = linkStatus();
  if (const audio::LeLink* link = audio::defaultLeLink()) count = link->devices(found, MAX);
  bool same = count == count_ && status.discovering == searching_;
  for (int i = 0; same && i < count; ++i) {
    same = strcmp(found[i].name, rows_[i].name) == 0 && found[i].chosen == rows_[i].chosen &&
           found[i].saved == rows_[i].saved && found[i].nearby == rows_[i].nearby;
  }
  if (same) return false;
  RenderLock lock(*this);
  std::copy(found, found + count, rows_);
  count_ = count;
  searching_ = status.discovering;
  if (searching_) {
    statusline::set(tr(STR_AUDIO_LOOKING));
  } else {
    statusline::clear();
  }
  return true;
}

// The last row searches again.
int AudioDevicesActivity::listCount() const { return count_ == 0 ? 0 : count_ + (searching_ ? 0 : 1); }

void AudioDevicesActivity::fillRow(const int index, Row& row) {
  if (index >= count_) {
    row.title = tr(STR_AUDIO_SEARCH_AGAIN);
    row.icon = UIIcon::Transfer;
    return;
  }
  const audio::LeDevice& device = rows_[index];
  row.title = device.name;
  row.icon = UIIcon::Headphones;
  row.muted = !device.nearby && !device.chosen;
  if (device.chosen) row.trailing = UIIcon::Done;
}

void AudioDevicesActivity::activateIndex(const int index) {
  app.clearTapFlash();
  audio::LeLink* link = audio::defaultLeLink();
  if (!link) return;
  if (index >= count_) {
    link->discover();
    requestUpdate();
    return;
  }
  link->choose(index);
  finish();
}

void AudioDevicesActivity::drawEmpty(const Rect& area) {
  GUI.drawEmptyState(renderer, area, BaseTheme::EmptyIcon::Music,
                     searching_ ? tr(STR_AUDIO_LOOKING) : tr(STR_AUDIO_DEVICE_NOT_FOUND),
                     tr(STR_AUDIO_PAIRING_HINT));
}

void AudioDevicesActivity::work() {
  const uint32_t now = millis();
  if (now - polledAt_ < 1000) return;
  polledAt_ = now;
  if (read()) requestUpdate();
  // Nothing in the list to tap: Confirm searches again.
  if (count_ == 0 && !searching_ && mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (audio::LeLink* link = audio::defaultLeLink()) link->discover();
  }
}

#endif  // CROSSFADE_AUDIO_LE

#endif  // CROSSFADE_AUDIO
