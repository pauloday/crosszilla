#include "QuickSettings.h"

#include <BlePageTurner.h>
#include <BoardConfig.h>
#include <GfxRenderer.h>
#include <HalFrontlight.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/settings/SettingsActivity.h"
#include "components/InputFeedback.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "network/WifiSwitch.h"
#include "util/AutoWarmth.h"
#include "util/SlideSwitch.h"

namespace {
// Turning the light off is what the button beside the slider is for.
constexpr int MIN_BRIGHTNESS = 1;
// What the warmth button goes back to: the last warmth that was not 0.
uint8_t lastWarmth = 50;

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}

// Auto warmth is on and can run: the schedule owns the warmth.
bool warmthFollowsSchedule() { return autowarmth::target() >= 0; }
}  // namespace

BaseTheme::ControlCenterSpec QuickSettings::parts(const int menuTop) {
  BaseTheme::ControlCenterSpec spec;
  spec.top = menuTop;
  spec.brightness = Frontlight.present();
  spec.warmth = spec.brightness && Frontlight.hasColorTemperature();
  spec.lamp = !slideSwitchOwnsLight();
  if (BoardConfig::hasTouch() && menuTop < 0) {
    spec.tileCount = bleturner::status().compiledIn ? BaseTheme::CC_TILES : BaseTheme::CC_TILES - 1;
    for (int i = 0; i < spec.tileCount; ++i) spec.tileTap[i] = true;
    // A tile whose function the slide switch owns shows its state but takes no tap.
    if (slideSwitchOwns(CrossPointSettings::SLIDE_SWITCH_NIGHT_MODE)) spec.tileTap[BaseTheme::CC_TILE_INVERTED] = false;
  }
  return spec;
}

int QuickSettings::bottom(const GfxRenderer& renderer) {
  BaseTheme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, parts(-1), layout);
  return layout.bottom;
}

int QuickSettings::menuHeight(const GfxRenderer& renderer) {
  BaseTheme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, parts(0), layout);
  return layout.bottom;
}

void QuickSettings::draw() const {
  const auto what = spec();
  BaseTheme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer_, what, layout);
  BaseTheme::ControlCenterState state;
  state.percent[BRIGHTNESS] = std::max<int>(MIN_BRIGHTNESS, Frontlight.brightness());
  state.percent[WARMTH] = Frontlight.warmth();
  state.toggleOn[BRIGHTNESS] = Frontlight.isOn();
  state.toggleOn[WARMTH] = Frontlight.warmth() > 0;
  state.autoWarmth = warmthFollowsSchedule();
  state.tileOn[BaseTheme::CC_TILE_WIFI] = wifiswitch::isOn();
  state.tileOn[BaseTheme::CC_TILE_INVERTED] = SETTINGS.screenInverted != 0;
  state.tileOn[BaseTheme::CC_TILE_BLUETOOTH] = SETTINGS.ble.enabled != 0;
  GUI.drawControlCenter(renderer_, what, layout, state);
  for (int i = 0; i < SLIDERS; ++i) {
    const bool locked = i == WARMTH && state.autoWarmth;
    if (!locked) {
      inputfeedback::target(renderer_, layout.minus[i]);
      inputfeedback::target(renderer_, layout.plus[i]);
    }
    inputfeedback::target(renderer_, layout.toggle[i]);
  }
  for (int i = 0; i < what.tileCount; ++i) {
    if (what.tileTap[i]) inputfeedback::target(renderer_, layout.tile[i]);
  }
}

void QuickSettings::set(const int slider, const int percent) {
  if (slider == WARMTH) {
    const auto value = static_cast<uint8_t>(std::clamp(percent, 0, 100));
    if (value > 0) lastWarmth = value;
    Frontlight.setWarmth(value);
    warmthChanged_ = true;
    return;
  }
  Frontlight.setBrightness(static_cast<uint8_t>(std::clamp(percent, MIN_BRIGHTNESS, 100)));
  brightnessChanged_ = true;
  if (!Frontlight.isOn() && !slideSwitchOwnsLight()) toggleLight();
}

void QuickSettings::stepBrightness(const int delta) {
  if (Frontlight.present()) set(BRIGHTNESS, Frontlight.brightness() + delta);
}

void QuickSettings::toggleLight() {
  if (!Frontlight.present() || slideSwitchOwnsLight()) return;
  Frontlight.setOn(!Frontlight.isOn());
  lightChanged_ = true;
}

QuickSettings::~QuickSettings() {
  inputfeedback::complete(joining_);
  save();
}

QuickSettings::Result QuickSettings::handleInput(const MappedInputManager& input) {
  if (joining_ != 0 && !wifiswitch::joining()) {
    inputfeedback::complete(joining_);
    joining_ = 0;
  }
  int x = 0;
  int y = 0;
  if (dragging_ >= 0) {
    BaseTheme::ControlCenterLayout layout;
    GUI.layoutControlCenter(renderer_, spec(), layout);
    const Rect& track = layout.track[dragging_];
    if (input.isScreenTouchHeld(x, y)) {
      // The light follows the finger; the slider is drawn once, when it lifts.
      if (track.width > 0) set(dragging_, ((x - track.x) * 100 + track.width / 2) / track.width);
      return Result::Used;
    }
    dragging_ = -1;
    return Result::Redraw;
  }
  if (input.wasScreenTouchPressed(x, y)) {
    BaseTheme::ControlCenterLayout layout;
    GUI.layoutControlCenter(renderer_, spec(), layout);
    for (int i = 0; i < SLIDERS; ++i) {
      if (!contains(layout.track[i], x, y) || (i == WARMTH && warmthFollowsSchedule())) continue;
      dragging_ = i;
      const Rect& track = layout.track[i];
      set(i, ((x - track.x) * 100 + track.width / 2) / track.width);
      return Result::Used;
    }
    return Result::None;
  }
  return input.wasScreenTapped(x, y) ? tapped(x, y) : Result::None;
}

QuickSettings::Result QuickSettings::tapped(const int x, const int y) {
  const auto what = spec();
  BaseTheme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer_, what, layout);
  if (y >= layout.bottom) return Result::None;
  const int level[SLIDERS] = {Frontlight.brightness(), Frontlight.warmth()};
  for (int i = 0; i < SLIDERS; ++i) {
    const bool locked = i == WARMTH && warmthFollowsSchedule();
    if (contains(layout.toggle[i], x, y)) {
      inputfeedback::show(renderer_, layout.toggle[i]);
      haptic_feedback::touchAction();
      if (locked) {
        save();
        return Result::Warmth;
      }
      if (i == BRIGHTNESS) {
        toggleLight();
      } else {
        set(WARMTH, level[WARMTH] > 0 ? 0 : lastWarmth);
      }
      return Result::Redraw;
    }
    const int step = contains(layout.minus[i], x, y) ? -1 : contains(layout.plus[i], x, y) ? 1 : 0;
    if (step == 0 || locked) continue;
    inputfeedback::show(renderer_, step < 0 ? layout.minus[i] : layout.plus[i]);
    haptic_feedback::touchAction();
    set(i, level[i] + step);
    return Result::Redraw;
  }
  for (int i = 0; i < what.tileCount; ++i) {
    if (!what.tileTap[i] || !contains(layout.tile[i], x, y)) continue;
    inputfeedback::show(renderer_, layout.tile[i]);
    return runTile(i);
  }
  return Result::None;
}

QuickSettings::Result QuickSettings::runTile(const int tile) {
  haptic_feedback::touchAction();
  switch (tile) {
    case BaseTheme::CC_TILE_WIFI:
      if (wifiswitch::isOn()) {
        wifiswitch::turnOff();
        return Result::Redraw;
      }
      switch (wifiswitch::turnOn()) {
        case wifiswitch::Start::NoNetwork:
          save();
          return Result::Networks;
        case wifiswitch::Start::Failed:
          statusline::set(tr(STR_WIFI_START_FAILED), statusline::Tone::Note, statusline::NOTE_MS);
          break;
        default:
          joining_ = inputfeedback::hold();  // until it is connected, or cannot be
          break;
      }
      return Result::Redraw;
    case BaseTheme::CC_TILE_INVERTED:
      SETTINGS.screenInverted = SETTINGS.screenInverted ? 0 : 1;
      // Every pixel changes: the clean waveform leaves no ghost of the old colors.
      renderer_.promoteNextRefresh(HalDisplay::HALF_REFRESH);
      break;
    default:
      SETTINGS.ble.enabled = SETTINGS.ble.enabled ? 0 : 1;
      if (!SETTINGS.ble.enabled) bleturner::switchOff();
      break;
  }
  SETTINGS.saveToFile();
  return Result::Redraw;
}

void QuickSettings::save() {
  if (!brightnessChanged_ && !warmthChanged_ && !lightChanged_) return;
  if (brightnessChanged_) SETTINGS.frontlightBrightness = Frontlight.brightness();
  if (warmthChanged_) SETTINGS.frontlightWarmth = Frontlight.warmth();
  if (lightChanged_) SETTINGS.frontlightOn = Frontlight.isOn() ? 1 : 0;
  brightnessChanged_ = warmthChanged_ = lightChanged_ = false;
  SETTINGS.saveToFile();
}

void QuickSettings::openScreen(Activity& host, const Result which, GfxRenderer& renderer, MappedInputManager& input,
                               std::function<void()> closed) {
  std::unique_ptr<Activity> screen;
  if (which == Result::Networks) {
    screen = makeUniqueNoThrow<WifiSelectionActivity>(renderer, input);
  } else {
    screen = makeUniqueNoThrow<SettingsActivity>(renderer, input, SettingsSection::Display, SettingsGroup::AutoWarmth);
  }
  if (!screen) {
    LOG_ERR("QSET", "OOM: screen");
    return;
  }
  host.noteStep({screenstate::Step::Kind::Quick, static_cast<int32_t>(which), {}});
  host.startActivityForResult(std::move(screen), [which, closed = std::move(closed)](const ActivityResult& result) {
    // The search alone turns the radio on.
    if (which == Result::Networks && result.isCancelled) wifiswitch::turnOff();
    if (closed) closed();
  });
}
