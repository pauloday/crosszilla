#include "VoiceService.h"

#if CROSSPOINT_VOICE_NOTES

#include "NoteRecorder.h"
#include "Transcriber.h"
#include "util/BackgroundService.h"

namespace voice {

namespace {

void tick() {
  recorder::tick();
  transcriber::tick();
}

bool keepsAwake() { return recorder::state() != recorder::State::Idle || transcriber::busy(); }

// Runs before setup().
const bool registered = background::add({&tick, &keepsAwake, &releaseCard});

}  // namespace

void releaseCard() {
  (void)registered;
  recorder::stopAndWait();
  transcriber::stopAndWait();
}

}  // namespace voice

#endif  // CROSSPOINT_VOICE_NOTES
