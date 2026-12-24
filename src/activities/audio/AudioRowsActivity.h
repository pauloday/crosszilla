#pragma once

#include <string>
#include <vector>

#include "AudioArt.h"
#include "activities/UiListActivity.h"
#include "audio/AudioConfig.h"
#include "audio/AudioPlayer.h"
#include "components/OptionPopup.h"

#if CROSSFADE_AUDIO

// Base of the audio lists (the audio home and what it opens): themed rows with square pictures, read from the library
// only for the part of the list on screen, and the now-playing bar at the foot while something is loaded in the player.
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
    bool picture = false;  // a picture in place of the icon: `cover`, or a plate when it has none
    audio::CoverRef cover;
    // Set by the base.
    BaseTheme::ListRowSpec::Cover coverState = BaseTheme::ListRowSpec::Cover::None;
    char coverPath[128] = {};
  };

  // --- subclass contract ---
  // What row `index` shows. Render task, with the render lock held: take the lock to change what it reads.
  virtual void fillRow(int index, Row& row) = 0;
  // Something of the player's changed that rows may show (another song, play / pause).
  virtual void playerChanged() {}
  // From metrics.topPadding down.
  virtual int headerHeight() const;
  // Space at the foot under the now-playing bar (the audio home's segmented control).
  virtual int bottomBand() const { return 0; }
  // The now-playing bar at the foot while something is loaded.
  virtual bool hasNowBar() const { return true; }
  // Drawn in the list's place when there are no rows.
  virtual void drawEmpty(const Rect& area) {}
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
  BaseTheme::ListRowSpec::Cover rowCover(int index, const char*& path) const override;
  bool squareCovers() const override { return true; }
  uint8_t rowSubtitleLines() const override { return 1; }
  void drawFooter() override;

  void openPlayer();
  // The area between the header and what is at the foot.
  Rect listArea() const;

  OptionPopup popup;
  audioart::Maker covers;

 private:
  int nowBarHeight() const;
  void drawNowBar();
  const Row* row(int index) const;

  std::vector<Row> rows_;
  std::vector<freeink::ui::ListItem> items_;
  int first_ = 0;
  uint32_t playerVersion_ = 0;
  uint32_t playerFace_ = 0;
  bool barShown_ = false;
  Rect barHit_;
  Rect barButton_;
};

#endif
