#include "AudioPlayerActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "AudioListActivity.h"
#include "AudioService.h"
#include "AudioSettingsActivity.h"
#include "AudioUi.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "audio/ListenRules.h"
#include "components/InputFeedback.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "components/theme/Theme.h"
#include "fontIds.h"

namespace {

// Design px.
constexpr int CHOICE_HEIGHT = 72;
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

// The bar shows the chapter of a book, else the whole file.
void AudioPlayerActivity::seekTo(const int x, const Rect& bar) {
  audio::NowPlaying np;
  auto& player = audio::Player::get();
  player.snapshot(np);
  if (np.durationMs == 0 || bar.width <= 0) return;
  const int64_t in = std::clamp(x - bar.x, 0, bar.width);
  player.seekInItem(static_cast<uint32_t>(std::min<int64_t>(in * np.durationMs / bar.width, np.durationMs - 1)));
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
  for (int i = 0; i < CHOICES; ++i) {
    if (!contains(hits.choice[i], x, y)) continue;
    haptic_feedback::touchAction();
    choose(hits.what[i]);
    return true;
  }
  if (!hits.controls.tap(x, y)) {
    if (!contains(hits.bar, x, y)) return false;
    haptic_feedback::touchAction();
    seekTo(x, hits.bar);
  }
  requestUpdate();
  return true;
}

void AudioPlayerActivity::loop() {
  auto& player = audio::Player::get();
  if (!player.active()) {  // it came to its end, or something else stopped it
    finish();
    return;
  }
  if (popup_.handleInput(mappedInput, [this] { requestUpdate(); })) return;

  Rect track;
  {
    RenderLock lock(*this);
    track = hits_.controls.volumeTrack();
  }
  if (volumeDrag_.update(renderer, mappedInput, track)) {
    if (!volumeDrag_.held()) {
      version_ = audio::Player::get().version();
      requestUpdate();
    }
    return;
  }

  using B = MappedInputManager::Button;
  if (keys_.update(mappedInput)) requestUpdate();
  if (mappedInput.wasReleased(B::Back)) {
    finish();
    return;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    AudioControls::togglePlay();
    requestUpdate();
    return;
  }
  if (handleTouch()) return;
  const auto swipe = mappedInput.wasSwipe();
  if (swipe == MappedInputManager::SwipeDir::Left || swipe == MappedInputManager::SwipeDir::Right) {
    player.skip(swipe == MappedInputManager::SwipeDir::Left ? 1 : -1);
    requestUpdate();
    return;
  }

  if (covers_.step()) requestUpdate();
  if (player.version() != version_ && !keys_.changing()) {
    version_ = player.version();
    requestUpdate();
  } else if (player.playing() && !popup_.isActive() && millis() - drawnAt_ >= drawAgainMs_) {
    requestUpdate();
  }
}

// The choices that fit what plays, as labeled tiles; what is on has a line under it.
void AudioPlayerActivity::drawChoices(const audio::NowPlaying& np, const Rect& band) {
  struct Item {
    Choice what;
    const MaskArt* art;
    std::string label;
    bool on;
  };
  std::vector<Item> items;
  items.reserve(CHOICES);
  char speed[16] = {};
  if (np.source == audio::Source::Music) {
    items.push_back({Choice::Shuffle, &icon_k_shuffle, tr(STR_AUDIO_SHUFFLE), np.shuffle});
    items.push_back({Choice::Repeat, np.repeat == audio::Repeat::One ? &icon_k_repeat_1 : &icon_k_repeat,
                     tr(STR_AUDIO_REPEAT), np.repeat != audio::Repeat::Off});
  } else {
    audio::rules::speedLabel(static_cast<uint16_t>(np.speed * 100.0f + 0.5f), speed, sizeof(speed));
    items.push_back({Choice::Speed, nullptr, tr(STR_AUDIO_SPEED), false});
  }
  Item sleep{Choice::Sleep, &icon_k_moon_star, tr(STR_SLEEP), np.sleep != audio::SleepTimer::Off};
  if (sleep.on && np.sleep != audio::SleepTimer::EndOfChapter) {
    char left[16];
    snprintf(left, sizeof(left), tr(STR_AUDIO_MINUTES_FORMAT), static_cast<int>((np.sleepLeftMs + 59999) / 60000));
    sleep.label = left;
  }
  items.push_back(sleep);
  if (np.source != audio::Source::Podcast) {
    items.push_back({Choice::List, &icon_k_list,
                     np.source == audio::Source::Book ? tr(STR_AUDIO_CHAPTERS) : tr(STR_AUDIO_QUEUE), false});
  }
  items.push_back({Choice::Output, &icon_k_headphones, tr(STR_AUDIO_OUTPUT), false});

  for (Rect& r : hits_.choice) r = Rect{0, 0, 0, 0};
  const int count = static_cast<int>(items.size());
  for (int i = 0; i < count; ++i) {
    const int x = band.width * i / count;
    const Rect rc{band.x + x, band.y, band.width * (i + 1) / count - x, band.height};
    menuCell(renderer, rc, items[i].art, items[i].label.c_str(), items[i].on);
    if (items[i].what == Choice::Speed) {
      // The speed itself, in the icon's place.
      const int icon = designToLogical(renderer, 24);
      const int content = icon + designToLogical(renderer, 4) + renderer.getLineHeight(UI_SMALL_FONT_ID);
      const int w = renderer.getTextWidth(UI_10_FONT_ID, speed, EpdFontFamily::BOLD);
      renderer.drawText(UI_10_FONT_ID, rc.x + (rc.width - w) / 2,
                        rc.y + (rc.height - content) / 2 + (icon - renderer.getLineHeight(UI_10_FONT_ID)) / 2, speed,
                        true, EpdFontFamily::BOLD);
    }
    hits_.choice[i] = rc;
    hits_.what[i] = items[i].what;
    inputfeedback::target(renderer, rc);
  }
}

void AudioPlayerActivity::render(RenderLock&&) {
  if (popup_.processRender(renderer, mappedInput)) return;
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const auto& metrics = UITheme::getMetrics();
  const int width = renderer.getScreenWidth();
  audio::NowPlaying np;
  audio::Player::get().snapshot(np);

  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, width, metrics.headerHeight}, tr(STR_AUDIO), nullptr,
                 /*backButton=*/true, /*battery=*/true);
  const int top = metrics.topPadding + metrics.headerHeight;

  // From the bottom up: what plays, the controls, the choices. The picture takes the rest.
  const AudioFoot foot = audioui::nowFoot(np);
  const int footTop = renderer.getScreenHeight() - audioFootHeight(renderer, foot);
  themeAudioFoot(renderer, footTop, foot);
  // The bar is at the very bottom.
  hits_.bar = Rect{d(16), renderer.getScreenHeight() - d(40), width - 2 * d(16), d(40)};

  const int volumeTop = footTop - AudioControls::volumeHeight(renderer);
  const int controlsTop = volumeTop - AudioControls::transportHeight(renderer);
  hits_.controls.draw(renderer, np, controlsTop, volumeTop, /*ready=*/true);
  const int line = d(1);
  const Rect band{0, controlsTop - line - d(CHOICE_HEIGHT), width, d(CHOICE_HEIGHT)};
  drawChoices(np, band);
  themeDottedHLine(renderer, 0, band.y + band.height, width, line);

  const int side = d(audioart::PLAYER);
  const int shownSide = std::min(side, band.y - top - d(8));
  if (shownSide >= d(48)) {  // a title of many lines can take all of its room
    char path[128];
    const auto cover = audioart::find(renderer, np.cover, audioart::PLAYER, covers_, path, sizeof(path));
    audioui::drawCover(renderer,
                       Rect{(width - shownSide) / 2, top + (band.y - top - shownSide) / 2, shownSide, shownSide}, cover,
                       path, audioui::placeholderFor(np.source));
  }

  drawnAt_ = millis();
  drawAgainMs_ = audioui::positionEveryMs(np);
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
