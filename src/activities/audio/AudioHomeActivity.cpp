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
#include "components/DragLine.h"
#include "components/InputFeedback.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"
#include "voice/Transcriber.h"
#include "voice/VoiceNotes.h"

namespace {
// Design px, from the top of the screen.
constexpr int SIDE = 16;
constexpr int COVER_RADIUS = 8;  // as in the library
constexpr int ICON = 24;
constexpr int CELL = 48;
constexpr int LOW_ROW = 256;   // the middle of minus and record; plus is in the row of the battery
constexpr int VOLUME_TOP = 108;
constexpr int VOLUME_BOTTOM = 230;
constexpr int STUB = 27;       // the handle, as on the clock screen
constexpr int STUB_WIDTH = 4;
constexpr int STOP_SQUARE = 16;
constexpr int TITLE_Y = 285;   // the middle of the line, as with the others
constexpr int UNDER_Y = 307;
constexpr int PROGRESS_Y = 334;
constexpr int PROGRESS_TOP = 306;  // of its tap area
constexpr int TIMES_Y = 363;
constexpr int TIMES_TOP = 346;     // of the tap areas of the buttons between the times
constexpr int VIEW_TOP = 392;
constexpr int FOOT_TOP = 551;
constexpr int FOOT_Y = 580;
constexpr int PLAY_ICON = 36;
constexpr int PLAY_ICON_SMALL = 32;  // between the other two
constexpr int SKIP_STEP = 60;        // from the middle
constexpr int BESIDE_ICON = 30;
constexpr int BESIDE_ICON_X = 32;    // its middle, from the side
constexpr int BESIDE_TEXT = 90;      // from the side of the cover
constexpr int BESIDE_OTHER = 54;     // from the other side
constexpr int BESIDE_LINE = 11;      // from the middle of the row to that of a line of text
constexpr int ROW = 40;              // of the recent ones, and of the page line
constexpr int VALUE_GAP = 12;

constexpr int TITLE_FONT = UI_TRACK_FONT_ID;
constexpr int ROW_FONT = UI_HEADING_FONT_ID;
constexpr int TEXT_FONT = UI_10_FONT_ID;
constexpr int TIME_FONT = UI_VALUE_FONT_ID;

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
  // A recording stops the player, and it still has what it played.
  live_ = live_ || (rowCount_ > 0 && rows_[0].current);
  audiomodel::readBeside(-1, beside_[BACK]);
  audiomodel::readBeside(1, beside_[ON]);
  // Back to the top for another album, book or episode, not for the next song.
  if (rowCount_ == 0 || before != rows_[0].title) nav.reset();
}

// A message box: these texts are longer than the status line.
void AudioHomeActivity::say(const char* text) {
  const char* ok[] = {tr(STR_OK_BUTTON)};
  popup_.showMessage("", text, ok, 1, -1, [this](int) { requestUpdate(); });
  requestUpdate();
}

void AudioHomeActivity::saveState(const JsonObject state) const {
  UiListActivity::saveState(state);
  state["recent"] = recent_;
}

bool AudioHomeActivity::restoreState(const JsonObjectConst state) {
  {
    RenderLock lock(*this);
    recent_ = state["recent"] | false;
  }
  return UiListActivity::restoreState(state);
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

void AudioHomeActivity::play() {
  AudioControls::togglePlay();
  requestUpdate();
}

void AudioHomeActivity::playBeside(const int which) {
  voice::recorder::stop();
  if (!audiomodel::playBeside(which == BACK ? -1 : 1)) say(tr(STR_AUDIO_CANNOT_PLAY));
  requestUpdate();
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
  const auto on = [&](const Rect& rect) {
    if (!audioui::contains(rect, x, y)) return false;
    haptic_feedback::touchAction();
    return true;
  };
  auto& player = audio::Player::get();
  navstrip::Place place;
  if (hits.header.placeAt(x, y, place)) {
    haptic_feedback::touchAction();
    if (place != navstrip::Place::Audio) activityManager.goToPlace(place);
    return true;
  }
  for (int i = 0; i < VIEWS + TILES; ++i) {
    if (!on(hits.foot[i])) continue;
    if (i >= VIEWS) {
      open(i - VIEWS);
      return true;
    }
    RenderLock lock(*this);
    recent_ = i == 1;
    requestUpdate();
    return true;
  }
  if (on(hits.record)) {
    toggleRecording();
    return true;
  }
  if (on(hits.minus)) {
    player.volumeStep(-AudioControls::VOLUME_STEP);
  } else if (on(hits.plus)) {
    player.volumeStep(AudioControls::VOLUME_STEP);
  } else if (on(hits.play)) {
    play();
  } else if (on(hits.cover)) {
    open(PLAYER);
  } else if (on(hits.progress)) {
    seekTo(x);
  } else if (on(hits.skip[BACK])) {
    // Within a song or a chapter, first to its start.
    if (player.source() == audio::Source::Podcast) {
      playBeside(BACK);
    } else {
      if (!player.active()) {
        voice::recorder::stop();
        player.resume();
      }
      player.skip(-1);
    }
  } else if (on(hits.skip[ON])) {
    playBeside(ON);
  } else if (on(hits.beside[BACK])) {
    playBeside(BACK);
  } else if (on(hits.beside[ON])) {
    playBeside(ON);
  } else {
    for (int i = 0; i < ROWS_SHOWN; ++i) {
      if (!on(hits.row[i])) continue;
      activateIndex(hits.firstRow + i);
      return true;
    }
    return false;
  }
  requestUpdate();
  return true;
}

// A tap is no step to repeat, or the reader would start to play when it comes back to this screen.
void AudioHomeActivity::activateIndex(const int index) {
  audio::recent::Item item;
  int volume;
  {
    RenderLock lock(*this);
    volume = np_.volume;
    if (index < 0 || index + 1 >= rowCount_) return;
    item = rows_[index + 1];
  }
  // At the volume that the slider shows, as with play.
  voice::recorder::stop();
  if (audio::recent::resume(item)) {
    audio::Player::get().setVolume(volume);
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
    play();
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
    track = hits_.volume;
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
  if (np_.state == audio::PlayState::Stopped) return;  // no player to open
  hits_.cover = box;
  inputfeedback::target(renderer, box);
}

void AudioHomeActivity::drawIcon(const MaskArt& art, const Rect& cell, const int middleX, const int size,
                                 const bool active) const {
  const int side = designToLogical(renderer, size);
  const Rect icon(middleX - side / 2, cell.y + (cell.height - side) / 2, side, side);
  if (active) {
    drawMaskArt(renderer, art, UI_ICON_SRC, icon.x, icon.y, side);
    inputfeedback::target(renderer, cell);
  } else {
    drawMaskIcon(renderer, art.ink, UI_ICON_SRC, UI_ICON_SRC, true, icon.x, icon.y, side, side, true, Shade::TERTIARY);
  }
}

// Under the audio icon of the strip, with the most at the top and a handle like that of the clock screen; record is
// under the battery.
void AudioHomeActivity::drawVolume() {
  constexpr auto bold = EpdFontFamily::BOLD;
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const Rect column = stripActionCell(renderer);
  const int middle = column.x + column.width / 2;
  const auto sign = [&](const MaskArt& art, const Rect& cell) {
    const int size = d(ICON);
    drawMaskArt(renderer, art, CC_ICON_SRC, middle - size / 2, cell.y + (cell.height - size) / 2, size);
    inputfeedback::target(renderer, cell);
  };
  hits_.plus = Rect(column.x, column.y, column.width, d(CELL));
  hits_.minus = Rect(column.x, d(LOW_ROW - CELL / 2), column.width, d(CELL));
  hits_.volume = Rect(column.x, d(VOLUME_TOP), column.width, d(VOLUME_BOTTOM - VOLUME_TOP));
  sign(icon_cc_plus, hits_.plus);
  sign(icon_cc_minus, hits_.minus);

  const Rect line = themeSliderLine(renderer, hits_.volume);
  const int permille = VolumeDrag::permille(hits_.volume, np_.volume);
  const int x = line.x + line.width / 2;
  const int y = line.y + line.width / 2 + (line.height - line.width) * permille / 1000;
  const int knob = d(DOT_LARGE);
  const int stub = d(STUB_WIDTH);
  themeDots(renderer, line);
  renderer.fillRoundedRect(x - knob / 2, y - knob / 2, knob, knob, knob / 2, Color::Black);
  renderer.fillRoundedRect(x, y - stub / 2, d(STUB), stub, stub / 2, Color::Black);
  char text[8];
  snprintf(text, sizeof(text), "%d%%", np_.volume);
  renderer.drawText(ROW_FONT, x + d(STUB + 6), y - renderer.getLineHeight(ROW_FONT) / 2, text, true, bold);
  dragline::knobDrawn(renderer, hits_.volume, permille);

  const int right = column.x + column.width;
  hits_.record = Rect(right, hits_.minus.y, renderer.getScreenWidth() - right, hits_.minus.height);
  const int recordX = right + hits_.record.width / 2;
  if (recording_ == voice::recorder::State::Idle) {
    const int icon = d(ICON);
    inputfeedback::circle(renderer, Rect(recordX - icon / 2, d(LOW_ROW) - icon / 2, icon, icon));
    drawIcon(icon_k_mic, hits_.record, recordX, ICON);
  } else {
    // The square that stops it.
    const int square = d(STOP_SQUARE);
    renderer.fillRoundedRect(recordX - square / 2, d(LOW_ROW) - square / 2, square, square, d(2), Color::Black);
    inputfeedback::target(renderer, hits_.record);
  }
}

AudioHomeActivity::Names AudioHomeActivity::names() const {
  Names names;
  if (!live_) {
    names.title = rows_[0].title;
    names.by = rows_[0].by;
    return names;
  }
  names.title = np_.title;
  names.by = np_.artist;
  const char* const trouble = np_.state == audio::PlayState::Stopped ? nullptr : audioui::troubleOf(np_);
  if (trouble) {
    names.under = trouble;
  } else if (np_.source != audio::Source::Book) {
    names.under = np_.album;
  } else if (np_.chapter[0]) {
    names.under = np_.chapter;
  } else if (np_.count > 1) {
    char text[32];
    snprintf(text, sizeof(text), tr(STR_AUDIO_OF_FORMAT), np_.index + 1, np_.count);
    names.under = text;
  }
  return names;
}

// Where there is no room for `by` after the title, it is before `under`. Without that line (`underY` 0) it is left out.
void AudioHomeActivity::drawNames(const Names& names, const Rect& area, const int titleFont, const int titleY,
                                  const int underY, const bool right) const {
  constexpr auto bold = EpdFontFamily::BOLD;
  constexpr auto regular = EpdFontFamily::REGULAR;
  constexpr auto italic = EpdFontFamily::ITALIC;
  static constexpr char DASH[] = " - ";
  struct Part {
    std::string text;
    EpdFontFamily::Style style;
  };
  const auto draw = [&](const int font, const int y, Part* parts, const int count) {
    int width = 0;
    for (int i = 0; i < count; ++i) {
      std::string& text = parts[i].text;
      text = width < area.width ? renderer.truncatedText(font, text.c_str(), area.width - width, parts[i].style) : "";
      width += renderer.getTextAdvanceX(font, text.c_str(), parts[i].style);
    }
    int x = right ? area.x + std::max(0, area.width - width) : area.x;
    for (int i = 0; i < count; ++i) {
      renderer.drawText(font, x, y - renderer.getLineHeight(font) / 2, parts[i].text.c_str(), true, parts[i].style);
      x += renderer.getTextAdvanceX(font, parts[i].text.c_str(), parts[i].style);
    }
  };
  const bool by = !names.by.empty();
  const int whole = renderer.getTextAdvanceX(titleFont, names.title.c_str(), bold) +
                    renderer.getTextAdvanceX(titleFont, DASH, regular) +
                    renderer.getTextAdvanceX(titleFont, names.by.c_str(), italic);
  const bool beside = by && whole <= area.width;
  Part title[] = {{names.title, bold}, {DASH, regular}, {names.by, italic}};
  draw(titleFont, titleY, title, beside ? 3 : 1);
  if (underY == 0) return;
  if (by && !beside) {
    Part under[] = {{names.by, italic}, {DASH, regular}, {names.under, regular}};
    draw(TEXT_FONT, underY, under, names.under.empty() ? 1 : 3);
  } else if (!names.under.empty()) {
    Part under{names.under, regular};
    draw(TEXT_FONT, underY, &under, 1);
  }
}

// A line across, solid up to here while it plays and dotted while it does not, and under its ends where that is and how
// long it takes. While the microphone is on, how long the recording is.
void AudioHomeActivity::drawProgress() {
  using voice::recorder::State;
  constexpr auto bold = EpdFontFamily::BOLD;
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const int width = renderer.getScreenWidth();
  const auto text = [&](const char* label, const int middle, const bool right) {
    const int x = right ? width - d(SIDE) - renderer.getTextWidth(TIME_FONT, label, bold) : d(SIDE);
    renderer.drawText(TIME_FONT, x, middle - renderer.getLineHeight(TIME_FONT) / 2, label, true, bold);
  };
  char clock[16];
  if (recording_ != State::Idle) {
    text(recording_ == State::Starting    ? tr(STR_NOTES_STARTING)
         : recording_ == State::Recording ? tr(STR_NOTES_RECORDING)
                                          : tr(STR_NOTES_SAVING),
         d(PROGRESS_Y), false);
    if (recording_ == State::Recording) {
      audioui::clockLabel(shownSeconds_ * 1000, clock, sizeof(clock));
      text(clock, d(PROGRESS_Y), true);
    }
    return;
  }
  if (rowCount_ == 0) return;
  const uint32_t length = live_ ? np_.durationMs : rows_[0].durationMs;
  const uint32_t position = std::min(live_ ? np_.positionMs : rows_[0].positionMs, length);
  if (length == 0) return;
  const int left = d(SIDE);
  const int across = width - 2 * left;
  const int dot = d(DOT_SMALL);
  const int knob = d(DOT_LARGE);
  const int y = d(PROGRESS_Y);
  // The whole dot stays between the ends of the line.
  const Rect track(left + knob / 2, y - dot / 2, across - knob, dot);
  const int here = track.x + static_cast<int>(static_cast<int64_t>(track.width) * position / length);
  if (live_ && np_.state == audio::PlayState::Playing) {
    renderer.fillRect(left, y - dot / 2, here - left, dot, true);
    themeDots(renderer, Rect(here, y - dot / 2, std::max(dot, left + across - here), dot));
  } else {
    themeDots(renderer, Rect(left, y - dot / 2, across, dot));
  }
  renderer.fillRoundedRect(here - knob / 2, y - knob / 2, knob, knob, knob / 2, Color::Black);
  audioui::clockLabel(position, clock, sizeof(clock));
  text(clock, d(TIMES_Y), false);
  audioui::clockLabel(length, clock, sizeof(clock));
  text(clock, d(TIMES_Y), true);
  if (np_.state == audio::PlayState::Stopped) return;
  hits_.track = track;
  hits_.progress = Rect(0, d(PROGRESS_TOP), width, d(TIMES_TOP - PROGRESS_TOP));
  inputfeedback::target(renderer, hits_.progress);
}

// Between the times: play, and beside the recent ones, which have no rows for them, the ways back and on.
void AudioHomeActivity::drawTransport() {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const int middle = renderer.getScreenWidth() / 2;
  const int step = d(SKIP_STEP);
  const auto button = [&](const MaskArt& art, const int x, const int size, const bool active, Rect& hit) {
    const Rect touch(x - step / 2, d(TIMES_TOP), step, d(VIEW_TOP - TIMES_TOP));
    const int side = d(size);
    if (active) {
      drawMaskArt(renderer, art, UI_ICON_SRC, x - side / 2, d(TIMES_Y) - side / 2, side);
      hit = touch;
      inputfeedback::target(renderer, touch);
    } else {
      drawMaskIcon(renderer, art.ink, UI_ICON_SRC, UI_ICON_SRC, true, x - side / 2, d(TIMES_Y) - side / 2, side, side,
                   true, Shade::TERTIARY);
    }
  };
  const bool playing = live_ && np_.state == audio::PlayState::Playing;
  button(playing ? icon_k_pause : icon_k_play, middle, recent_ ? PLAY_ICON_SMALL : PLAY_ICON, rowCount_ > 0, hits_.play);
  if (!recent_ || rowCount_ == 0) return;
  const bool podcast = np_.source == audio::Source::Podcast;
  button(icon_k_skip_back, middle - step, ICON, live_ && (!podcast || !beside_[BACK].key.empty()), hits_.skip[BACK]);
  button(icon_k_skip_forward, middle + step, ICON, live_ && !beside_[ON].key.empty(), hits_.skip[ON]);
}

// What comes next, and below it what was before, the other way round.
void AudioHomeActivity::drawBeside() {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const int width = renderer.getScreenWidth();
  const int line = d(1);
  const int top = d(VIEW_TOP);
  const int bottom = d(FOOT_TOP);
  const int side = d(audioart::BESIDE);
  if (beside_[BACK].key.empty() && beside_[ON].key.empty()) return;
  for (const int which : {ON, BACK}) {
    const audiomodel::Beside& other = beside_[which];
    const bool back = which == BACK;
    const int half = top + (bottom - top) / 2;
    const Rect row = back ? Rect(0, half, width, bottom - half) : Rect(0, top, width, half - top);
    themeDottedHLine(renderer, 0, row.y, width, line);
    if (other.key.empty()) continue;
    const int middle = row.y + (row.height + line) / 2;
    const Rect box(back ? width - d(SIDE) - side : d(SIDE), middle - side / 2, side, side);
    char path[128];
    const auto cover = audioart::find(renderer, other.cover, audioart::BESIDE, covers_, path, sizeof(path));
    audioui::drawCover(renderer, box, cover, path, audioui::placeholderFor(np_.source));
    renderer.maskRoundedRectOutsideCorners(box.x, box.y, box.width, box.height, d(COVER_RADIUS / 2));
    const Rect text(d(back ? BESIDE_OTHER : BESIDE_TEXT), row.y, width - d(BESIDE_OTHER + BESIDE_TEXT), row.height);
    drawNames(Names{other.title, other.by, other.under}, text, ROW_FONT, middle - d(BESIDE_LINE),
              middle + d(BESIDE_LINE), back);
    hits_.beside[which] = row;
    drawIcon(back ? icon_k_skip_back : icon_k_skip_forward, row, back ? d(BESIDE_ICON_X) : width - d(BESIDE_ICON_X),
             BESIDE_ICON);
  }
}

// What else was heard lately, each with how much is left of it.
void AudioHomeActivity::drawRecent() {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const int width = renderer.getScreenWidth();
  const int count = listCount();
  if (count == 0) return;
  const int top = d(FOOT_TOP) - (ROWS_SHOWN + 1) * d(ROW);
  pager.setLineHeight(d(ROW));
  pager.setNumbers(false);
  pager.setPages(ListPages::even(count, ROWS_SHOWN));
  const ListPages& pages = pager.pages();
  const int page = pages.of(std::clamp<int>(nav.top, 0, count - 1));
  hits_.firstRow = pages.start(page);
  for (int i = hits_.firstRow; i < pages.end(page); ++i) {
    const audio::recent::Item& item = rows_[i + 1];
    const int at = i - hits_.firstRow;
    const Rect row(0, top + at * d(ROW), width, d(ROW));
    if (at > 0) themeDottedHLine(renderer, 0, row.y, width, d(1));
    const int middle = row.y + (row.height + d(1)) / 2;
    int room = width - 2 * d(SIDE);
    if (item.kind != audio::recent::Kind::Album && item.durationMs > 0) {
      const uint16_t speed = item.kind == audio::recent::Kind::Audiobook ? audio::speeds().bookX100 : 100;
      char left[48];
      audioui::length(audio::rules::listeningLeftMs(item.positionMs, item.durationMs, speed), left, sizeof(left));
      const int wide = renderer.getTextWidth(TEXT_FONT, left);
      renderer.drawText(TEXT_FONT, width - d(SIDE) - wide, middle - renderer.getLineHeight(TEXT_FONT) / 2, left);
      room -= wide + d(VALUE_GAP);
    }
    drawNames(Names{item.title, item.by, {}}, Rect(d(SIDE), row.y, room, row.height), ROW_FONT, middle, 0);
    hits_.row[at] = row;
    inputfeedback::target(renderer, row);
  }
  if (pages.count() > 1) pager.draw(renderer, Rect(0, top, width, d(FOOT_TOP) - top), page);
}

// The two views and what is on the card, in the columns of the strip, with a ring around the open one as there.
void AudioHomeActivity::drawFoot() {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const MaskArt* const icons[VIEWS + TILES] = {&icon_k_disc,    &icon_k_clock,   &icon_k_music, &icon_k_book_headphones,
                                               &icon_k_podcast, &icon_k_voicemail};
  const int width = renderer.getScreenWidth();
  const int top = d(FOOT_TOP);
  const int size = d(ICON);
  themeDottedHLine(renderer, 0, top, width, d(1));
  for (int i = 0; i < VIEWS + TILES; ++i) {
    const int x = stripColumnX(renderer, i);
    const Rect cell(x, top + d(1), stripColumnX(renderer, i + 1) - x, renderer.getScreenHeight() - top - d(1));
    const int middle = stripIconX(renderer, i);
    const Rect icon(middle - size / 2, d(FOOT_Y) - size / 2, size, size);
    drawMaskArt(renderer, *icons[i], UI_ICON_SRC, icon.x, icon.y, size);
    if (i == (recent_ ? 1 : 0)) themeRing(renderer, icon);
    inputfeedback::circle(renderer, icon);
    inputfeedback::target(renderer, cell);
    hits_.foot[i] = cell;
  }
}

void AudioHomeActivity::drawChrome() {
  const auto d = [this](const int px) { return designToLogical(renderer, px); };
  const auto& metrics = UITheme::getMetrics();
  const int width = renderer.getScreenWidth();
  audio::Player::get().snapshot(np_);
  if (!live_) {
    const auto volume = np_.volume;
    np_ = audio::NowPlaying{};
    np_.volume = volume;
  }
  hits_ = Hits();
  GUI.drawLibraryHeader(renderer, Rect{0, metrics.topPadding, width, GUI.libraryHeaderHeight(renderer)},
                        /*divider=*/false, navstrip::Place::Audio, hits_.header, /*battery=*/true);
  drawCover(Rect(d(SIDE), stripHeaderHeight(renderer), d(audioart::HOME), d(audioart::HOME)));
  drawVolume();
  if (rowCount_ > 0) {
    drawNames(names(), Rect(d(SIDE), 0, width - 2 * d(SIDE), 0), TITLE_FONT, d(TITLE_Y), d(UNDER_Y));
  } else {
    const int height = renderer.getLineHeight(TEXT_FONT);
    audioui::drawCentred(renderer, TEXT_FONT, tr(STR_AUDIO_NOTHING_PLAYING), d(VIEW_TOP + FOOT_TOP) / 2 - height / 2,
                         height, 1, /*bold=*/false, Shade::INK);
  }
  drawProgress();
  drawTransport();
  if (recent_) {
    drawRecent();
  } else {
    drawBeside();
  }
  drawFoot();
}

void AudioHomeActivity::render(RenderLock&& lock) {
  if (popup_.processRender(renderer, mappedInput)) return;
  UiListActivity::render(std::move(lock));
  drawnAt_ = millis();
  drawAgainMs_ = audioui::positionEveryMs(np_);
}
