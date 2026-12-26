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
  bool repeat(const screenstate::Step& step, const std::string& child) override;

 protected:
  int listCount() const override;
  void fillRow(int index, Row& row) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  std::string rowKey(int index) const override;
  const char* headerTitle() const override;
  void drawChrome() override;
  bool handleTap(int x, int y) override;
  void drawEmpty(const Rect& area) override;
  void playerChanged() override;
  void work() override;

 private:
  void status(const char* text);
  void load();
  void findBooks();
  void openOver(std::unique_ptr<Activity> screen);

  Rect find_;  // more audiobooks
  bool drawn_ = false;
  bool statusOn_ = false;
};
