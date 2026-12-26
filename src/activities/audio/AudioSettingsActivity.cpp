#include "AudioSettingsActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <cstring>

#include "MappedInputManager.h"
#include "components/RadioNote.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"

#ifndef SIMULATOR
namespace {
audio::LeLinkStatus linkStatus() {
  audio::LeLinkStatus status;
  if (audio::LeLink* link = audio::defaultLeLink()) link->status(status);
  return status;
}
}  // namespace
#endif

void AudioSettingsActivity::onEnter() {
  rows_.rebuild();
  AudioRowsActivity::onEnter();
}

const char* AudioSettingsActivity::headerTitle() const { return tr(STR_AUDIO); }

void AudioSettingsActivity::fillRow(const int index, Row& row) {
  AudioSettingRows::Text text = rows_.text(index);
  row.title = std::move(text.title);
  row.value = std::move(text.value);
  if (text.heading) row.heading = text.heading;
}

void AudioSettingsActivity::activateIndex(const int index) {
  nav.selected = index;
  app.clearTapFlash();
  rows_.activate(index);
  requestUpdate();
}

void AudioSettingsActivity::changed() {
  {
    RenderLock lock(*this);
    rows_.rebuild();
  }
  requestUpdate();
}

void AudioSettingsActivity::findDevices() {
#ifndef SIMULATOR
  auto devices = makeUniqueNoThrow<AudioDevicesActivity>(renderer, mappedInput);
  if (!devices) {
    LOG_ERR("AUDIO", "OOM: Bluetooth devices");
    return;
  }
  startActivityForResult(std::move(devices), [this](const ActivityResult&) { changed(); });
#endif
}

void AudioSettingsActivity::work() {
  if (rows_.poll()) changed();
}

#ifndef SIMULATOR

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
  row.chosen = device.chosen;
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
  GUI.drawEmptyState(renderer, area, Theme::EmptyIcon::Music,
                     searching_ ? tr(STR_AUDIO_LOOKING) : tr(STR_AUDIO_DEVICE_NOT_FOUND), tr(STR_AUDIO_PAIRING_HINT));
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

#endif  // SIMULATOR
