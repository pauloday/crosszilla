#include "AudioHomeActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <memory>

#include "AudioBooksActivity.h"
#include "AudioPlayerActivity.h"
#include "AudioService.h"
#include "AudioShelfActivity.h"
#include "AudioUi.h"
#include "CrossPointState.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "NotesActivity.h"
#include "UiFontIds.h"
#include "activities/ActivityManager.h"
#include "components/InputFeedback.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "voice/Transcriber.h"
#include "voice/VoiceNotes.h"

namespace {
// Design px.
constexpr int RECORD_HEIGHT = 110;
constexpr int TILE_HEIGHT = 84;
constexpr int RECORD_ICON = 40;
constexpr int STOP_PLATE = 44;
constexpr int STOP_SQUARE = 16;
constexpr int LABEL_LINE = 20;
constexpr int LABEL_GAP = 8;

// How often the running length is drawn: each is a refresh, so a long recording counts in larger steps.
constexpr uint32_t COUNT_EACH_SECOND_S = 60;
constexpr uint32_t LENGTH_EVERY_S = 5;
}  // namespace

void AudioHomeActivity::onEnter() {
  Activity::onEnter();
  APP_STATE.viewing(CrossPointState::Content::Audio);
  audioservice::screenOpen(true);
  version_ = audio::Player::get().version();
  readLast();
  requestUpdate();
}

void AudioHomeActivity::onExit() {
  if (voice::recorder::state() == voice::recorder::State::Recording) {
    voice::recorder::stopAndWait();
    if (voice::transcriber::ready()) voice::transcriber::add(voice::recorder::path());
  } else {
    voice::recorder::stop();
  }
  audioservice::screenOpen(false);
  Activity::onExit();
}

void AudioHomeActivity::readLast() {
  audio::recent::Item item;
  if (!audio::Player::get().active()) audio::recent::list(&item, 1);
  RenderLock lock(*this);
  last_ = item;
}

// A message box: these texts are longer than the status line.
void AudioHomeActivity::say(const char* text) {
  const char* ok[] = {tr(STR_OK_BUTTON)};
  popup_.showMessage("", text, ok, 1, -1, [this](int) { requestUpdate(); });
  requestUpdate();
}

bool AudioHomeActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action || step.index < 0 || step.index > PLAYER) {
    return Activity::repeat(step, child);
  }
  if (step.index == PLAYER && !audio::Player::get().active()) return false;
  open(step.index);
  return true;
}

void AudioHomeActivity::open(const int what) {
  noteStep({screenstate::Step::Kind::Action, what, {}});
  std::unique_ptr<Activity> screen;
  switch (what) {
    case MUSIC:
      screen = makeUniqueNoThrow<AudioShelfActivity>(renderer, mappedInput, AudioShelfActivity::Kind::Music);
      break;
    case PODCASTS:
      screen = makeUniqueNoThrow<AudioShelfActivity>(renderer, mappedInput, AudioShelfActivity::Kind::Podcasts);
      break;
    case BOOKS:
      screen = makeUniqueNoThrow<AudioBooksActivity>(renderer, mappedInput);
      break;
    case RECORDINGS:
      screen = makeUniqueNoThrow<NotesActivity>(renderer, mappedInput);
      break;
    default:
      screen = makeUniqueNoThrow<AudioPlayerActivity>(renderer, mappedInput);
      break;
  }
  if (!screen) {
    LOG_ERR("AUDIO", "OOM: audio screen %d", what);
    return;
  }
  startActivityForResult(std::move(screen), [this](const ActivityResult&) {
    audioservice::screenOpen(true);
    readLast();
    requestUpdate();
  });
}

void AudioHomeActivity::toggleRecording() {
  using voice::recorder::State;
  if (voice::recorder::state() != State::Idle) {
    voice::recorder::stop();
    return;
  }
  if (!voice::recorder::available()) {
    say(tr(STR_NOTES_NO_MICROPHONE));
    return;
  }
  auto& player = audio::Player::get();
  if (player.playing()) player.pause();
  player.releaseMemory();
  if (!voice::recorder::start(voice::newNotePath())) say(tr(STR_NOTES_NO_MEMORY));
}

void AudioHomeActivity::watchRecorder() {
  using voice::recorder::State;
  voice::recorder::onScreen();
  if (!audio::Player::get().playing()) voice::recorder::prepare();
  const State now = voice::recorder::state();
  if (now != recording_) {
    {
      RenderLock lock(*this);
      recording_ = now;
      shownSeconds_ = 0;
    }
    if (now == State::Idle) {
      using voice::recorder::Problem;
      switch (voice::recorder::problem()) {
        case Problem::None:
          break;
        case Problem::NoMicrophone:
          say(tr(STR_NOTES_NO_MICROPHONE));
          break;
        case Problem::Silent:
          say(tr(STR_NOTES_SILENT));
          break;
        case Problem::Card:
          say(tr(STR_AUDIO_CARD_ERROR));
          break;
        case Problem::Memory:
          say(tr(STR_NOTES_NO_MEMORY));
          break;
      }
      if (voice::transcriber::ready()) voice::transcriber::add(voice::recorder::path());
    }
    requestUpdate();
  }
  uint32_t seconds = voice::recorder::lengthMs() / 1000;
  if (seconds > COUNT_EACH_SECOND_S) seconds = seconds / LENGTH_EVERY_S * LENGTH_EVERY_S;
  if (now == State::Recording && seconds != shownSeconds_) {
    shownSeconds_ = seconds;
    requestUpdate();
  }
}

bool AudioHomeActivity::handleTap() {
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  Hits hits;
  {
    RenderLock lock(*this);
    hits = hits_;
  }
  using audioui::contains;
  navstrip::Place place;
  if (hits.header.placeAt(x, y, place)) {
    haptic_feedback::touchAction();
    if (place != navstrip::Place::Audio) activityManager.goToPlace(place);
    return true;
  }
  if (contains(hits.record, x, y)) {
    haptic_feedback::touchAction();
    toggleRecording();
    return true;
  }
  for (int i = 0; i < TILES; ++i) {
    if (!contains(hits.tile[i], x, y)) continue;
    haptic_feedback::touchAction();
    open(i);
    return true;
  }
  if (hits.controls.tap(x, y)) {
    requestUpdate();
    return true;
  }
  if (contains(hits.foot, x, y)) {
    haptic_feedback::touchAction();
    open(PLAYER);
    return true;
  }
  return false;
}

bool AudioHomeActivity::handleHomeGesture() {
  activityManager.goBackFromAudio();
  return true;
}

void AudioHomeActivity::loop() {
  using B = MappedInputManager::Button;
  watchRecorder();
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
  if (keys_.update(mappedInput)) requestUpdate();
  if (mappedInput.wasReleased(B::Back)) {
    activityManager.goBackFromAudio();
    return;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    AudioControls::togglePlay();
    requestUpdate();
    return;
  }
  if (handleTap()) return;

  auto& player = audio::Player::get();
  if (player.version() != version_ && !keys_.changing()) {
    version_ = player.version();
    if (!player.active()) readLast();  // it came to its end
    requestUpdate();
  } else if (player.playing() && !popup_.isActive() && millis() - drawnAt_ >= drawAgainMs_) {
    requestUpdate();
  }
}

// The microphone, or while it records the square that stops it.
void AudioHomeActivity::drawRecord(const Rect& cell) {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const bool on = recording_ != voice::recorder::State::Idle;
  const int plate = d(STOP_PLATE);
  int y = cell.y + (cell.height - plate - d(LABEL_GAP) - d(LABEL_LINE)) / 2;
  if (on) {
    const int x = cell.x + (cell.width - plate) / 2;
    const int square = d(STOP_SQUARE);
    const int inset = (plate - square) / 2;
    renderer.fillRoundedRect(x, y, plate, plate, d(12), Color::Black);
    renderer.fillRoundedRect(x + inset, y + inset, square, square, d(2), Color::White);
  } else {
    const int icon = d(RECORD_ICON);
    drawMaskArt(renderer, icon_k_microphone, UI_ICON_SRC, cell.x + (cell.width - icon) / 2, y + (plate - icon) / 2,
                icon);
  }
  y += plate + d(LABEL_GAP);
  const char* label = on ? tr(STR_NOTES_STOP_SHORT) : tr(STR_NOTES_RECORD);
  const int w = renderer.getTextWidth(UI_TILE_FONT_ID, label, EpdFontFamily::BOLD);
  renderer.drawText(UI_TILE_FONT_ID, cell.x + (cell.width - w) / 2,
                    y + (d(LABEL_LINE) - renderer.getLineHeight(UI_TILE_FONT_ID)) / 2, label, true,
                    EpdFontFamily::BOLD);
  inputfeedback::target(renderer, cell);
}

TitleFoot AudioHomeActivity::foot(const audio::NowPlaying& np) const {
  using voice::recorder::State;
  TitleFoot foot;
  if (recording_ == State::Idle && np.state != audio::PlayState::Stopped) {
    foot = audioui::nowFoot(np);
    foot.battery = false;  // it is at the top
    return foot;
  }
  foot.inMenu = true;
  foot.bar = false;
  switch (recording_) {
    case State::Starting:
      foot.title = tr(STR_NOTES_STARTING);
      break;
    case State::Recording: {
      char clock[16];
      audioui::clockLabel(shownSeconds_ * 1000, clock, sizeof(clock));
      foot.right = clock;
      foot.title = tr(STR_NOTES_RECORDING);
      foot.sub = tr(STR_NOTES_TAP_STOP);
      break;
    }
    case State::Saving:
      foot.title = tr(STR_NOTES_SAVING);
      break;
    case State::Idle:
      if (last_.kind == audio::recent::Kind::None) {
        foot.title = tr(STR_AUDIO_NOTHING_PLAYING);
      } else {
        foot.title = last_.title;
        foot.sub = last_.by;
      }
      break;
  }
  return foot;
}

void AudioHomeActivity::render(RenderLock&&) {
  if (popup_.processRender(renderer, mappedInput)) return;
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const auto& metrics = UITheme::getMetrics();
  const int width = renderer.getScreenWidth();
  audio::NowPlaying np;
  audio::Player::get().snapshot(np);
  if (!audio::Player::get().active()) {
    const auto volume = np.volume;
    np = audio::NowPlaying{};
    np.volume = volume;
  }

  renderer.clearScreen();
  GUI.drawLibraryHeader(renderer, Rect{0, metrics.topPadding, width, GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/true, navstrip::Place::Audio, hits_.header);
  const int top = metrics.topPadding + GUI.libraryHeaderHeight(renderer);

  const TitleFoot shown = foot(np);
  const int footTop = renderer.getScreenHeight() - titleFootHeight(renderer, shown);

  // A foot with a long title takes its room from the two blocks at the top.
  const int line = d(1);
  const int controls = AudioControls::height(renderer);
  const int wanted = d(RECORD_HEIGHT) + 2 * d(TILE_HEIGHT);
  const int upper = std::min(wanted, footTop - controls - top - 2 * line);
  const int recordHeight = upper * d(RECORD_HEIGHT) / wanted;
  const int tileHeight = (upper - recordHeight) / 2;

  hits_.record = Rect{0, top, width, recordHeight};
  drawRecord(hits_.record);
  // Where the quick settings have it.
  themeBattery(renderer, Rect{d(16), top, width, d(48)});
  int y = top + recordHeight;
  themeDottedHLine(renderer, 0, y, width, line);
  y += line;
  const struct {
    const MaskArt* icon;
    const char* label;
  } tiles[TILES] = {
      {&icon_k_music, tr(STR_APP_MUSIC)},
      {&icon_k_headphones, tr(STR_APP_AUDIOBOOKS)},
      {&icon_k_podcast, tr(STR_APP_PODCASTS)},
      {&icon_k_fileOther, tr(STR_NOTES_RECORDINGS)},
  };
  for (int i = 0; i < TILES; ++i) {
    const int x = i % 2 * (width / 2);
    const Rect cell{x, y + i / 2 * tileHeight, i % 2 ? width - x : width / 2, tileHeight};
    menuCell(renderer, cell, tiles[i].icon, tiles[i].label);
    hits_.tile[i] = cell;
    inputfeedback::target(renderer, cell);
  }
  y += 2 * tileHeight;
  themeDottedHLine(renderer, 0, y, width, line);
  y += line;

  // In the middle of what is left under a title of two lines, so that they stay where they are from one song to the
  // next.
  const int usual = std::min(footTop, renderer.getScreenHeight() - d(112));
  hits_.controls.draw(renderer, np, y + std::max(0, (usual - y - controls) / 2),
                      last_.kind != audio::recent::Kind::None);

  themeTitleFoot(renderer, footTop, shown);
  hits_.foot = Rect{0, 0, 0, 0};
  if (np.state != audio::PlayState::Stopped && recording_ == voice::recorder::State::Idle) {
    hits_.foot = Rect{0, footTop, width, renderer.getScreenHeight() - footTop};
    inputfeedback::target(renderer, hits_.foot);
  }

  drawnAt_ = millis();
  drawAgainMs_ = audioui::positionEveryMs(np);
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
