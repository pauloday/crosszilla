#pragma once

#include "AudioRowsActivity.h"

#if CROSSFADE_AUDIO && CROSSPOINT_VOICE_NOTES

#include "components/FloatingButton.h"
#include "components/UITheme.h"
#include "voice/NoteRecorder.h"
#include "voice/VoiceNotes.h"

// The recorder: a floating button that records, and the recordings. The words are written out in the background
// (voice/Transcriber.h). Kept apart from the audio home: no player and no now-playing bar here.
class NotesActivity final : public AudioRowsActivity {
 public:
  NotesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : AudioRowsActivity("Notes", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
  void render(RenderLock&&) override;
  bool settle() override;
  navstrip::Place place() const override { return navstrip::Place::Recorder; }

 protected:
  int listCount() const override;
  void fillRow(int index, Row& row) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  int headerHeight() const override;
  std::string rowKey(int index) const override;
  void drawChrome() override;
  void drawEmpty(const Rect& area) override;
  void drawFooter() override;
  bool handleCustomInput() override;
  bool handleTap(int x, int y) override;
  bool hasNowBar() const override { return false; }
  void work() override;

 private:
  // The row on top while a recording runs.
  int recordingRows() const { return recording_ == voice::recorder::State::Idle ? 0 : 1; }
  void toggleRecording();
  void openNote(size_t at);
  void noteMenu(size_t at);
  void readNotes();
  void watchRecorder();
  void watchTranscriber();
  void say(const char* text);

  BaseTheme::LibraryHeaderLayout headerHits_;
  FloatingButton recordButton_;
  std::vector<voice::Note> notes_;
  voice::recorder::State recording_ = voice::recorder::State::Idle;
  uint32_t shownSeconds_ = 0;
  int shownPercent_ = 0;
  uint32_t shownText_ = 0;  // voice::transcriber::version()
  bool stale_ = true;       // the list has to be read from the card
  bool drawn_ = false;
};

#endif
