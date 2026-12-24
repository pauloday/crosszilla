#pragma once

#include <atomic>
#include <functional>

#include "activities/Activity.h"
#include "components/FeedbackState.h"
#include "components/theme/Theme.h"

class GfxRenderer;
class MappedInputManager;

// The light sliders and the quick tiles (Wi-Fi, invert, Bluetooth) under the icon strip: part of the main settings, and
// what a swipe down from the top edge shows over the other screens. Every menu over a book, map or wiki article has the
// sliders alone, above the icon strip at the bottom of the screen.
class QuickSettings {
 public:
  enum class Result : uint8_t {
    None,  // the input was not for this
    Used,  // nothing to redraw
    Redraw,
    Warmth,    // auto warmth owns the warmth: the host opens its settings (openScreen)
    Networks,  // Wi-Fi has no saved network: the host opens the list (openScreen)
  };

  explicit QuickSettings(GfxRenderer& renderer) : renderer_(renderer) {}
  ~QuickSettings();

  // Logical y where it ends when it starts under the icon strip.
  static int bottom(const GfxRenderer& renderer);
  // In a menu there are only the sliders: their height, and where the next draw() puts them (render task).
  static int menuHeight(const GfxRenderer& renderer);
  void setMenuTop(const int top) { menuTop_ = top; }
  // Render task.
  void draw() const;
  // Loop task, once per frame while it is on screen.
  Result handleInput(const MappedInputManager& input);
  void stepBrightness(int delta);
  void toggleLight();
  // Saves what was changed here. Also done when this goes away.
  void save();

  static bool opensScreen(Result result) { return result == Result::Warmth || result == Result::Networks; }
  // The screen of Result::Warmth or Networks, over `host`. The framebuffer is the screen's from here on; `closed` runs
  // once it is gone.
  static void openScreen(Activity& host, Result which, GfxRenderer& renderer, MappedInputManager& input,
                         std::function<void()> closed = {});

 private:
  enum Slider { BRIGHTNESS, WARMTH, SLIDERS };

  // `menuTop`: -1 = under the icon strip, with the tiles.
  static Theme::ControlCenterSpec parts(int menuTop);
  Theme::ControlCenterSpec spec() const { return parts(menuTop_); }
  static int percent(int slider);  // as the slider shows it
  void set(int slider, int percent);
  Result tapped(int x, int y);
  Result runTile(int tile);

  GfxRenderer& renderer_;
  std::atomic<int> menuTop_{-1};
  int dragging_ = -1;                 // a Slider
  inputfeedback::Token joining_ = 0;  // the press of the Wi-Fi tile while the network is being joined
  bool brightnessChanged_ = false;
  bool warmthChanged_ = false;  // auto warmth moves it too, which is not saved
  bool lightChanged_ = false;   // the light may be off while the saved choice is on
};
