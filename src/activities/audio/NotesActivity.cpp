#include "NotesActivity.h"

#if CROSSFADE_AUDIO && CROSSPOINT_VOICE_NOTES

#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <memory>

#include "AudioUi.h"
#include "HapticFeedback.h"
#include "NoteActivity.h"
#include "activities/ActivityManager.h"
#include "components/icons/controlCenterIcons.h"
#include "voice/Transcriber.h"

namespace {
// How often the running length is drawn: each is a refresh, so a long recording counts in larger steps.
constexpr uint32_t COUNT_EACH_SECOND_S = 60;
constexpr uint32_t LENGTH_EVERY_S = 5;
constexpr int PROGRESS_STEP = 10;
}  // namespace

void NotesActivity::onEnter() {
  shownText_ = voice::transcriber::version();
  AudioRowsActivity::onEnter();
}

void NotesActivity::onExit() {
  if (voice::recorder::state() == voice::recorder::State::Recording) {
    voice::recorder::stopAndWait();
    if (voice::transcriber::ready()) voice::transcriber::add(voice::recorder::path());
  } else {
    voice::recorder::stop();
  }
  AudioRowsActivity::onExit();
}

int NotesActivity::headerHeight() const { return GUI.libraryHeaderHeight(renderer); }

void NotesActivity::drawChrome() {
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawLibraryHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), headerHeight()}, nullptr,
                        /*divider=*/true, navstrip::Place::Recorder, headerHits_);
}

void NotesActivity::drawEmpty(const Rect& area) {
  if (stale_) return;  // not read yet
  GUI.drawEmptyState(renderer, area, BaseTheme::EmptyIcon::Podcast, tr(STR_NOTES_EMPTY), tr(STR_NOTES_EMPTY_BODY));
}

void NotesActivity::drawFooter() {
  AudioRowsActivity::drawFooter();
  recordButton_.draw(renderer, listArea(), recordingRows() ? nullptr : &icon_cc_plus);
}

// Before the rows it floats over.
bool NotesActivity::handleCustomInput() {
  if (!popup.isActive()) {
    if (recordButton_.tapped(renderer, mappedInput)) {
      app.clearTapFlash();
      toggleRecording();
      return true;
    }
  }
  return AudioRowsActivity::handleCustomInput();
}

bool NotesActivity::handleTap(const int x, const int y) {
  BaseTheme::LibraryHeaderLayout header;
  {
    RenderLock lock(*this);
    header = headerHits_;
  }
  navstrip::Place place;
  if (!header.placeAt(x, y, place)) return false;
  haptic_feedback::touchAction();
  app.clearTapFlash();
  if (place != navstrip::Place::Recorder) activityManager.goToPlace(place);
  return true;
}

int NotesActivity::listCount() const { return recordingRows() + static_cast<int>(notes_.size()); }

void NotesActivity::fillRow(const int index, Row& row) {
  using voice::recorder::State;
  char text[64];
  if (index < recordingRows()) {
    row.icon = UIIcon::Podcast;
    switch (recording_) {
      case State::Idle:
        break;
      case State::Starting:
        row.title = tr(STR_NOTES_STARTING);
        break;
      case State::Recording:
        row.title = tr(STR_NOTES_STOP);
        audioui::clockLabel(shownSeconds_ * 1000, text, sizeof(text));
        row.value = text;
        break;
      case State::Saving:
        row.title = tr(STR_NOTES_SAVING);
        break;
    }
    return;
  }
  const voice::Note& n = notes_[static_cast<size_t>(index - recordingRows())];
  row.icon = UIIcon::FileOther;
  row.title = n.opening.empty() ? n.when() : n.opening;
  if (!n.opening.empty()) row.subtitle = n.when() + " \xC2\xB7 ";
  audioui::clockLabel(n.lengthMs, text, sizeof(text));
  row.subtitle += text;
  int percent = 0;
  if (voice::transcriber::current(percent) == n.path) {
    snprintf(text, sizeof(text), tr(STR_NOTES_WRITING_FORMAT), shownPercent_);
    row.subtitle += std::string(" \xC2\xB7 ") + text;
  } else if (voice::transcriber::waiting(n.path)) {
    row.subtitle += std::string(" \xC2\xB7 ") + tr(STR_NOTES_WAITING);
  }
}

// A message box: these texts are longer than the status line.
void NotesActivity::say(const char* text) {
  const char* ok[] = {tr(STR_OK_BUTTON)};
  popup.showMessage("", text, ok, 1, -1, [this](int) { requestUpdate(); });
  requestUpdate();
}

void NotesActivity::activateIndex(const int index) {
  nav.selected = index;
  app.clearTapFlash();
  if (index < recordingRows()) {
    toggleRecording();
  } else {
    openNote(static_cast<size_t>(index - recordingRows()));
  }
}

void NotesActivity::onRowLongPress(const int index) {
  app.clearTapFlash();
  if (index >= recordingRows()) noteMenu(static_cast<size_t>(index - recordingRows()));
}

void NotesActivity::toggleRecording() {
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

void NotesActivity::openNote(const size_t at) {
  if (at >= notes_.size()) return;
  std::string text = tr(STR_NOTES_NO_TEXT);
  if (notes_[at].hasText && !voice::readText(notes_[at], text)) {
    say(tr(STR_AUDIO_CARD_ERROR));
    return;
  }
  auto viewer = makeUniqueNoThrow<NoteActivity>(renderer, mappedInput, notes_[at], std::move(text));
  if (!viewer) {
    LOG_ERR("VOICE", "OOM: note screen");
    return;
  }
  startActivityForResult(std::move(viewer), [this](const ActivityResult&) { requestUpdate(); });
}

void NotesActivity::noteMenu(const size_t at) {
  if (at >= notes_.size()) return;
  const std::string path = notes_[at].path;
  const std::string when = notes_[at].when();
  const char* options[] = {notes_[at].hasText ? tr(STR_NOTES_WRITE_AGAIN) : tr(STR_NOTES_WRITE), tr(STR_DELETE)};
  popup.show(when.c_str(), options, 2, -1, [this, path, when](const int choice) {
    if (choice == 0) {
      if (voice::transcriber::ready()) {
        voice::transcriber::add(path);
      } else {
        say(tr(STR_NOTES_NO_SPEECH_FILES));
      }
    } else if (choice == 1) {
      const char* sure[] = {tr(STR_CANCEL), tr(STR_DELETE)};
      popup.showMessage(tr(STR_NOTES_DELETE_TITLE), when.c_str(), tr(STR_NOTES_DELETE_BODY), sure, 2, -1,
                        [this, path](const int answer) {
                          if (answer != 1) return;
                          voice::transcriber::remove(path);
                          voice::Note gone;
                          gone.path = path;
                          if (!voice::remove(gone)) say(tr(STR_AUDIO_CARD_ERROR));
                          stale_ = true;
                        });
      requestUpdate();
    }
  });
  requestUpdate();
}

void NotesActivity::readNotes() {
  std::vector<voice::Note> found;
  voice::list(found);
  {
    RenderLock lock(*this);
    notes_ = std::move(found);
  }
  stale_ = false;
  requestUpdate();
}

bool NotesActivity::settle() {
  if (stale_) readNotes();
  return true;
}

std::string NotesActivity::rowKey(const int index) const {
  return index < recordingRows() ? "recording" : notes_[static_cast<size_t>(index - recordingRows())].path;
}

void NotesActivity::watchRecorder() {
  using voice::recorder::State;
  voice::recorder::onScreen();
  voice::recorder::prepare();
  const State now = voice::recorder::state();
  if (now != recording_) {
    {
      RenderLock lock(*this);
      recording_ = now;
      shownSeconds_ = 0;
    }
    if (now == State::Idle) {
      stale_ = true;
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

void NotesActivity::watchTranscriber() {
  int percent = 0;
  const bool writing = !voice::transcriber::current(percent).empty();
  percent = writing ? percent / PROGRESS_STEP * PROGRESS_STEP : 0;
  if (percent != shownPercent_) {
    shownPercent_ = percent;
    requestUpdate();
  }
  if (voice::transcriber::version() == shownText_) return;
  shownText_ = voice::transcriber::version();
  stale_ = true;
  using voice::transcriber::Problem;
  switch (voice::transcriber::takeProblem()) {
    case Problem::None:
      break;
    case Problem::NoFiles:
      say(tr(STR_NOTES_NO_SPEECH_FILES));
      break;
    case Problem::Memory:
      say(tr(STR_NOTES_WRITE_NO_MEMORY));
      break;
    case Problem::Card:
      say(tr(STR_AUDIO_CARD_ERROR));
      break;
    case Problem::NoWords:
      say(tr(STR_NOTES_NO_WORDS));
      break;
  }
}

void NotesActivity::work() {
  watchRecorder();
  watchTranscriber();
  if (stale_ && drawn_) readNotes();  // the first frame goes out before the card is read
}

void NotesActivity::render(RenderLock&& lock) {
  AudioRowsActivity::render(std::move(lock));
  drawn_ = true;
}

#endif
