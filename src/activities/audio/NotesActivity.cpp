#include "NotesActivity.h"

#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <memory>

#include "AudioUi.h"
#include "NoteActivity.h"
#include "components/UITheme.h"
#include "voice/Transcriber.h"

namespace {
constexpr int PROGRESS_STEP = 10;
}  // namespace

void NotesActivity::onEnter() {
  shownText_ = voice::transcriber::version();
  AudioRowsActivity::onEnter();
}

const char* NotesActivity::headerTitle() const { return tr(STR_NOTES_RECORDINGS); }

void NotesActivity::drawEmpty(const Rect& area) {
  if (stale_) return;  // not read yet
  GUI.drawEmptyState(renderer, area, Theme::EmptyIcon::Podcast, tr(STR_NOTES_EMPTY), tr(STR_NOTES_EMPTY_BODY));
}

int NotesActivity::listCount() const { return static_cast<int>(notes_.size()); }

void NotesActivity::fillRow(const int index, Row& row) {
  char text[64];
  const voice::Note& n = notes_[static_cast<size_t>(index)];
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
  openNote(static_cast<size_t>(index));
}

void NotesActivity::onRowLongPress(const int index) {
  app.clearTapFlash();
  noteMenu(static_cast<size_t>(index));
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
  return notes_[static_cast<size_t>(index)].path;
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
  watchTranscriber();
  if (stale_ && drawn_) readNotes();  // the first frame goes out before the card is read
}

void NotesActivity::render(RenderLock&& lock) {
  AudioRowsActivity::render(std::move(lock));
  drawn_ = true;
}

