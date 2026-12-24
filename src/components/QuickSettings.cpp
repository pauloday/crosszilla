#include "QuickSettings.h"

#include <BlePageTurner.h>
#include <BoardConfig.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/DragLine.h"
#include "components/InputFeedback.h"
#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "network/WifiSwitch.h"
#include "util/AutoWarmth.h"

namespace {
bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}
}  // namespace

Theme::ControlCenterSpec QuickSettings::parts(const int menuTop, const bool cool, const bool warm) {
  Theme::ControlCenterSpec spec;
  spec.top = menuTop;
  spec.switches = true;
  spec.slider[HalFrontlight::COOL] = cool;
  spec.slider[HalFrontlight::WARM] = warm;
  if (menuTop < 0) {
    spec.tileCount = bleturner::status().compiledIn ? Theme::CC_TILES : Theme::CC_TILES - 1;
  }
  return spec;
}

Theme::ControlCenterSpec QuickSettings::partsNow(const int menuTop) {
  return parts(menuTop, Frontlight.isToneOn(HalFrontlight::COOL),
               Frontlight.isToneOn(HalFrontlight::WARM) && !Frontlight.isLinked());
}

int QuickSettings::bottom(const GfxRenderer& renderer) {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, partsNow(-1), layout);
  return layout.bottom;
}

int QuickSettings::bottom(const GfxRenderer& renderer, const bool lightsOn) {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, parts(-1, lightsOn, lightsOn), layout);
  return layout.bottom;
}

int QuickSettings::menuHeight(const GfxRenderer& renderer) {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, partsNow(0), layout);
  return layout.bottom;
}

int QuickSettings::menuMaxHeight(const GfxRenderer& renderer) {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, parts(0, true, true), layout);
  return layout.bottom;
}

Theme::ControlCenterLayout QuickSettings::shown() const {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer_,
                          parts(menuTop_, sliderShown_[HalFrontlight::COOL], sliderShown_[HalFrontlight::WARM]), layout);
  return layout;
}

void QuickSettings::draw() {
  const auto what = partsNow(menuTop_);
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer_, what, layout);
  Theme::ControlCenterState state;
  for (int i = 0; i < TONES; ++i) {
    sliderShown_[i] = what.slider[i];
    state.on[i] = Frontlight.isToneOn(static_cast<Tone>(i));
    state.percent[i] = Frontlight.tones().level(static_cast<Tone>(i));
  }
  state.linked = Frontlight.isLinked();
  state.tileOn[Theme::CC_TILE_WIFI] = wifiswitch::isOn();
  state.tileOn[Theme::CC_TILE_INVERTED] = SETTINGS.screenInverted != 0;
  state.tileOn[Theme::CC_TILE_BLUETOOTH] = SETTINGS.ble.enabled != 0;
  GUI.drawControlCenter(renderer_, what, layout, state);
  inputfeedback::target(renderer_, layout.bulb);
  inputfeedback::target(renderer_, layout.link);
  for (int i = 0; i < TONES; ++i) {
    inputfeedback::target(renderer_, layout.toggle[i]);
    if (!what.slider[i]) continue;
    inputfeedback::target(renderer_, layout.minus[i]);
    inputfeedback::target(renderer_, layout.plus[i]);
  }
  for (int i = 0; i < what.tileCount; ++i) {
    inputfeedback::target(renderer_, layout.tile[i]);
  }
}

void QuickSettings::setPercent(const int tone, const int percent) {
  Frontlight.setPercent(static_cast<Tone>(tone), percent);
  autowarmth::pause();
  tonesChanged_ = true;
}

void QuickSettings::stepBrightness(const int delta) {
  if (!Frontlight.present()) return;
  if (!Frontlight.isOn()) toggleLight();
  for (int i = 0; i < TONES; ++i) {
    const auto tone = static_cast<Tone>(i);
    if (!Frontlight.isToneOn(tone)) continue;
    Frontlight.setPercent(tone, Frontlight.tones().level(tone) + delta);
    if (Frontlight.isLinked()) break;  // that was both
  }
  tonesChanged_ = true;
}

void QuickSettings::toggleLight() {
  if (!Frontlight.present()) return;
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
    const Theme::ControlCenterLayout layout = shown();
    const Rect& track = layout.track[dragging_];
    if (input.isScreenTouchHeld(x, y)) {
      // The light follows the finger; the slider is drawn once, when it lifts.
      if (track.width > 0) setPercent(dragging_, ((x - track.x) * 100 + track.width / 2) / track.width);
      dragline::moveTo(Frontlight.tones().level(static_cast<Tone>(dragging_)) * 10);
      return Result::Used;
    }
    dragging_ = -1;
    return Result::Redraw;
  }
  if (input.wasScreenTouchPressed(x, y)) {
    const Theme::ControlCenterLayout layout = shown();
    for (int i = 0; i < TONES; ++i) {
      if (!contains(layout.track[i], x, y)) continue;
      dragging_ = i;
      const Rect& track = layout.track[i];
      dragline::begin(renderer_, themeSliderTrack(renderer_, track),
                      Frontlight.tones().level(static_cast<Tone>(i)) * 10);
      setPercent(i, ((x - track.x) * 100 + track.width / 2) / track.width);
      return Result::Used;
    }
    return Result::None;
  }
  return input.wasScreenTapped(x, y) ? tapped(x, y) : Result::None;
}

QuickSettings::Result QuickSettings::tapped(const int x, const int y) {
  const Theme::ControlCenterLayout layout = shown();
  if (y >= layout.bottom) return Result::None;
  if (contains(layout.bulb, x, y)) {
    inputfeedback::show(renderer_, layout.bulb);
    haptic_feedback::touchAction();
    if (Frontlight.isOn()) {
      toggleLight();
    } else {
      Frontlight.link(true);
      autowarmth::pause();
      tonesChanged_ = lightChanged_ = true;
    }
    return Result::Redraw;
  }
  if (contains(layout.link, x, y)) {
    inputfeedback::show(renderer_, layout.link);
    haptic_feedback::touchAction();
    Frontlight.link(!Frontlight.isLinked());
    autowarmth::pause();
    tonesChanged_ = lightChanged_ = true;
    return Result::Redraw;
  }
  for (int i = 0; i < TONES; ++i) {
    if (contains(layout.toggle[i], x, y)) {
      inputfeedback::show(renderer_, layout.toggle[i]);
      haptic_feedback::touchAction();
      Frontlight.toggleTone(static_cast<Tone>(i));
      autowarmth::pause();
      tonesChanged_ = lightChanged_ = true;
      return Result::Redraw;
    }
    const int step = contains(layout.minus[i], x, y) ? -1 : contains(layout.plus[i], x, y) ? 1 : 0;
    if (step == 0) continue;
    inputfeedback::show(renderer_, step < 0 ? layout.minus[i] : layout.plus[i]);
    haptic_feedback::touchAction();
    setPercent(i, Frontlight.tones().level(static_cast<Tone>(i)) + step);
    return Result::Redraw;
  }
  for (int i = 0; i < Theme::CC_TILES; ++i) {
    if (!contains(layout.tile[i], x, y)) continue;
    inputfeedback::show(renderer_, layout.tile[i]);
    return runTile(i);
  }
  return Result::None;
}

QuickSettings::Result QuickSettings::runTile(const int tile) {
  haptic_feedback::touchAction();
  switch (tile) {
    case Theme::CC_TILE_WIFI:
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
    case Theme::CC_TILE_INVERTED:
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
  if (!tonesChanged_ && !lightChanged_) return;
  if (tonesChanged_) {
    const auto& tones = Frontlight.tones();
    SETTINGS.frontlightCool = tones.percent[HalFrontlight::COOL];
    SETTINGS.frontlightWarm = tones.percent[HalFrontlight::WARM];
    SETTINGS.frontlightCoolOn = tones.on[HalFrontlight::COOL] ? 1 : 0;
    SETTINGS.frontlightWarmOn = tones.on[HalFrontlight::WARM] ? 1 : 0;
    SETTINGS.frontlightLinked = tones.linked ? 1 : 0;
    SETTINGS.frontlightLinkedPercent = tones.linkedPercent;
  }
  if (lightChanged_) SETTINGS.frontlightOn = Frontlight.isOn() ? 1 : 0;
  tonesChanged_ = lightChanged_ = false;
  SETTINGS.saveToFile();
}

void QuickSettings::openScreen(Activity& host, const Result which, GfxRenderer& renderer, MappedInputManager& input,
                               std::function<void()> closed) {
  auto screen = makeUniqueNoThrow<WifiSelectionActivity>(renderer, input);
  if (!screen) {
    LOG_ERR("QSET", "OOM: screen");
    return;
  }
  host.noteStep({screenstate::Step::Kind::Quick, static_cast<int32_t>(which), {}});
  host.startActivityForResult(std::move(screen), [closed = std::move(closed)](const ActivityResult& result) {
    // The search alone turns the radio on.
    if (result.isCancelled) wifiswitch::turnOff();
    if (closed) closed();
  });
}
