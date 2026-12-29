#include "AudioHomeActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <string>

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
#include "audio/AudioSettings.h"
#include "audio/ListenRules.h"
#include "components/InputFeedback.h"
#include "components/ThemedRowList.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"
#include "voice/Transcriber.h"
#include "voice/VoiceNotes.h"

namespace fui = freeink::ui;

namespace {
// Design px. From the icon strip down: the picture with the icons beside it, where it is, the buttons. From the bottom
// up: the volume and the list.
constexpr int SIDE = 16;
constexpr int COVER_RADIUS = 8;     // as in the library
constexpr int TILE_ICON = 24;
constexpr int TILE_CELL = 48;
constexpr int TILE_ROWS[] = {94, 165};  // the middles of their rows
constexpr int PROGRESS_LINE = 18;   // under the picture, its middle
constexpr int PROGRESS_TAP = -3;    // from the foot of the picture, which has the first right to a tap
constexpr int PROGRESS_HEIGHT = 40;
constexpr int PROGRESS_PAD = 62;    // from the side: the time stands there
constexpr int CONTROLS_TOP = 24;    // under the picture
constexpr int STOP_SQUARE = 16;
constexpr int ROWS_SHOWN = 3;
constexpr int PAGE_LINE = 40;       // under the rows
constexpr int LABEL_GAP = 8;

// How often the running length is drawn: each is a refresh, so a long recording counts in larger steps.
constexpr uint32_t COUNT_EACH_SECOND_S = 60;
constexpr uint32_t LENGTH_EVERY_S = 5;

audio::Source sourceOf(const audio::recent::Kind kind) {
  switch (kind) {
    case audio::recent::Kind::Audiobook:
      return audio::Source::Book;
    case audio::recent::Kind::Podcast:
      return audio::Source::Podcast;
    default:
      return audio::Source::Music;
  }
}
}  // namespace

void AudioHomeActivity::onEnter() {
  APP_STATE.viewing(CrossPointState::Content::Audio);
  audioservice::screenOpen(true);
  // The base asks for a frame, which must find the rows.
  RenderLock lock(*this);
  UiListActivity::onEnter();
  version_ = audio::Player::get().version();
  readRows();
}

void AudioHomeActivity::onExit() {
  if (voice::recorder::state() == voice::recorder::State::Recording) {
    voice::recorder::stopAndWait();
    if (voice::transcriber::ready()) voice::transcriber::add(voice::recorder::path());
  } else {
    voice::recorder::stop();
  }
  audioservice::screenOpen(false);
  covers_.clear();
  Activity::onExit();
}

void AudioHomeActivity::readRows() {
  const std::string before = rowCount_ > 0 ? rows_[0].title : "";
  live_ = audio::Player::get().active();
  rowCount_ = audio::recent::list(rows_, audio::recent::kMaxItems);
  if (live_ && (rowCount_ == 0 || !rows_[0].current)) {
    std::move_backward(rows_, rows_ + rowCount_, rows_ + rowCount_ + 1);
    rows_[0] = audio::recent::Item{};
    ++rowCount_;
  }
  // Back to the top for another album, book or episode, not for the next song.
  if (rowCount_ == 0 || before != rows_[0].title) nav.reset();
}

// A message box: these texts are longer than the status line.
void AudioHomeActivity::say(const char* text) {
  const char* ok[] = {tr(STR_OK_BUTTON)};
  popup_.showMessage("", text, ok, 1, -1, [this](int) { requestUpdate(); });
  requestUpdate();
}

bool AudioHomeActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action || step.index < 0 || step.index > PLAYER) {
    return UiListActivity::repeat(step, child);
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
    {
      RenderLock lock(*this);
      readRows();
    }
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

// The line shows the chapter of a book, else the whole file.
void AudioHomeActivity::seekTo(const int x) {
  Rect track;
  uint32_t length;
  {
    RenderLock lock(*this);
    track = hits_.track;
    length = np_.durationMs;
  }
  if (length == 0 || track.width <= 0) return;
  const int64_t in = std::clamp(x - track.x, 0, track.width);
  audio::Player::get().seekInItem(static_cast<uint32_t>(std::min<int64_t>(in * length / track.width, length - 1)));
}

bool AudioHomeActivity::handleTap() {
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  Hits hits;
  bool live;
  {
    RenderLock lock(*this);
    hits = hits_;
    live = live_;
  }
  using audioui::contains;
  navstrip::Place place;
  if (hits.header.placeAt(x, y, place)) {
    haptic_feedback::touchAction();
    if (place != navstrip::Place::Audio) activityManager.goToPlace(place);
    return true;
  }
  if (contains(stripActionCell(renderer), x, y)) {
    haptic_feedback::touchAction();
    toggleRecording();
    return true;
  }
  const Layout at = layout();
  for (int i = 0; i < TILES; ++i) {
    if (!contains(at.tile[i], x, y)) continue;
    haptic_feedback::touchAction();
    open(i);
    return true;
  }
  if (live && contains(at.cover, x, y)) {
    haptic_feedback::touchAction();
    open(PLAYER);
    return true;
  }
  if (live && hits.track.width > 0 && contains(at.progress, x, y)) {
    haptic_feedback::touchAction();
    seekTo(x);
    requestUpdate();
    return true;
  }
  if (hits.controls.tap(x, y)) {
    requestUpdate();
    return true;
  }
  return false;
}

// The first row stays the marked one: it is what plays. A tap is no step to repeat, or the reader would start to play
// when it comes back to this screen.
void AudioHomeActivity::onRowAction(const fui::ActionEvent& event) { activateIndex(event.value); }

void AudioHomeActivity::activateIndex(const int index) {
  audio::recent::Item item;
  int volume;
  {
    RenderLock lock(*this);
    volume = np_.volume;
    if (index < 0 || index >= rowCount_) return;
    if (index > 0 || !live_) item = rows_[index];
  }
  app.clearTapFlash();
  auto& player = audio::Player::get();
  if (item.kind == audio::recent::Kind::None) {
    if (player.active()) open(PLAYER);
    return;
  }
  // At the volume that the slider shows, as with play.
  voice::recorder::stop();
  if (audio::recent::resume(item)) {
    player.setVolume(volume);
  } else {
    say(tr(STR_AUDIO_CANNOT_PLAY));
  }
  requestUpdate();
}

bool AudioHomeActivity::handleHomeGesture() {
  activityManager.goBackFromAudio();
  return true;
}

bool AudioHomeActivity::handleButtons() {
  using B = MappedInputManager::Button;
  if (mappedInput.wasReleased(B::Back)) {
    activityManager.goBackFromAudio();
    return true;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    AudioControls::togglePlay();
    requestUpdate();
    return true;
  }
  return false;
}

void AudioHomeActivity::loop() {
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
  if (covers_.step()) requestUpdate();

  auto& player = audio::Player::get();
  if (player.version() != version_ && !keys_.changing()) {
    version_ = player.version();
    {
      RenderLock lock(*this);
      readRows();
    }
    requestUpdate();
  } else if (player.playing() && !popup_.isActive() && millis() - drawnAt_ >= drawAgainMs_) {
    requestUpdate();
  }
  UiListActivity::loop();
}

AudioHomeActivity::Layout AudioHomeActivity::layout() const {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const int width = renderer.getScreenWidth();
  const int top = stripHeaderHeight(renderer);
  Layout at;
  at.cover = Rect(d(SIDE), top, d(audioart::HOME), d(audioart::HOME));
  // Two columns, under the last two icons of the strip.
  const Rect left = stripActionCell(renderer);
  for (int i = 0; i < TILES; ++i) {
    const int x = i % 2 ? left.x + left.width : left.x;
    at.tile[i] = Rect(x, top + d(TILE_ROWS[i / 2]) - d(TILE_CELL) / 2, i % 2 ? width - x : left.width, d(TILE_CELL));
  }
  const int bottom = at.cover.y + at.cover.height;
  at.progress = Rect(0, bottom + d(PROGRESS_TAP), width, d(PROGRESS_HEIGHT));
  at.progressY = bottom + d(PROGRESS_LINE);
  at.controls = bottom + d(CONTROLS_TOP);
  at.volume = renderer.getScreenHeight() - AudioControls::volumeHeight(renderer);
  // The page line starts on the line under the last row.
  const int rows = ROWS_SHOWN * GUI.compactRowHeight(renderer) + d(PAGE_LINE) - d(1);
  at.list = Rect(0, at.volume - rows, width, rows);
  return at;
}

void AudioHomeActivity::drawCover(const Rect& box) {
  const bool any = rowCount_ > 0;
  const audio::Source source = live_ ? np_.source : any ? sourceOf(rows_[0].kind) : audio::Source::Music;
  char path[128];
  auto cover = Theme::ListRowSpec::Cover::Missing;
  if (any) {
    cover = audioart::find(renderer, live_ ? np_.cover : rows_[0].cover, audioart::HOME, covers_, path, sizeof(path));
  }
  audioui::drawCover(renderer, box, cover, path, audioui::placeholderFor(source));
  renderer.maskRoundedRectOutsideCorners(box.x, box.y, box.width, box.height,
                                         designToLogical(renderer, COVER_RADIUS));
  if (live_) inputfeedback::target(renderer, box);
}

// Where it is and how long it takes, at the ends of a line that is solid up to here; nothing while the player is empty.
// While the microphone is on, how long the recording is.
void AudioHomeActivity::drawProgress(const Layout& at) {
  using voice::recorder::State;
  constexpr int font = UI_SMALL_FONT_ID;
  constexpr auto bold = EpdFontFamily::BOLD;
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const int width = renderer.getScreenWidth();
  const int textY = at.progressY - renderer.getLineHeight(font) / 2;
  const auto leftText = [&](const char* text) {
    renderer.drawText(font, d(SIDE), textY, text, true, bold);
    return renderer.getTextWidth(font, text, bold);
  };
  const auto rightText = [&](const char* text) {
    const int w = renderer.getTextWidth(font, text, bold);
    renderer.drawText(font, width - d(SIDE) - w, textY, text, true, bold);
    return w;
  };
  hits_.track = Rect();
  char clock[16];
  if (recording_ != State::Idle) {
    leftText(recording_ == State::Starting    ? tr(STR_NOTES_STARTING)
             : recording_ == State::Recording ? tr(STR_NOTES_RECORDING)
                                              : tr(STR_NOTES_SAVING));
    if (recording_ == State::Recording) {
      audioui::clockLabel(shownSeconds_ * 1000, clock, sizeof(clock));
      rightText(clock);
    }
    return;
  }
  if (!live_) return;
  const uint32_t length = np_.durationMs;
  const uint32_t position = std::min(np_.positionMs, length);
  int left = d(PROGRESS_PAD);
  int right = width - left;
  const int dot = d(DOT_SMALL);
  if (length == 0) {
    themeDots(renderer, Rect(left, at.progressY - dot / 2, right - left, dot));
    return;
  }
  // A time over ten hours needs more room.
  audioui::clockLabel(position, clock, sizeof(clock));
  left = std::max(left, d(SIDE) + leftText(clock) + d(LABEL_GAP));
  audioui::clockLabel(length, clock, sizeof(clock));
  right = std::min(right, width - d(SIDE) - rightText(clock) - d(LABEL_GAP));

  const int here = left + static_cast<int>(static_cast<int64_t>(right - left) * position / length);
  const int knob = d(DOT_LARGE);
  themeDots(renderer, Rect(here, at.progressY - dot / 2, std::max(dot, right - here), dot));
  renderer.fillRect(left, at.progressY - dot / 2, here - left, dot, true);
  renderer.fillRoundedRect(here - knob / 2, at.progressY - knob / 2, knob, knob, knob / 2, Color::Black);
  hits_.track = Rect(left, at.progressY - dot / 2, right - left, dot);
  inputfeedback::target(renderer, at.progress);
}

// Everything but the rows.
void AudioHomeActivity::drawChrome() {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const auto& metrics = UITheme::getMetrics();
  const int width = renderer.getScreenWidth();
  audio::Player::get().snapshot(np_);
  if (!live_ || np_.state == audio::PlayState::Stopped) {
    const auto volume = np_.volume;
    np_ = audio::NowPlaying{};
    np_.volume = volume;
  }

  GUI.drawLibraryHeader(renderer, Rect{0, metrics.topPadding, width, GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/false, navstrip::Place::Audio, hits_.header, /*battery=*/true);
  if (recording_ == voice::recorder::State::Idle) {
    stripAction(renderer, icon_k_mic);
  } else {
    // The square that stops it.
    const Rect cell = stripActionCell(renderer);
    const int square = d(STOP_SQUARE);
    renderer.fillRoundedRect(cell.x + (cell.width - square) / 2, cell.y + (cell.height - square) / 2, square, square,
                             d(2), Color::Black);
    inputfeedback::target(renderer, cell);
  }

  const Layout at = layout();
  drawCover(at.cover);
  const MaskArt* const icons[TILES] = {&icon_k_music, &icon_k_book_headphones, &icon_k_podcast, &icon_k_voicemail};
  const int icon = d(TILE_ICON);
  for (int i = 0; i < TILES; ++i) {
    const Rect& cell = at.tile[i];
    drawMaskArt(renderer, *icons[i], UI_ICON_SRC, cell.x + (cell.width - icon) / 2, cell.y + (cell.height - icon) / 2,
                icon);
    inputfeedback::circle(renderer, Rect(cell.x + (cell.width - icon) / 2, cell.y + (cell.height - icon) / 2, icon, icon));
    inputfeedback::target(renderer, cell);
  }
  drawProgress(at);
  const int line = d(1);
  // With nothing above them, the buttons are in the middle between the picture and the list.
  const bool alone = !live_ && recording_ == voice::recorder::State::Idle;
  const int coverEnd = at.cover.y + at.cover.height;
  const int controls =
      alone ? coverEnd + (at.list.y - line - coverEnd - AudioControls::transportHeight(renderer)) / 2 : at.controls;
  hits_.controls.draw(renderer, np_, controls, at.volume, rowCount_ > 0);

  themeDottedHLine(renderer, 0, at.list.y - line, width, line);
  if (rowCount_ == 0) {
    const int height = renderer.getLineHeight(UI_10_FONT_ID);
    audioui::drawCentred(renderer, UI_10_FONT_ID, tr(STR_AUDIO_NOTHING_PLAYING),
                         at.list.y + (at.list.height - height) / 2, height, 1, /*bold=*/false, Shade::INK);
  }
}

void AudioHomeActivity::drawFooter() {
  const int line = designToLogical(renderer, 1);
  themeDottedHLine(renderer, 0, layout().volume - line, renderer.getScreenWidth(), line);
}

// The track of an album, else how much is left.
void AudioHomeActivity::rowValue(const int index, char* out, const size_t cap) const {
  out[0] = '\0';
  const audio::recent::Item& item = rows_[index];
  const bool live = live_ && index == 0;
  const audio::Source source = live ? np_.source : sourceOf(item.kind);
  if (source == audio::Source::Music) {
    const int track = live ? np_.index + 1 : item.trackNo;
    const int count = live ? np_.count : item.trackCount;
    if (count > 0) snprintf(out, cap, tr(STR_AUDIO_TRACK_OF_FORMAT), track, count);
    return;
  }
  uint32_t position = item.positionMs;
  uint32_t length = item.durationMs;
  uint16_t speed = 100;
  if (source == audio::Source::Book) {
    speed = audio::speeds().bookX100;
    if (live) {
      position = np_.bookPositionMs;
      length = np_.bookDurationMs;
    }
  } else if (live) {
    position = np_.positionMs;
    length = np_.durationMs;
  }
  if (length > 0) audioui::timeLeft(audio::rules::listeningLeftMs(position, length, speed), out, cap);
}

void AudioHomeActivity::buildScreen(UiScreen& screen) {
  if (rowCount_ == 0) return;  // drawChrome() says so
  const Rect list = layout().list;
  screen.setContentMarginFromScreen(
      fui::Insets{static_cast<int16_t>(list.y), 0,
                  static_cast<int16_t>(renderer.getScreenHeight() - list.y - list.height), 0});
  fui::ListProps props;
  props.count = static_cast<uint16_t>(rowCount_);
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;
  prepareThemedRows(props);
  props.rowHeight = static_cast<int16_t>(GUI.compactRowHeight(renderer));
  pager.setLineHeight(designToLogical(renderer, PAGE_LINE));
  pager.setNumbers(false);
  syncToPages(screen, props, ListPages::even(rowCount_, ROWS_SHOWN));
  for (int i = 0; i < rowCount_; ++i) {
    fui::ListItem& item = items_[i];
    item = fui::ListItem{};
    rowValue(i, values_[i], sizeof(values_[i]));
    item.label = rows_[i].title;
    item.subtitle = rows_[i].by;
    if (live_ && i == 0) {
      const char* const trouble = audioui::troubleOf(np_);
      item.label = np_.title;
      item.subtitle = trouble ? trouble : np_.artist;
    }
    item.value = values_[i];
    item.actionValue = static_cast<int16_t>(i);
  }
  props.items = items_;
  props.itemsWindowFirst = 0;
  props.itemsWindowCount = static_cast<uint16_t>(rowCount_);
  ThemedRowOptions options;
  options.subtitleLines = 1;
  options.compact = true;
  options.currentDot = true;
  options.inkValue = true;
  drawThemedRows(screen, props, options);
}

void AudioHomeActivity::render(RenderLock&& lock) {
  if (popup_.processRender(renderer, mappedInput)) return;
  UiListActivity::render(std::move(lock));
  drawnAt_ = millis();
  drawAgainMs_ = audioui::positionEveryMs(np_);
}
