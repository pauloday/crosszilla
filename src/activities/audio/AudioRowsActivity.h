#pragma once

#include <string>
#include <vector>

#include "AudioArt.h"
#include "activities/UiListActivity.h"
#include "audio/AudioPlayer.h"
#include "components/OptionPopup.h"

// Base of the audio lists (the audio home and what it opens): themed rows with square pictures, read from the library
// only for the part of the list on screen, and at the foot what plays, while something is loaded in the player.
class AudioRowsActivity : public UiListActivity {
 public:
  void onEnter() override;
  void onExit() override;
  void loop() override;
  void render(RenderLock&&) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;

 protected:
  AudioRowsActivity(const char* name, GfxRenderer& renderer, MappedInputManager& mappedInput)
      : UiListActivity(name, renderer, mappedInput, /*wantsTouchLongPress=*/true) {}

  struct Row {
    std::string title;
    std::string subtitle;
    std::string value;
    std::string heading;  // section heading over the row
    UIIcon icon = UIIcon::None;
    UIIcon trailing = UIIcon::None;
    bool muted = false;
    bool chosen = false;   // the dot of the current choice
    bool picture = false;  // a picture in place of the icon: `cover`, or a plate when it has none
    audio::CoverRef cover;
    // Set by the base.
    Theme::ListRowSpec::Cover coverState = Theme::ListRowSpec::Cover::None;
    char coverPath[128] = {};
  };

  // --- subclass contract ---
  // What row `index` shows. Render task, with the render lock held: take the lock to change what it reads.
  virtual void fillRow(int index, Row& row) = 0;
  // Something of the player's changed that rows may show (another song, play / pause).
  virtual void playerChanged() {}
  // From metrics.topPadding down.
  virtual int headerHeight() const;
  bool headerBattery() const override { return true; }
  // Drawn in the list's place when there are no rows.
  virtual void drawEmpty(const Rect& area) {}
  // A band under the list, above the foot.
  virtual int bottomBand() const { return 0; }
  virtual void drawBottomBand(const Rect& area) {}
  // Taps outside the rows. True: handled.
  virtual bool handleTap(int x, int y) { return false; }
  // Before the popup, buttons and taps.
  virtual void work() {}

  int listCount() const override = 0;
  void buildScreen(UiScreen& screen) override;
  bool handleCustomInput() override;
  UIIcon rowIcon(int index) const override;
  UIIcon rowTrailingIcon(int index) const override;
  bool rowMuted(int index) const override;
  bool rowChosen(int index) const override;
  Theme::ListRowSpec::Cover rowCover(int index, const char*& path) const override;
  bool squareCovers() const override { return true; }
  uint8_t rowSubtitleLines() const override { return 1; }
  RowHeights rowHeights(const freeink::ui::ListProps&) const override { return RowHeights::Each; }
  int rowHeight(const freeink::ui::ListProps& props, const ThemedRowOptions& options, int index, int width) override;
  void drawFooter() override;

  // The player's own screen, over this one or, where this one was opened from it, under it.
  void openPlayer();
  // After starting something: the audio screen, which has the controls.
  void showPlaying();
  // The area between the header and what is at the foot.
  Rect listArea() const;
  // Reads `count` rows from `first` on, for drawing.
  void readRows(int first, int count, int coverSize);
  const Row* row(int index) const;
  static freeink::ui::ListItem itemOf(const Row& row, int index);

  OptionPopup popup;
  audioart::Maker covers;

  std::vector<freeink::ui::ListItem> items_;  // of the rows read

 private:
  void drawNowFoot();

  std::vector<Row> rows_;
  int first_ = 0;
  // The row that rowHeight() asks about, which row() then gives.
  const Row* measured_ = nullptr;
  int measuredIndex_ = 0;
  uint32_t playerVersion_ = 0;
  uint32_t playerFace_ = 0;
  uint32_t drawnAt_ = 0;
  uint32_t drawAgainMs_ = 0;
  bool footShown_ = false;
  AudioFoot foot_;  // render task
  Rect footHit_;
};

