#include "QuickSettings.h"

#include <BoardConfig.h>
#include <GfxRenderer.h>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "components/DragLine.h"
#include "components/InputFeedback.h"
#include "components/RadioUse.h"
#include "components/UITheme.h"
#include "util/AutoWarmth.h"

namespace {
bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}
}  // namespace

Theme::ControlCenterSpec QuickSettings::parts(const int menuTop, const bool cool, const bool warm,
                                               const bool radio) {
  Theme::ControlCenterSpec spec;
  spec.top = menuTop;
  spec.switches = true;
  spec.slider[HalFrontlight::COOL] = cool;
  spec.slider[HalFrontlight::WARM] = warm;
  spec.radio = radio;
  if (menuTop < 0) spec.tileCount = Theme::CC_TILES;
  return spec;
}

Theme::ControlCenterSpec QuickSettings::partsNow(const GfxRenderer& renderer, const int menuTop, const int menuRoom) {
  auto spec = parts(menuTop, Frontlight.isToneOn(HalFrontlight::COOL),
                    Frontlight.isToneOn(HalFrontlight::WARM) && !Frontlight.isLinked(),
                    radiouse::current().kind != radiouse::Kind::None);
  if (menuTop >= 0 && spec.radio) {
    Theme::ControlCenterLayout layout;
    GUI.layoutControlCenter(renderer, spec, layout);
    spec.radio = layout.bottom - menuTop <= menuRoom;
  }
  return spec;
}

int QuickSettings::bottom(const GfxRenderer& renderer) {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, partsNow(renderer, -1, 0), layout);
  return layout.bottom;
}

int QuickSettings::bottom(const GfxRenderer& renderer, const bool full) {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, parts(-1, full, full, full), layout);
  return layout.bottom;
}

int QuickSettings::menuHeight(const GfxRenderer& renderer, const int room) {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, partsNow(renderer, 0, room), layout);
  return layout.bottom;
}

int QuickSettings::menuMaxHeight(const GfxRenderer& renderer) {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer, parts(0, true, true, false), layout);
  return layout.bottom;
}

Theme::ControlCenterLayout QuickSettings::shown() const {
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer_,
                          parts(menuTop_, sliderShown_[HalFrontlight::COOL], sliderShown_[HalFrontlight::WARM],
                                radioShown_ != radiouse::Kind::None),
                          layout);
  return layout;
}

void QuickSettings::draw() {
  auto what = partsNow(renderer_, menuTop_, menuRoom_);
  const radiouse::Use use = radiouse::current();
  Theme::ControlCenterLayout layout;
  GUI.layoutControlCenter(renderer_, what, layout);
  Theme::ControlCenterState state;
  for (int i = 0; i < TONES; ++i) {
    sliderShown_[i] = what.slider[i];
    state.on[i] = Frontlight.isToneOn(static_cast<Tone>(i));
    state.percent[i] = Frontlight.tones().level(static_cast<Tone>(i));
  }
  state.linked = Frontlight.isLinked();
  radioShown_ = what.radio ? use.kind : radiouse::Kind::None;
  state.radio = use;
  state.tileOn[Theme::CC_TILE_INVERTED] = SETTINGS.screenInverted != 0;
  GUI.drawControlCenter(renderer_, what, layout, state);
  inputfeedback::target(renderer_, layout.bulb);
  inputfeedback::target(renderer_, layout.link);
  for (int i = 0; i < TONES; ++i) {
    inputfeedback::target(renderer_, layout.toggle[i]);
    if (!what.slider[i]) continue;
    inputfeedback::target(renderer_, layout.minus[i]);
    inputfeedback::target(renderer_, layout.plus[i]);
  }
  if (what.radio) inputfeedback::target(renderer_, layout.radioOff);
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

QuickSettings::QuickSettings(GfxRenderer& renderer)
    : renderer_(renderer), radioVersion_(radiouse::refresh(/*force=*/true)) {}

QuickSettings::~QuickSettings() {
  save();
}

QuickSettings::Result QuickSettings::handleInput(const MappedInputManager& input) {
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
  if (input.wasScreenTapped(x, y)) return tapped(x, y);
  const uint32_t version = radiouse::refresh();
  if (version == radioVersion_) return Result::None;
  radioVersion_ = version;
  return Result::Redraw;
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
  if (contains(layout.radioOff, x, y)) {
    inputfeedback::show(renderer_, layout.radioOff);
    haptic_feedback::touchAction();
    radiouse::end(radioShown_);
    radioVersion_ = radiouse::refresh(/*force=*/true);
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
  if (tile == Theme::CC_TILE_INVERTED) {
    SETTINGS.screenInverted = SETTINGS.screenInverted ? 0 : 1;
    // Every pixel changes: the clean waveform leaves no ghost of the old colors.
    renderer_.promoteNextRefresh(HalDisplay::HALF_REFRESH);
    SETTINGS.saveToFile();
  }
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
