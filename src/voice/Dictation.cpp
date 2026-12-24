#include "Dictation.h"

#if CROSSPOINT_VOICE_NOTES

#include <HalStorage.h>

#include "NoteRecorder.h"
#include "Transcriber.h"
#include "VoiceNotes.h"
#include "audio/AudioPlayer.h"

namespace voice::dictation {

namespace {

// The dot keeps it out of the list of notes.
const std::string PATH = std::string(NOTES_DIR) + "/.dictation.wav";
State g_state = State::Idle;

void clear() {
  Note note;
  note.path = PATH;
  if (Storage.exists(note.textPath().c_str())) Storage.remove(note.textPath().c_str());
  if (Storage.exists(PATH.c_str())) Storage.remove(PATH.c_str());
  g_state = State::Idle;
}

Result end(const Result result) {
  clear();
  return result;
}

}  // namespace

bool available() { return recorder::available(); }

bool start(Result& why) {
  why = Result::Busy;
  if (g_state != State::Idle || recorder::state() != recorder::State::Idle) return false;
  why = Result::NoMicrophone;
  if (!recorder::available()) return false;
  why = Result::NoSpeechFiles;
  if (!transcriber::ready()) return false;
  auto& player = audio::Player::get();
  if (player.playing()) player.pause();
  player.releaseMemory();
  makeFolder();
  clear();
  why = Result::Memory;
  if (!recorder::start(PATH)) return false;
  g_state = State::Starting;
  return true;
}

void stop() {
  if (g_state == State::Starting || g_state == State::Recording) recorder::stop();
}

void cancel() {
  if (g_state == State::Idle) return;
  if (g_state == State::Writing) {
    transcriber::remove(PATH);
  } else {
    recorder::stopAndWait();
  }
  clear();
}

State state() { return g_state; }
uint32_t lengthMs() { return g_state == State::Idle ? 0 : recorder::lengthMs(); }

int percent() {
  int percent = 0;
  return g_state == State::Writing && transcriber::current(percent) == PATH ? percent : 0;
}

Result poll(std::string& text) {
  if (g_state == State::Idle) return Result::Busy;
  if (g_state != State::Writing) {
    recorder::onScreen();
    switch (recorder::state()) {
      case recorder::State::Recording:
        g_state = State::Recording;
        return Result::Busy;
      case recorder::State::Starting:
      case recorder::State::Saving:
        return Result::Busy;
      case recorder::State::Idle:
        break;
    }
    switch (recorder::problem()) {
      case recorder::Problem::NoMicrophone:
      case recorder::Problem::Silent:
        return end(Result::NoMicrophone);
      case recorder::Problem::Card:
        return end(Result::Card);
      case recorder::Problem::Memory:
        return end(Result::Memory);
      case recorder::Problem::None:
        break;
    }
    if (recorder::path().empty()) return end(Result::NoWords);  // stopped before the microphone started
    transcriber::addFirst(PATH);
    g_state = State::Writing;
    return Result::Busy;
  }

  int unused = 0;
  if (transcriber::waiting(PATH) || transcriber::current(unused) == PATH) return Result::Busy;
  Note note;
  note.path = PATH;
  if (Storage.exists(note.textPath().c_str())) {
    if (!readText(note, text)) return end(Result::Card);
    for (size_t at; (at = text.find("\n\n")) != std::string::npos;) text.replace(at, 2, " ");
    return end(Result::Text);
  }
  switch (transcriber::takeProblem()) {
    case transcriber::Problem::NoFiles:
      return end(Result::NoSpeechFiles);
    case transcriber::Problem::Memory:
      return end(Result::Memory);
    case transcriber::Problem::Card:
      return end(Result::Card);
    case transcriber::Problem::None:  // the USB drive or sleep stopped it
    case transcriber::Problem::NoWords:
      break;
  }
  return end(Result::NoWords);
}

}  // namespace voice::dictation

#endif  // CROSSPOINT_VOICE_NOTES
