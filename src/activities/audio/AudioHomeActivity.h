#pragma once

#include "AudioRowsActivity.h"
#include "components/FloatingButton.h"

#if CROSSFADE_AUDIO
// The audio home, the audio icon's other side of the Library: Music, Audiobooks and Podcasts on the segmented
// control at the foot. Same title row as the Library; its audio icon is a library icon here and goes
// back.
class AudioHomeActivity final : public AudioRowsActivity {
 public:
  AudioHomeActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, bool openPlayerFirst)
      : AudioRowsActivity("AudioHome", renderer, mappedInput), openPlayerFirst_(openPlayerFirst) {}

  void onEnter() override;
  void onExit() override;
  void render(RenderLock&&) override;
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool settle() override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;
  navstrip::Place place() const override { return navstrip::Place::Audio; }

 protected:
  int listCount() const override;
  void fillRow(int index, Row& row) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  void onBackButton() override;
  bool handleHomeGesture() override;
  std::string rowKey(int index) const override;
  void drawChrome() override;
  void drawFooter() override;
  bool handleCustomInput() override;
  int headerHeight() const override;
  int bottomBand() const override;
  void drawBottomBand(const Rect& area) override;
  void drawEmpty(const Rect& area) override;
  bool handleTap(int x, int y) override;
  void playerChanged() override;
  void work() override;
  void navigateButtons() override;

 private:
  enum Tab : int { MUSIC, BOOKS, PODCASTS, TAB_COUNT };
  enum class Load : uint8_t { Waiting, Scanning, Done };

  void selectTab(int tab);
  void keepTab() const;
  void loadTab();
  void loadMusic();
  void status(const char* text);
  void showAddSheet();
  void updatePodcasts();
  void openBook(int index);
  void afterSubScreen();

  int tab_ = MUSIC;
  freeink::ui::ListNav savedNav_[TAB_COUNT];
  Load load_[TAB_COUNT] = {};  // Waiting
  bool openPlayerFirst_;
  bool drawn_ = false;
  bool statusOn_ = false;
  uint32_t statusAt_ = 0;
  BaseTheme::LibraryHeaderLayout headerHits_;
  FloatingButton addButton_;
  BaseTheme::SegmentedHeaderLayout footerHits_;
};

#endif
