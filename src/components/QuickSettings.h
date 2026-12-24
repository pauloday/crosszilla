#pragma once

#include <HalFrontlight.h>

#include <atomic>
#include <functional>

#include "activities/Activity.h"
#include "components/FeedbackState.h"
#include "components/theme/Theme.h"

class GfxRenderer;
class MappedInputManager;

// Under the icon strip: a row with the switch of the light, the cool and the warm light with their link between them,
// and the battery, then a slider for each light that is on, or one for both when they are linked, and the quick tiles (Wi-Fi, invert,
// Bluetooth). Part of the main settings, and what a swipe down from the top edge shows over the other screens. Every
// menu over a book, map or wiki article has it without the tiles.
class QuickSettings {
 public:
  enum class Result : uint8_t {
    None,  // the input was not for this
    Used,  // nothing to redraw
    Redraw,
    Networks,  // Wi-Fi has no saved network: the host opens the list (openScreen)
  };

  explicit QuickSettings(GfxRenderer& renderer) : renderer_(renderer) {}
  ~QuickSettings();

  // Logical y where it ends when it starts under the icon strip.
  static int bottom(const GfxRenderer& renderer);
  // The same with both lights on, or with both off.
  static int bottom(const GfxRenderer& renderer, bool lightsOn);
  // In a menu, without the tiles: the height now and with both lights on, and where the next draw() puts it (render
  // task).
  static int menuHeight(const GfxRenderer& renderer);
  static int menuMaxHeight(const GfxRenderer& renderer);
  void setMenuTop(const int top) { menuTop_ = top; }
  // Render task.
  void draw();
  // Loop task, once per frame while it is on screen.
  Result handleInput(const MappedInputManager& input);
  void stepBrightness(int delta);
  void toggleLight();
  // Saves what was changed here. Also done when this goes away.
  void save();

  static bool opensScreen(Result result) { return result == Result::Networks; }
  // The screen of Result::Networks, over `host`. The framebuffer is the screen's from here on; `closed` runs
  // once it is gone.
  static void openScreen(Activity& host, Result which, GfxRenderer& renderer, MappedInputManager& input,
                         std::function<void()> closed = {});

 private:
  using Tone = HalFrontlight::Tone;
  static constexpr int TONES = HalFrontlight::TONES;

  // `menuTop`: -1 = under the icon strip, with the tiles.
  static Theme::ControlCenterSpec parts(int menuTop, bool cool, bool warm);
  static Theme::ControlCenterSpec partsNow(int menuTop);
  // As last drawn: what a finger can touch.
  Theme::ControlCenterLayout shown() const;
  void setPercent(int tone, int percent);
  Result tapped(int x, int y);
  Result runTile(int tile);

  GfxRenderer& renderer_;
  std::atomic<int> menuTop_{-1};
  std::atomic<bool> sliderShown_[TONES] = {};
  int dragging_ = -1;                 // the Tone of a slider; COOL has the one of both
  inputfeedback::Token joining_ = 0;  // the press of the Wi-Fi tile while the network is being joined
  bool tonesChanged_ = false;  // auto warmth moves them too, which is not saved
  bool lightChanged_ = false;  // the light may be off while the saved choice is on
};
