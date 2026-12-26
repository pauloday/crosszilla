#include "AudioBooksActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <cstring>
#include <memory>

#include "AudioFindActivity.h"
#include "AudioJobs.h"
#include "AudioListActivity.h"
#include "AudioModel.h"
#include "AudioTransferActivity.h"
#include "AudioUi.h"
#include "HapticFeedback.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/theme/Theme.h"

namespace {
// A long read shows how far it is this often.
constexpr uint32_t STATUS_EVERY_MS = 3000;
constexpr int STEP_FIND = 100;  // for repeat(); AudioRowsActivity has its own from 0
}  // namespace

void AudioBooksActivity::onEnter() {
  if (audiomodel::booksRead()) audiomodel::refreshOpenBook();
  AudioRowsActivity::onEnter();
}

void AudioBooksActivity::onExit() {
  if (statusOn_) statusline::clear();
  AudioRowsActivity::onExit();
}

void AudioBooksActivity::status(const char* text) {
  if (text) {
    statusline::set(text);
    statusOn_ = true;
  } else if (statusOn_) {
    statusline::clear();
    statusOn_ = false;
  }
  requestUpdate();
}

const char* AudioBooksActivity::headerTitle() const { return tr(STR_APP_AUDIOBOOKS); }

int AudioBooksActivity::listCount() const { return static_cast<int>(audiomodel::books().size()); }

std::string AudioBooksActivity::rowKey(const int index) const {
  return audiomodel::books()[static_cast<size_t>(index)].path;
}

void AudioBooksActivity::fillRow(const int index, Row& row) {
  const audio::BookEntry& b = audiomodel::books()[static_cast<size_t>(index)];
  row.picture = true;
  row.cover = b.cover;
  row.title = b.title;
  row.subtitle = b.author;
  char text[48] = {};
  if (b.finished) {
    row.trailing = UIIcon::Done;
  } else if (b.started && b.totalMs > b.positionMs) {
    audioui::timeLeft(b.totalMs - b.positionMs, text, sizeof(text));
  } else {
    audioui::length(b.totalMs, text, sizeof(text));
  }
  // The time goes with the author: beside a long title the row has no room for it.
  if (text[0]) row.subtitle += row.subtitle.empty() ? std::string(text) : std::string(" \xC2\xB7 ") + text;
  const audio::Player& player = audio::Player::get();
  if (player.source() == audio::Source::Book && player.active() && player.book() &&
      strcmp(player.book()->path(), b.path) == 0) {
    row.trailing = UIIcon::Playing;
  }
}

void AudioBooksActivity::activateIndex(const int index) {
  nav.selected = index;
  app.clearTapFlash();
  if (index < 0 || index >= listCount()) return;
  if (audio::Player::get().playBook(audiomodel::books()[static_cast<size_t>(index)].path)) {
    showPlaying();
  } else {
    statusline::set(tr(STR_AUDIO_CANNOT_PLAY), statusline::Tone::Note, statusline::NOTE_MS);
    requestUpdate();
  }
}

void AudioBooksActivity::openOver(std::unique_ptr<Activity> screen) {
  if (!screen) {
    LOG_ERR("AUDIO", "OOM: audio screen");
    return;
  }
  // What it fetched is read again by work().
  startActivityForResult(std::move(screen), [this](const ActivityResult&) {
    audiomodel::refreshOpenBook();
    requestUpdate();
  });
}

void AudioBooksActivity::onRowLongPress(const int index) {
  app.clearTapFlash();
  if (index >= listCount()) return;
  const audio::BookEntry& book = audiomodel::books()[static_cast<size_t>(index)];
  const std::string path = book.path;
  const std::string title = book.title;
  const char* options[] = {tr(STR_AUDIO_PLAY), tr(STR_AUDIO_CHAPTERS), tr(STR_DELETE), tr(STR_AUDIO_DOWNLOAD_REST)};
  popup.show(title.c_str(), options, book.partial() ? 4 : 3, -1, [this, index, path, title](const int choice) {
    if (choice == 0) {
      activateIndex(index);
    } else if (choice == 1) {
      openOver(makeUniqueNoThrow<AudioListActivity>(renderer, mappedInput, AudioListActivity::Kind::Chapters, 0, title,
                                                    path));
    } else if (choice == 2) {
      const char* sure[] = {tr(STR_CANCEL), tr(STR_DELETE)};
      popup.showMessage(tr(STR_AUDIO_DELETE_BOOK_TITLE), title.c_str(), tr(STR_AUDIO_DELETE_BOOK_BODY), sure, 2, -1,
                        [path](const int answer) {
                          if (answer != 1) return;
                          auto& player = audio::Player::get();
                          if (player.book() && path == player.book()->path()) player.stop();
                          audio::deleteBook(path.c_str());
                          audiomodel::invalidate();
                        });
      requestUpdate();
    } else if (choice == 3) {
      openOver(makeUniqueNoThrow<AudioTransferActivity>(renderer, mappedInput, tr(STR_APP_AUDIOBOOKS),
                                                        audiojobs::downloadRest(path)));
    }
  });
  requestUpdate();
}

void AudioBooksActivity::drawChrome() {
  AudioRowsActivity::drawChrome();
  find_ = Rect{0, 0, 0, 0};
  if (statusline::text()) return;
  find_ = stripActionCell(renderer);
  stripAction(renderer, icon_cc_plus);
}

bool AudioBooksActivity::handleTap(const int x, const int y) {
  Rect find;
  {
    RenderLock lock(*this);
    find = find_;
  }
  if (!audioui::contains(find, x, y)) return false;
  haptic_feedback::touchAction();
  app.clearTapFlash();
  findBooks();
  return true;
}

void AudioBooksActivity::findBooks() {
  noteStep({screenstate::Step::Kind::Action, STEP_FIND, {}});
  openOver(makeUniqueNoThrow<AudioFindActivity>(renderer, mappedInput, AudioFindActivity::What::Audiobooks));
}

bool AudioBooksActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action || step.index != STEP_FIND) {
    return AudioRowsActivity::repeat(step, child);
  }
  findBooks();
  return true;
}

void AudioBooksActivity::drawEmpty(const Rect& area) {
  if (!audiomodel::booksRead()) return;  // the status line says what is going on
  GUI.drawEmptyState(renderer, area, Theme::EmptyIcon::Book, tr(STR_AUDIO_EMPTY_BOOKS),
                     tr(STR_AUDIO_EMPTY_BOOKS_BODY));
}

void AudioBooksActivity::playerChanged() { audiomodel::refreshOpenBook(); }

// Books already known are read in a moment; new ones take seconds each and show their count.
void AudioBooksActivity::load() {
  if (audiomodel::booksRead()) return;
  struct Progress {
    AudioBooksActivity* self;
    uint32_t at;
  } p{this, millis()};
  audiomodel::readBooks(
      [](const int done, const int total, void* ctx) {
        auto* s = static_cast<Progress*>(ctx);
        if (millis() - s->at < STATUS_EVERY_MS / 3) return;
        s->at = millis() + 2 * STATUS_EVERY_MS / 3;
        char text[64];
        snprintf(text, sizeof(text), tr(STR_MUSIC_READING_FORMAT), done, total);
        s->self->status(text);
        s->self->requestUpdateAndWait();
      },
      &p);
  status(nullptr);
}

bool AudioBooksActivity::settle() {
  load();
  return true;
}

void AudioBooksActivity::work() {
  if (drawn_) load();  // the first frame goes out before the card is read
}

void AudioBooksActivity::render(RenderLock&& lock) {
  AudioRowsActivity::render(std::move(lock));
  drawn_ = true;
}
