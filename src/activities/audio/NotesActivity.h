#pragma once

#include "AudioRowsActivity.h"

#include "voice/VoiceNotes.h"

// The recordings of the audio screen. The words are written out in the background (voice/Transcriber.h).
class NotesActivity final : public AudioRowsActivity {
 public:
  NotesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : AudioRowsActivity("Notes", renderer, mappedInput) {}

  void onEnter() override;
  void render(RenderLock&&) override;
  bool settle() override;

 protected:
  int listCount() const override;
  void fillRow(int index, Row& row) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  std::string rowKey(int index) const override;
  const char* headerTitle() const override;
  void drawEmpty(const Rect& area) override;
  void work() override;

 private:
  void openNote(size_t at);
  void noteMenu(size_t at);
  void readNotes();
  void watchTranscriber();
  void say(const char* text);

  std::vector<voice::Note> notes_;
  int shownPercent_ = 0;
  uint32_t shownText_ = 0;  // voice::transcriber::version()
  bool stale_ = true;       // the list has to be read from the card
  bool drawn_ = false;
};

