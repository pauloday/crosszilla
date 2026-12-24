#pragma once

#include "AudioRowsActivity.h"

// The audiobooks on the card, each with the time that is left. A tap plays one.
class AudioBooksActivity final : public AudioRowsActivity {
 public:
  AudioBooksActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
      : AudioRowsActivity("AudioBooks", renderer, mappedInput) {}

  void onEnter() override;
  void onExit() override;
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
  void playerChanged() override;
  void work() override;

 private:
  void status(const char* text);
  void load();
  void openOver(std::unique_ptr<Activity> screen);

  bool drawn_ = false;
  bool statusOn_ = false;
};
