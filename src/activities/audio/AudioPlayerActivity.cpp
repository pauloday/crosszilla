#include "AudioPlayerActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <memory>

#include "AudioListActivity.h"
#include "AudioService.h"
#include "AudioSettingsActivity.h"
#include "AudioUi.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "audio/ListenRules.h"
#include "components/DragLine.h"
#include "components/InputFeedback.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "components/theme/Theme.h"
#include "fontIds.h"

namespace {

// Design px.
constexpr int SIDE = 24;
constexpr int BAR_HEIGHT = 8;
constexpr int TRANSPORT_HEIGHT = 56;
constexpr int PLAY_SIZE = 56;
constexpr int ICON = 32;

constexpr int VOLUME_STEP = 5;
// The volume is drawn once the keys have rested this long: a refresh per step would lag behind the finger.
constexpr uint32_t VOLUME_SETTLE_MS = 350;

// How far the round arrows jump.
int jumpBackSeconds(const audio::Source s) { return s == audio::Source::Podcast ? 15 : 30; }
constexpr int JUMP_FORWARD_SECONDS = 30;

// What the bar shows: the chapter of a book, else the whole file.
struct Place {
  uint32_t at = 0;
  uint32_t total = 0;
};
Place placeOf(const audio::NowPlaying& np) { return {std::min(np.positionMs, np.durationMs), np.durationMs}; }

const char* sourceName(const audio::Source s) {
  switch (s) {
    case audio::Source::Book:
      if (audio::isNote(audio::Player::get().book() ? audio::Player::get().book()->path() : ""))
        return tr(STR_NOTES_TITLE);
      return tr(STR_APP_AUDIOBOOKS);
    case audio::Source::Podcast:
      return tr(STR_APP_PODCASTS);
    default:
      return tr(STR_APP_MUSIC);
  }
}

// Why nothing is heard, or nullptr.
const char* troubleOf(const audio::NowPlaying& np) {
  if (np.failed && np.outputReady) return tr(STR_AUDIO_CANNOT_PLAY);
  if (np.outputReady) return nullptr;
  // Paused since the reader started: the wired output starts with play, and only then finds the headphones.
  if (np.state == audio::PlayState::Paused && !audio::Output::get().usbHostStarted() &&
      audio::Player::get().outputRoute() == audio::OutputRoute::Usb) {
    return nullptr;
  }
  return audio::Player::get().outputRoute() == audio::OutputRoute::Usb ? tr(STR_AUDIO_PLUG_IN_HEADPHONES)
                                                                       : tr(STR_AUDIO_BLUETOOTH_NOT_CONNECTED);
}

}  // namespace

void AudioPlayerActivity::onEnter() {
  Activity::onEnter();
  audioservice::screenOpen(true);
  version_ = audio::Player::get().version();
  requestUpdate();
}

void AudioPlayerActivity::onExit() {
  audioservice::screenOpen(false);
  covers_.clear();
  Activity::onExit();
}

uint32_t AudioPlayerActivity::redrawEveryMs(const audio::NowPlaying& np) const {
  return np.durationMs < 10u * 60u * 1000u ? 10000 : 60000;
}

void AudioPlayerActivity::press(const Button button) {
  auto& player = audio::Player::get();
  switch (button) {
    case PREVIOUS:
      player.skip(-1);
      break;
    case JUMP_BACK:
      player.jump(-jumpBackSeconds(player.source()));
      break;
    case PLAY:
      player.togglePause();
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
  requestUpdate();
}

void AudioPlayerActivity::seekTo(const int x, const Rect& bar) {
  audio::NowPlaying np;
  auto& player = audio::Player::get();
  player.snapshot(np);
  const Place place = placeOf(np);
  if (place.total == 0 || bar.width <= 0) return;
  const int64_t in = std::clamp(x - bar.x, 0, bar.width);
  player.seekInItem(static_cast<uint32_t>(std::min<int64_t>(in * place.total / bar.width, place.total - 1)));
  requestUpdate();
}

void AudioPlayerActivity::pickSpeed() {
  audio::NowPlaying np;
  audio::Player::get().snapshot(np);
  char labels[audio::rules::kSpeedStepCount][12];
  const char* options[audio::rules::kSpeedStepCount];
  for (int i = 0; i < audio::rules::kSpeedStepCount; ++i) {
    audio::rules::speedLabel(audio::rules::kSpeedSteps[i], labels[i], sizeof(labels[i]));
    options[i] = labels[i];
  }
  popup_.show(tr(STR_AUDIO_SPEED), options, audio::rules::kSpeedStepCount,
              audio::rules::speedIndex(static_cast<uint16_t>(np.speed * 100.0f + 0.5f)), [this](const int i) {
                if (i >= 0 && i < audio::rules::kSpeedStepCount) {
                  audio::Player::get().setSpeed(static_cast<float>(audio::rules::kSpeedSteps[i]) / 100.0f);
                }
                requestUpdate();
              });
  requestUpdate();
}

void AudioPlayerActivity::pickSleep() {
  audio::NowPlaying np;
  audio::Player::get().snapshot(np);
  const char* options[] = {tr(STR_STATE_OFF),      tr(STR_AUDIO_SLEEP_15), tr(STR_AUDIO_SLEEP_30),
                           tr(STR_AUDIO_SLEEP_45), tr(STR_AUDIO_SLEEP_60), tr(STR_AUDIO_SLEEP_END_OF_CHAPTER)};
  const int count = np.source == audio::Source::Book ? 6 : 5;
  popup_.show(tr(STR_AUDIO_SLEEP_TIMER), options, count, static_cast<int>(np.sleep), [this](const int i) {
    if (i >= 0) audio::Player::get().setSleepTimer(static_cast<audio::SleepTimer>(i));
    requestUpdate();
  });
  requestUpdate();
}

void AudioPlayerActivity::openList() {
  audio::NowPlaying np;
  audio::Player::get().snapshot(np);
  const bool book = np.source == audio::Source::Book;
  auto list = makeUniqueNoThrow<AudioListActivity>(
      renderer, mappedInput, book ? AudioListActivity::Kind::Chapters : AudioListActivity::Kind::Queue, 0,
      book ? np.title : tr(STR_AUDIO_QUEUE), book ? np.bookPath : "");
  if (!list) {
    LOG_ERR("AUDIO", "OOM: audio list");
    return;
  }
  startActivityForResult(std::move(list), [this](const ActivityResult&) { requestUpdate(); });
}

bool AudioPlayerActivity::restoreState(JsonObjectConst) { return audio::Player::get().active(); }

bool AudioPlayerActivity::repeat(const screenstate::Step& step, const std::string& child) {
  const auto choice = static_cast<Choice>(step.index);
  if (step.kind != screenstate::Step::Kind::Action || choice < Choice::Speed || choice > Choice::Output) {
    return Activity::repeat(step, child);
  }
  choose(choice);
  return true;
}

void AudioPlayerActivity::choose(const Choice choice) {
  noteStep({screenstate::Step::Kind::Action, static_cast<int32_t>(choice), {}});
  auto& player = audio::Player::get();
  audio::NowPlaying np;
  player.snapshot(np);
  switch (choice) {
    case Choice::Shuffle:
      player.setShuffle(!np.shuffle);
      break;
    case Choice::Repeat:
      player.setRepeat(np.repeat == audio::Repeat::Off   ? audio::Repeat::All
                       : np.repeat == audio::Repeat::All ? audio::Repeat::One
                                                         : audio::Repeat::Off);
      break;
    case Choice::Speed:
      pickSpeed();
      return;
    case Choice::Sleep:
      pickSleep();
      return;
    case Choice::List:
      openList();
      return;
    case Choice::Output: {
      auto settings = makeUniqueNoThrow<AudioSettingsActivity>(renderer, mappedInput);
      if (settings) startActivityForResult(std::move(settings), [this](const ActivityResult&) { requestUpdate(); });
      return;
    }
    case Choice::None:
      return;
  }
  requestUpdate();
}

bool AudioPlayerActivity::handleTouch() {
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  Hits hits;
  {
    RenderLock lock(*this);
    hits = hits_;
  }
  using audioui::contains;
  auto& player = audio::Player::get();
  bool hit = true;
  for (int i = 0; i < BUTTONS; ++i) {
    if (contains(hits.button[i], x, y)) {
      haptic_feedback::touchAction();
      press(static_cast<Button>(i));
      return true;
    }
  }
  for (int i = 0; i < CHOICES; ++i) {
    if (contains(hits.choice[i], x, y)) {
      haptic_feedback::touchAction();
      choose(hits.what[i]);
      return true;
    }
  }
  if (contains(hits.minus, x, y)) {
    player.volumeStep(-VOLUME_STEP);
  } else if (contains(hits.plus, x, y)) {
    player.volumeStep(VOLUME_STEP);
  } else if (contains(hits.bar, x, y)) {
    seekTo(x, hits.bar);
  } else {
    hit = false;
  }
  if (hit) {
    haptic_feedback::touchAction();
    requestUpdate();
  }
  return hit;
}

// The volume follows the finger; the slider is drawn once, when it lifts.
bool AudioPlayerActivity::dragVolume() {
  int x = 0;
  int y = 0;
  if (draggingVolume_ && !mappedInput.isScreenTouchHeld(x, y)) {
    draggingVolume_ = false;
    requestUpdate();
    return true;
  }
  const bool landed = !draggingVolume_ && mappedInput.wasScreenTouchPressed(x, y);
  if (!draggingVolume_ && !landed) return false;
  Rect track;
  {
    RenderLock lock(*this);
    track = hits_.track;
  }
  auto& player = audio::Player::get();
  if (landed) {
    if (!audioui::contains(track, x, y)) return false;
    draggingVolume_ = true;
    haptic_feedback::touchAction();
    audio::NowPlaying np;
    player.snapshot(np);
    dragline::begin(renderer, track, np.volume * 10);
  }
  const int volume = std::clamp((x - track.x) * 100 / std::max(1, track.width), 0, 100);
  if (volume != player.volume()) player.setVolume(volume);
  dragline::moveTo(volume * 10);
  return true;
}

void AudioPlayerActivity::loop() {
  auto& player = audio::Player::get();
  if (!player.active()) {  // it came to its end, or something else stopped it
    finish();
    return;
  }
  if (popup_.handleInput(mappedInput, [this] { requestUpdate(); })) return;

  if (dragVolume()) return;

  using B = MappedInputManager::Button;
  const uint32_t now = millis();
  const B keys[2] = {B::Up, B::Down};
  for (int i = 0; i < 2; ++i) {
    if (repeats_[i].update(mappedInput.wasPressed(keys[i]), mappedInput.isPressed(keys[i]), now) !=
        KeyRepeat::Step::None) {
      player.volumeStep(i == 0 ? VOLUME_STEP : -VOLUME_STEP);
      volumeAt_ = now ? now : 1;
      version_ = player.version();
    }
  }
  if (volumeAt_ && now - volumeAt_ >= VOLUME_SETTLE_MS) {
    volumeAt_ = 0;
    requestUpdate();
  }
  if (mappedInput.wasReleased(B::Back)) {
    finish();
    return;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    press(PLAY);
    return;
  }
  if (handleTouch()) return;
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Left || swipe == MappedInputManager::SwipeDir::Right) {
    press(swipe == MappedInputManager::SwipeDir::Left ? NEXT : PREVIOUS);
    return;
  }

  if (covers_.step()) requestUpdate();
  if (player.version() != version_ && !volumeAt_) {
    version_ = player.version();
    requestUpdate();
  } else if (player.playing() && !popup_.isActive() && now - drawnAt_ >= 10000) {
    audio::NowPlaying np;
    player.snapshot(np);
    if (now - drawnAt_ >= redrawEveryMs(np)) requestUpdate();
  }
}

void AudioPlayerActivity::drawTransport(const audio::NowPlaying& np, const int y) {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const int width = renderer.getScreenWidth();
  struct Slot {
    Button button;
    const MaskArt* art;
    int seconds;  // written in the arrow
  };
  Slot slots[BUTTONS];
  int count = 0;
  const bool podcast = np.source == audio::Source::Podcast;
  const bool music = np.source == audio::Source::Music;
  const MaskArt& play = np.state == audio::PlayState::Playing ? icon_k_pause : icon_k_play;
  if (!podcast) slots[count++] = {PREVIOUS, &icon_k_previous, 0};
  if (!music) slots[count++] = {JUMP_BACK, &icon_k_jumpBack, jumpBackSeconds(np.source)};
  slots[count++] = {PLAY, &play, 0};
  if (!music) slots[count++] = {JUMP_FORWARD, &icon_k_jumpForward, JUMP_FORWARD_SECONDS};
  if (!podcast) slots[count++] = {NEXT, &icon_k_next, 0};

  for (Rect& r : hits_.button) r = Rect{0, 0, 0, 0};
  const int cell = std::min((width - 2 * d(SIDE)) / count, d(80));
  const int left = (width - cell * count) / 2;
  const int height = d(TRANSPORT_HEIGHT);
  for (int i = 0; i < count; ++i) {
    const Rect hit{left + i * cell, y, cell, height};
    hits_.button[slots[i].button] = hit;
    inputfeedback::target(renderer, hit);
    const bool main = slots[i].button == PLAY;
    if (main) {
      const int size = d(PLAY_SIZE);
      themePlate(renderer, Rect{hit.x + (cell - size) / 2, y + (height - size) / 2, size, size}, d(8), true, true,
                 true);
    }
    const int size = d(ICON);
    drawMaskArt(renderer, *slots[i].art, UI_ICON_SRC, hit.x + (cell - size) / 2, y + (height - size) / 2, size, !main);
    if (slots[i].seconds) {
      char text[4];
      snprintf(text, sizeof(text), "%d", slots[i].seconds);
      const int tw = renderer.getTextWidth(UI_CAPTION_FONT_ID, text, EpdFontFamily::BOLD);
      renderer.drawText(UI_CAPTION_FONT_ID, hit.x + (cell - tw) / 2,
                        y + (height - renderer.getLineHeight(UI_CAPTION_FONT_ID)) / 2 + d(1), text, true,
                        EpdFontFamily::BOLD);
    }
  }
}

void AudioPlayerActivity::drawChoices(const audio::NowPlaying& np, const Rect& band) {
  struct Item {
    Choice what;
    const MaskArt* art;
    char label[16];
    bool on;
  };
  Item items[CHOICES] = {};
  int count = 0;
  if (np.source == audio::Source::Music) {
    items[count++] = {Choice::Shuffle, &icon_k_shuffle, "", np.shuffle};
    items[count++] = {Choice::Repeat, np.repeat == audio::Repeat::One ? &icon_k_repeatOne : &icon_k_repeat, "",
                      np.repeat != audio::Repeat::Off};
  } else {
    Item& speed = items[count++];
    speed.what = Choice::Speed;
    audio::rules::speedLabel(static_cast<uint16_t>(np.speed * 100.0f + 0.5f), speed.label, sizeof(speed.label));
  }
  Item& sleep = items[count++];
  sleep.what = Choice::Sleep;
  sleep.art = &icon_k_sleep;
  sleep.on = np.sleep != audio::SleepTimer::Off;
  if (sleep.on && np.sleep != audio::SleepTimer::EndOfChapter) {
    snprintf(sleep.label, sizeof(sleep.label), tr(STR_AUDIO_MINUTES_FORMAT),
             static_cast<int>((np.sleepLeftMs + 59999) / 60000));
  }
  if (np.source != audio::Source::Podcast) items[count++] = {Choice::List, &icon_k_list, "", false};
  items[count++] = {Choice::Output, &icon_k_headphones, "", false};

  // A row of cells from edge to edge, as the bar of the audio home.
  for (Rect& r : hits_.choice) r = Rect{0, 0, 0, 0};
  for (int i = 0; i < count; ++i) {
    const int x = band.width * i / count;
    const Rect rc{band.x + x, band.y, band.width * (i + 1) / count - x, band.height};
    themeCell(renderer, rc);
    readerSegment(renderer, rc, items[i].label, items[i].on, items[i].art);
    hits_.choice[i] = rc;
    hits_.what[i] = items[i].what;
    inputfeedback::target(renderer, hits_.choice[i]);
  }
}

void AudioPlayerActivity::render(RenderLock&&) {
  if (popup_.processRender(renderer, mappedInput)) return;
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const auto& metrics = UITheme::getMetrics();
  const int width = renderer.getScreenWidth();
  const Rect content = UITheme::getContentArea(renderer);
  audio::NowPlaying np;
  audio::Player::get().snapshot(np);

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, width, metrics.headerHeight}, sourceName(np.source), nullptr,
                 true);
  const int top = metrics.topPadding + metrics.headerHeight;

  const int bandHeight = GUI.segmentedFooterHeight(renderer);
  const Rect band{0, content.y + content.height - bandHeight, width, bandHeight};

  // From the bottom up: volume, transport, bar with its times. The picture and the texts take the rest.
  const int sliderHeight = readerSliderHeight(renderer);
  const int sliderTop = band.y - sliderHeight;
  const int transportTop = sliderTop - d(TRANSPORT_HEIGHT);
  const int timesTop = transportTop - d(26);
  const int barTop = timesTop - d(4) - d(BAR_HEIGHT);

  const bool book = np.source == audio::Source::Book;
  const char* extra = book ? np.chapter : np.source == audio::Source::Podcast ? np.album : "";
  const int titleLines = static_cast<int>(
      renderer.wrappedText(UI_12_FONT_ID, np.title, width - 2 * d(SIDE), 2, EpdFontFamily::BOLD).size());
  const int textHeight = titleLines * d(24) + (np.artist[0] ? d(20) : 0) + (extra[0] ? d(20) : 0);
  const int room = barTop - d(12) - top;
  int side = audioart::PLAYER_LEAST;
  for (const int larger : {audioart::PLAYER_SMALL, audioart::PLAYER}) {
    if (room - textHeight - d(20) >= d(larger)) side = larger;
  }
  int y = top + std::max(d(8), (room - textHeight - d(12) - d(side)) / 2);
  char path[128];
  const auto cover = audioart::find(renderer, np.cover, side, covers_, path, sizeof(path));
  audioui::drawCover(renderer, Rect{(width - d(side)) / 2, y, d(side), d(side)}, cover, path,
                     audioui::placeholderFor(np.source));
  y += d(side) + d(12);
  y = audioui::drawCentred(renderer, UI_12_FONT_ID, np.title, y, d(24), 2, true, Shade::INK);
  y = audioui::drawCentred(renderer, UI_10_FONT_ID, np.artist, y, d(20), 1, false, Shade::SECONDARY);
  audioui::drawCentred(renderer, UI_10_FONT_ID, extra, y, d(20), 1, false, Shade::SECONDARY);

  // The bar.
  const Place place = placeOf(np);
  const int barWidth = width - 2 * d(SIDE);
  const int radius = d(BAR_HEIGHT) / 2;
  themeGrayFill(renderer, d(SIDE), barTop, barWidth, d(BAR_HEIGHT), Shade::TRACK);
  const int done = place.total ? static_cast<int>(static_cast<int64_t>(barWidth) * place.at / place.total) : 0;
  if (done > 0) themeGrayFill(renderer, d(SIDE), barTop, done, d(BAR_HEIGHT), Shade::STRONG);
  renderer.maskRoundedRectOutsideCorners(d(SIDE), barTop, barWidth, d(BAR_HEIGHT), radius);
  hits_.bar = Rect{d(SIDE), barTop - d(14), barWidth, d(BAR_HEIGHT) + d(28)};

  // Its times, and between them the place in the book or the queue, or why nothing is heard.
  char left[16];
  char right[20];
  audioui::clockLabel(place.at, left, sizeof(left));
  right[0] = '-';
  audioui::clockLabel(place.total - place.at, right + 1, sizeof(right) - 1);
  const int font = UI_SMALL_FONT_ID;
  const int ty = timesTop + (d(20) - renderer.getLineHeight(font)) / 2;
  const int rw = renderer.getTextWidth(font, right);
  const int lw = renderer.getTextWidth(font, left);
  audioui::drawLine(renderer, font, left, d(SIDE), ty, barWidth, false, Shade::SECONDARY);
  audioui::drawLine(renderer, font, right, width - d(SIDE) - rw, ty, rw + d(4), false, Shade::SECONDARY);
  char middle[96] = {};
  if (const char* trouble = troubleOf(np)) {
    snprintf(middle, sizeof(middle), "%s", trouble);
  } else if (np.count > 1) {
    snprintf(middle, sizeof(middle), tr(STR_AUDIO_OF_FORMAT), np.index + 1, np.count);
    if (book && np.bookDurationMs > np.bookPositionMs) {
      char rest[48];
      audioui::timeLeft(audio::rules::listeningLeftMs(np.bookPositionMs, np.bookDurationMs,
                                                      static_cast<uint16_t>(np.speed * 100.0f + 0.5f)),
                        rest, sizeof(rest));
      const size_t n = strlen(middle);
      snprintf(middle + n, sizeof(middle) - n, " \xC2\xB7 %s", rest);
    }
  }
  const int room2 = barWidth - 2 * std::max(lw, rw) - d(16);
  const std::string fitted = renderer.truncatedText(font, middle, room2);
  audioui::drawLine(renderer, font, fitted.c_str(), (width - renderer.getTextWidth(font, fitted.c_str())) / 2, ty,
                    room2 + d(4), false, Shade::SECONDARY);

  drawTransport(np, transportTop);

  const Rect slider{0, sliderTop, width, sliderHeight};
  char volume[32];
  snprintf(volume, sizeof(volume), tr(STR_AUDIO_VOLUME_PERCENT_FORMAT), np.volume);
  readerSliderRects(renderer, slider, hits_.minus, hits_.track, hits_.plus);
  readerSlider(renderer, slider, "", volume, np.volume * 10, false);
  inputfeedback::target(renderer, hits_.minus);
  inputfeedback::target(renderer, hits_.plus);
  drawChoices(np, band);

  drawnAt_ = millis();
  drawnPositionMs_ = place.at;
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

