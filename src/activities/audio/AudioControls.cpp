#include "AudioControls.h"

#include <Arduino.h>
#include <I18n.h>

#include <algorithm>
#include <cstdio>

#include "AudioModel.h"
#include "AudioUi.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "components/DragLine.h"
#include "components/InputFeedback.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "voice/NoteRecorder.h"

namespace {
// Design px.
constexpr int TRANSPORT_HEIGHT = 72;
constexpr int PLAY_ICON = 48;
constexpr int ICON = 32;

constexpr uint32_t VOLUME_SETTLE_MS = 350;

// How far the round arrows jump.
int jumpBackSeconds(const audio::Source s) { return s == audio::Source::Podcast ? 15 : 30; }
constexpr int JUMP_FORWARD_SECONDS = 30;
}  // namespace

int AudioControls::transportHeight(const GfxRenderer& r) { return designToLogical(r, TRANSPORT_HEIGHT); }

int AudioControls::volumeHeight(const GfxRenderer& r) { return readerSliderHeight(r); }

void AudioControls::draw(const GfxRenderer& r, const audio::NowPlaying& np, const int top, const int volumeTop,
                         const bool ready) {
  const auto d = [&r](const int px) { return designToLogical(r, px); };
  struct Slot {
    Button button;
    const MaskArt* art;
    int seconds;  // written in the arrow
  };
  Slot slots[BUTTONS];
  int count = 0;
  const bool podcast = np.source == audio::Source::Podcast;
  const bool book = np.source == audio::Source::Book;
  const MaskArt& play = np.state == audio::PlayState::Playing ? icon_k_pause : icon_k_play;
  if (!podcast) slots[count++] = {PREVIOUS, &icon_k_skip_back, 0};
  if (podcast || book) slots[count++] = {JUMP_BACK, &icon_k_rotate_ccw, jumpBackSeconds(np.source)};
  slots[count++] = {PLAY, &play, 0};
  if (podcast || book) slots[count++] = {JUMP_FORWARD, &icon_k_rotate_cw, JUMP_FORWARD_SECONDS};
  if (!podcast) slots[count++] = {NEXT, &icon_k_skip_forward, 0};

  for (Rect& rc : button_) rc = Rect{0, 0, 0, 0};
  const int width = r.getScreenWidth();
  const int height = transportHeight(r);
  const bool active = np.state != audio::PlayState::Stopped;
  for (int i = 0; i < count; ++i) {
    const int x = width * i / count;
    const Rect cell{x, top, width * (i + 1) / count - x, height};
    const bool main = slots[i].button == PLAY;
    const int size = d(main ? PLAY_ICON : ICON);
    const int ix = cell.x + (cell.width - size) / 2;
    const int iy = cell.y + (height - size) / 2;
    if (active || (main && ready)) {
      drawMaskArt(r, *slots[i].art, UI_ICON_SRC, ix, iy, size);
      button_[slots[i].button] = cell;
      inputfeedback::target(r, cell);
    } else {
      drawMaskIcon(r, slots[i].art->ink, UI_ICON_SRC, UI_ICON_SRC, true, ix, iy, size, size, true, Shade::TERTIARY);
    }
    if (slots[i].seconds) {
      char text[4];
      snprintf(text, sizeof(text), "%d", slots[i].seconds);
      const int tw = r.getTextWidth(UI_CAPTION_FONT_ID, text, EpdFontFamily::BOLD);
      r.drawText(UI_CAPTION_FONT_ID, cell.x + (cell.width - tw) / 2,
                 cell.y + (height - r.getLineHeight(UI_CAPTION_FONT_ID)) / 2 + d(1), text, true, EpdFontFamily::BOLD);
    }
  }

  const Rect slider{0, volumeTop, width, volumeHeight(r)};
  char volume[8];
  snprintf(volume, sizeof(volume), "%d%%", np.volume);
  readerSliderRects(r, slider, minus_, track_, plus_);
  readerSlider(r, slider, tr(STR_BTN_VOLUME), volume, np.volume * 10, false);
  inputfeedback::target(r, minus_);
  inputfeedback::target(r, plus_);
}

// With nothing loaded, play goes on with what was heard last, at the volume that the slider shows.
void AudioControls::togglePlay() {
  auto& player = audio::Player::get();
  if (!player.playing()) voice::recorder::stop();
  if (player.active()) {
    player.togglePause();
  } else {
    audio::NowPlaying np;
    player.snapshot(np);
    if (audiomodel::resumeLast()) player.setVolume(np.volume);
  }
}

void AudioControls::press(const Button button) {
  auto& player = audio::Player::get();
  switch (button) {
    case PREVIOUS:
      player.skip(-1);
      break;
    case JUMP_BACK:
      player.jump(-jumpBackSeconds(player.source()));
      break;
    case PLAY:
      togglePlay();
      break;
    case JUMP_FORWARD:
      player.jump(JUMP_FORWARD_SECONDS);
      break;
    case NEXT:
      player.skip(1);
      break;
    default:
      break;
  }
}

bool AudioControls::tap(const int x, const int y) const {
  using audioui::contains;
  auto& player = audio::Player::get();
  for (int i = 0; i < BUTTONS; ++i) {
    if (!contains(button_[i], x, y)) continue;
    haptic_feedback::touchAction();
    press(static_cast<Button>(i));
    return true;
  }
  if (contains(minus_, x, y)) {
    player.volumeStep(-VOLUME_STEP);
  } else if (contains(plus_, x, y)) {
    player.volumeStep(VOLUME_STEP);
  } else {
    return false;
  }
  haptic_feedback::touchAction();
  return true;
}

bool VolumeKeys::update(const MappedInputManager& input) {
  using B = MappedInputManager::Button;
  const uint32_t now = millis();
  const B keys[2] = {B::Up, B::Down};
  for (int i = 0; i < 2; ++i) {
    if (repeats_[i].update(input.wasPressed(keys[i]), input.isPressed(keys[i]), now) != KeyRepeat::Step::None) {
      audio::Player::get().volumeStep(i == 0 ? AudioControls::VOLUME_STEP : -AudioControls::VOLUME_STEP);
      changedAt_ = now ? now : 1;
    }
  }
  if (!changedAt_ || now - changedAt_ < VOLUME_SETTLE_MS) return false;
  changedAt_ = 0;
  return true;
}

int VolumeDrag::permille(const Rect& track, const int volume) {
  return track.height > track.width ? 1000 - volume * 10 : volume * 10;
}

bool VolumeDrag::update(const GfxRenderer& r, const MappedInputManager& input, const Rect& track) {
  int x = 0;
  int y = 0;
  if (held_ && !input.isScreenTouchHeld(x, y)) {
    held_ = false;
    return true;
  }
  auto& player = audio::Player::get();
  if (!held_) {
    if (!input.wasScreenTouchPressed(x, y) || !audioui::contains(track, x, y)) return false;
    held_ = true;
    haptic_feedback::touchAction();
    audio::NowPlaying np;
    player.snapshot(np);
    dragline::begin(r, track, permille(track, np.volume));
  }
  const bool down = track.height > track.width;
  const int along = down ? track.y + track.height - y : x - track.x;
  const int volume = std::clamp(along * 100 / std::max(1, down ? track.height : track.width), 0, 100);
  if (volume != player.volume()) player.setVolume(volume);
  dragline::moveTo(permille(track, volume));
  return true;
}
