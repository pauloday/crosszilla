#pragma once

#include "activities/reader/DictionaryDefinitionActivity.h"
#include "audio/AudioConfig.h"

#if CROSSFADE_AUDIO && CROSSPOINT_VOICE_NOTES

#include "voice/VoiceNotes.h"

// The text of a voice note, with a bar at the foot that plays and pauses the original recording. OK does the same.
// The sound ends with the screen.
class NoteActivity final : public DictionaryDefinitionActivity {
 public:
  NoteActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const voice::Note& note, std::string text)
      : DictionaryDefinitionActivity(renderer, mappedInput, note.when(), std::move(text)),
        path_(note.path),
        lengthMs_(note.lengthMs) {}

  void onExit() override;

 protected:
  int footHeight() const override;
  void drawFoot() override;
  bool handleFoot() override;
  const char* confirmLabel() const override;

 private:
  Rect bar() const;
  bool loaded() const;
  bool playing() const;
  void togglePlay();

  const std::string path_;
  const uint32_t lengthMs_;
  bool shownPlaying_ = false;
};

#endif
