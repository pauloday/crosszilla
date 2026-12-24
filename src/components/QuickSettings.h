#pragma once

#include <HalFrontlight.h>

#include <atomic>

#include "components/RadioUse.h"
#include "components/theme/Theme.h"

class GfxRenderer;
class MappedInputManager;

// Under the icon strip: a row with the bulb, the cool and the warm light with the button for both between them,
// invert and the battery, then a slider for each light that is on, or one for both when they
// are linked, and a line with what uses the radio while it is on. Part of the main settings, of every menu over a book,
// map or wiki article, and what a swipe down from the top edge shows over the other screens.
class QuickSettings {
 public:
  enum class Result : uint8_t {
    None,  // the input was not for this
    Used,  // nothing to redraw
    Redraw
  };

  explicit QuickSettings(GfxRenderer& renderer);
  ~QuickSettings();

  // Logical y where it ends when it starts under the icon strip.
  static int bottom(const GfxRenderer& renderer);
  // The same with (`full`) or without all that comes and goes: a slider for each light and the line of the radio.
  static int bottom(const GfxRenderer& renderer, bool full);
  // In a menu: the height now and with both lights on, and where the next draw() puts it (render task). The line of the
  // radio is left out where it does not fit in `room`, and is not in the second.
  static int menuHeight(const GfxRenderer& renderer, int room);
  static int menuMaxHeight(const GfxRenderer& renderer);
  void setMenuPlace(const int top, const int room) {
    menuTop_ = top;
    menuRoom_ = room;
  }
  // Render task.
  void draw();
  // Loop task, once per frame while it is on screen.
  Result handleInput(const MappedInputManager& input);
  void stepBrightness(int delta);
  void toggleLight();
  // Saves what was changed here. Also done when this goes away.
  void save();

 private:
  using Tone = HalFrontlight::Tone;
  static constexpr int TONES = HalFrontlight::TONES;

  // `menuTop`: -1 = under the icon strip.
  static Theme::ControlCenterSpec parts(int menuTop, bool cool, bool warm, bool radio);
  static Theme::ControlCenterSpec partsNow(const GfxRenderer& renderer, int menuTop, int menuRoom);
  // As last drawn: what a finger can touch.
  Theme::ControlCenterLayout shown() const;
  void setPercent(int tone, int percent);
  Result tapped(int x, int y);
  // Changes what shines, or turns it off when that is on already.
  Result setLight(HalFrontlight::Mode mode);

  GfxRenderer& renderer_;
  std::atomic<int> menuTop_{-1};
  std::atomic<int> menuRoom_{0};
  std::atomic<radiouse::Kind> radioShown_{radiouse::Kind::None};
  uint32_t radioVersion_;  // of radiouse, as last asked to draw
  std::atomic<bool> sliderShown_[TONES] = {};
  int dragging_ = -1;                 // the Tone of a slider; COOL has the one of both
  bool tonesChanged_ = false;  // auto warmth moves them too, which is not saved
  bool lightChanged_ = false;  // the light may be off while the saved choice is on
};
