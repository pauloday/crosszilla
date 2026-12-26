#pragma once

#include <atomic>

#include "AudioRowsActivity.h"

// Music and podcasts: a row of tiles with the ways into the whole library, and below it the albums or shows as covers,
// two beside each other.
class AudioShelfActivity final : public AudioRowsActivity {
 public:
  enum class Kind : uint8_t { Music, Podcasts };

  AudioShelfActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const Kind kind)
      : AudioRowsActivity("AudioShelf", renderer, mappedInput), kind_(kind) {}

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
  int headerHeight() const override;
  void drawChrome() override;
  void buildScreen(UiScreen& screen) override;
  int swipeRows(int travel) override;
  void drawEmpty(const Rect& area) override;
  bool handleTap(int x, int y) override;
  void work() override;

 private:
  enum class Load : uint8_t { Waiting, Scanning, Done };
  static constexpr int MAX_TILES = 4;

  bool music() const { return kind_ == Kind::Music; }
  int tileCount() const;
  void openTile(int tile);
  void drawCell(const Rect& cell, const Row& row, bool highlight) const;
  void load();
  void loadMusic();
  void status(const char* text);
  void findPodcasts();
  void updatePodcasts();

  const Kind kind_;
  Load load_ = Load::Waiting;
  bool drawn_ = false;
  bool statusOn_ = false;
  uint32_t statusAt_ = 0;
  Rect tiles_[MAX_TILES];
  Rect find_;     // more podcasts
  Rect refresh_;  // reads all the podcasts again
  std::atomic<int> cellHeight_{0};
};
