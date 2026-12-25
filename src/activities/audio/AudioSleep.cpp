#include "AudioSleep.h"

#include <Arduino.h>
#include <Controls.h>
#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <HalFrontlight.h>
#include <HalGPIO.h>
#include <HalPowerManager.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include <atomic>
#include <memory>

#include "AudioArt.h"
#include "AudioUi.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/boot_sleep/SleepActivity.h"
#include "activities/boot_sleep/SleepPage.h"
#include "audio/AudioDevice.h"
#include "audio/AudioLog.h"
#include "audio/AudioPlayer.h"
#include "audio/ListenRules.h"
#include "components/MaskIcon.h"
#include "components/TimerAlert.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"
#include "network/WifiSwitch.h"
#include "timers/Timers.h"
#include "util/KeyRepeat.h"

// The firmware's renderer and input, defined in main.cpp.
extern GfxRenderer renderer;
extern MappedInputManager mappedInputManager;

namespace audiosleep {

namespace {

using audio::rules::SleepFace;
using audio::rules::SleepRedraw;

// A new chapter's or song's redraw waits until no other followed for this long.
constexpr unsigned long ITEM_SETTLE_MS = 700;
// The volume on the bottom line follows the side keys once they have rested this long.
constexpr unsigned long FOOTER_SETTLE_MS = 800;
constexpr uint32_t DOUBLE_PRESS_MS = 450;
constexpr int VOLUME_STEP = 5;

bool activityIn = false;  // the activity below is the one in front
std::atomic<bool> fastRefresh{false};
audioart::Maker covers;
SleepFace shown;
bool shownArt = false;
bool keepsPage = false;  // the screen that was open stays, over a line with the title of the sound
bool forTimer = false;   // no sound: only a timer runs, under the usual sleep screen
std::string pageTitle;   // then the title of what was open

SleepFace faceOf(const audio::NowPlaying& np) {
  SleepFace f;
  f.source = static_cast<uint8_t>(np.source);
  f.playing = np.state == audio::PlayState::Playing;
  f.index = np.index;
  uint32_t h = audio::rules::hashText(np.title);
  for (const char* text : {np.artist, np.album, np.chapter, np.cover.path}) h = audio::rules::hashText(text, h * 31u);
  f.item = h;
  f.volume = np.volume;
  return f;
}

// What the activity stack holds while the screen sleeps: the now-playing screen, no gestures, and the device stays up.
class AudioSleepActivity final : public Activity {
 public:
  AudioSleepActivity(GfxRenderer& r, MappedInputManager& in) : Activity("AudioSleep", r, in) {}
  void onEnter() override {
    Activity::onEnter();
    activityIn = true;
  }
  void onExit() override {
    activityIn = false;
    Activity::onExit();
  }
  bool preventAutoSleep() override { return true; }
  bool handleHomeGesture() override { return true; }
  std::string contentTitle() const override {
    audio::NowPlaying np;
    audio::Player::get().snapshot(np);
    return np.title;
  }

  void render(RenderLock&&) override {
    if (keepsPage) {
      audio::NowPlaying np;
      audio::Player::get().snapshot(np);
      shown = faceOf(np);
      shownArt = true;  // no picture to wait for
      sleeppage::show(renderer, forTimer ? pageTitle : np.title, sleeppage::State::Asleep);
      display.controllerIdle();
      return;
    }
    const int w = renderer.getScreenWidth();
    const int h = renderer.getScreenHeight();
    const auto d = [this](const int px) { return designToLogical(renderer, px); };
    audio::NowPlaying np;
    audio::Player::get().snapshot(np);
    renderer.clearScreen();

    const int side = d(audioart::SLEEP);
    char path[128];
    const auto cover = audioart::find(renderer, np.cover, audioart::SLEEP, covers, path, sizeof(path));
    int y = d(96);
    audioui::drawCover(renderer, Rect((w - side) / 2, y, side, side), cover, path,
                       audioui::placeholderFor(np.source));
    y += side + d(24);
    y = audioui::drawCentred(renderer, UI_12_FONT_ID, np.title, y, d(24), 2, true, Shade::INK);
    y += d(4);
    const bool book = np.source == audio::Source::Book;
    y = audioui::drawCentred(renderer, UI_10_FONT_ID, np.artist, y, d(20), 1, false, Shade::SECONDARY);
    if (book && np.chapter[0])
      audioui::drawCentred(renderer, UI_10_FONT_ID, np.chapter, y, d(20), 1, false, Shade::SECONDARY);

    // Bottom lines: what the keys do, and the state over them.
    char foot[64];
    snprintf(foot, sizeof(foot), tr(STR_AUDIO_VOLUME_PERCENT_FORMAT), np.volume);
    const int line = d(20);
    int fy = h - d(24) - 2 * line;
    fy = audioui::drawCentred(renderer, UI_SMALL_FONT_ID,
                              np.state == audio::PlayState::Playing ? foot : tr(STR_AUDIO_PAUSED_TAG), fy, line, 1,
                              true, Shade::SECONDARY);
    audioui::drawCentred(renderer, UI_SMALL_FONT_ID, tr(STR_AUDIO_PRESS_POWER_TO_WAKE), fy, line, 1, false,
                         Shade::SECONDARY);
    shown = faceOf(np);
    shownArt = cover == Theme::ListRowSpec::Cover::Art;
    renderer.displayBuffer(fastRefresh ? HalDisplay::FAST_REFRESH : HalDisplay::HALF_REFRESH);
    display.controllerIdle();  // the panel is powered down until the next refresh
  }
};

struct State {
  bool active = false;
  bool lightWasOn = false;
  bool fromReader = false;
  bool fromTimeout = false;
  GfxRenderer::Orientation orientation = GfxRenderer::Orientation::Portrait;
  unsigned long lastSoundMs = 0;
  unsigned long lastKeyMs = 0;
  audio::SleepPower power;
  uint32_t pressAtMs = 0;  // a short press waiting to see whether a second one follows (double click = play / pause)
  audio::SleepSideKeys sideKeys;
  KeyRepeat repeats[2];
  int volumeBefore[2] = {0, 0};
  uint32_t seenVersion = 0;
  SleepRedraw due = SleepRedraw::None;
  unsigned long dueSince = 0;
  bool dueSettles = false;
};
State g;

void draw(const bool fast) {
  HalPowerManager::Lock powerLock;  // full speed while drawing
  fastRefresh = fast;
  g.seenVersion = audio::Player::get().version();
  g.due = SleepRedraw::None;
  activityManager.requestUpdateAndWait();
}

// Up (direction 1) or Down (-1): the volume; pressed twice quickly, the next / previous item.
void sideKey(const int button, const KeyRepeat::Step step) {
  audio::Player& player = audio::Player::get();
  const int direction = button == 0 ? 1 : -1;
  const uint32_t now = millis();
  g.lastKeyMs = now;
  switch (g.sideKeys.update(button, step == KeyRepeat::Step::Press, step == KeyRepeat::Step::Repeat, now)) {
    case audio::SleepSideKeys::Action::Volume:
      g.volumeBefore[button] = std::max(0, player.volume());
      player.volumeStep(direction * VOLUME_STEP);
      break;
    case audio::SleepSideKeys::Action::VolumeRepeat:
      player.volumeStep(direction * VOLUME_STEP);
      break;
    case audio::SleepSideKeys::Action::UndoAndSkip:
      player.setVolume(g.volumeBefore[button]);
      player.skip(direction);
      break;
    case audio::SleepSideKeys::Action::None:
      break;
  }
}

void leave() {
  g.active = false;
  g.due = SleepRedraw::None;
  covers.clear();
  RenderLock lock;
  renderer.setOrientation(g.orientation);
}

// Power wakes on a short press (on its release) or a hold. The press that started the sleep counts only once it has
// been let go. With a double click set to Play / pause, a short press waits a moment for a second one.
bool powerWakes(const uint32_t now) {
  const bool down = gpio.isPressed(HalGPIO::BTN_POWER) || mappedInputManager.isPowerHeld();
  const auto event =
      g.power.update(down, gpio.wasReleased(HalGPIO::BTN_POWER), gpio.getPowerButtonHeldTime(), now, 1000);
  if (event == audio::SleepPower::Event::Wake) return true;
  const bool click = event == audio::SleepPower::Event::PlayPause;
  if (SETTINGS.doublePwrBtn != CrossPointSettings::PWR_PLAY_PAUSE) return click;
  if (click) {
    if (g.pressAtMs == 0 || now - g.pressAtMs > DOUBLE_PRESS_MS) {
      g.pressAtMs = now ? now : 1;
      return false;
    }
    g.pressAtMs = 0;
    audio::Player::get().togglePause();
    return false;
  }
  if (g.pressAtMs != 0 && now - g.pressAtMs > DOUBLE_PRESS_MS && !down) {
    g.pressAtMs = 0;
    return true;
  }
  return false;
}

void wake() {
  if (keepsPage) {
    HalPowerManager::Lock powerLock;
    RenderLock lock;
    sleeppage::showState(renderer, sleeppage::State::Loading, /*wait=*/false);
  }
  leave();
  if (g.lightWasOn) Frontlight.setOn(true);
  // This press must not run the Power button's own action (sleep) now or on its release.
  mappedInputManager.consumePowerGesture();
  mappedInputManager.beginPowerInput(true, mappedInputManager.isPowerHeld());
  powerManager.setPowerSaving(false);
  if (activityManager.restoreScreens()) return;
  if (g.fromReader && !APP_STATE.openEpubPath.empty()) {
    activityManager.goToReader(APP_STATE.openEpubPath);
  } else if (audio::Player::get().active() && (APP_STATE.lastContent == CrossPointState::Content::Audio)) {
    activityManager.goToAudio();
  } else {
    activityManager.goHome();
  }
}

// Works out what has to be drawn again, and draws it once it has settled.
void follow(const uint32_t now) {
  audio::Player& player = audio::Player::get();
  if (player.version() != g.seenVersion) {
    audio::NowPlaying np;
    player.snapshot(np);
    g.seenVersion = np.version;
    const SleepFace face = faceOf(np);
    const SleepRedraw r = audio::rules::sleepRedraw(shown, face);
    if (r == SleepRedraw::Whole) g.dueSettles = face.item != shown.item || face.index != shown.index;
    if (r == SleepRedraw::Whole || r == SleepRedraw::None || g.due != SleepRedraw::Whole) g.due = r;
    g.dueSince = now;
  }
  if (g.due != SleepRedraw::None) {
    const bool settling = (g.due == SleepRedraw::Whole && g.dueSettles && now - g.dueSince < ITEM_SETTLE_MS) ||
                          (g.due == SleepRedraw::Footer && now - g.lastKeyMs < FOOTER_SETTLE_MS);
    if (!settling) draw(g.due != SleepRedraw::Whole);
  } else if (covers.step() && !shownArt) {
    draw(false);
  }
}

}  // namespace

// Not while a screen uses Wi-Fi: the Wi-Fi screens restart the device as they close, which the swap to the sleep screen would set
// off; that sleep stays the full one.
bool wanted() {
  // Also with Wi-Fi: after that restart the timer still runs, but nothing could end the full sleep for it.
  if (timers::keepsAwake()) return true;
  return audio::deviceSupported() && audio::Player::get().playing() &&
         !wifiswitch::isOn();
}

bool fromTimeout() { return g.fromTimeout; }

bool active() { return g.active; }

void enter(const bool fromTimeout) {
  forTimer = !audio::Player::get().playing();
  keepsPage = sleeppage::wanted(fromTimeout);
  std::unique_ptr<Activity> screen;
  if (forTimer && !keepsPage) {
    screen = makeUniqueNoThrow<SleepActivity>(renderer, mappedInputManager, activityManager.contentTitle(), fromTimeout);
  } else {
    screen = makeUniqueNoThrow<AudioSleepActivity>(renderer, mappedInputManager);
  }
  if (!screen) {
    LOG_ERR("AUDIO", "OOM: audio sleep screen");
    return;
  }
  audio::Player& player = audio::Player::get();
  player.saveNow();
  g = State{};
  g.fromTimeout = fromTimeout;
  player.takeSleepRequest();  // a sleep timer that ran out earlier, while the screen was awake, is not this one
  g.fromReader = activityManager.isReaderActivity();
  APP_STATE.lastSleepFromReader = g.fromReader;
  APP_STATE.saveToFile();
  g.lightWasOn = Frontlight.isOn();
  Frontlight.setOn(false);
  {
    RenderLock lock;
    g.orientation = renderer.getOrientation();
  }
  pageTitle = activityManager.contentTitle();
  timeralert::hide(renderer);
  activityManager.keepScreens();
  // The screen that was open goes (it saves as on any exit); the now-playing one holds its place.
  activityManager.replaceActivity(std::move(screen));
  activityManager.loop();
  {
    RenderLock lock;
    renderer.setOrientation(keepsPage ? g.orientation : GfxRenderer::Orientation::Portrait);
  }
  g.power.begin();
  g.sideKeys.begin();
  g.active = true;
  g.lastSoundMs = millis();
  if (forTimer && !keepsPage) {
    activityIn = true;  // it drew as it opened
    display.controllerIdle();
  } else {
    draw(false);
  }
}

Pass loop() {
  if (!g.active) return Pass::Off;
  audio::Player& player = audio::Player::get();
  // The screen change enter() asked for can be put off (the page turner's radio going down first): it runs here.
  if (!activityIn) activityManager.loop();
  const uint32_t now = millis();

  if (timers::ringing()) {
    wake();
    return Pass::Woke;
  }

  using B = MappedInputManager::Button;
  const B buttons[2] = {B::Up, B::Down};
  const bool both = mappedInputManager.isPressed(B::Up) && mappedInputManager.isPressed(B::Down);
  for (int i = 0; i < 2; i++) {
    if (both || forTimer) {
      g.repeats[i].cancel();
      continue;
    }
    const KeyRepeat::Step step =
        g.repeats[i].update(mappedInputManager.wasPressed(buttons[i]), mappedInputManager.isPressed(buttons[i]), now);
    if (step != KeyRepeat::Step::None) sideKey(i, step);
  }

  if (powerWakes(now)) {
    wake();
    return Pass::Woke;  // the screen change runs on the next pass
  }

  // The full sleep: the sleep timer ran out, or nothing played for a while.
  if (player.playing() || timers::keepsAwake()) g.lastSoundMs = now;
  if (audio::rules::screenSleepEnds(player.playing(), now - g.lastSoundMs, player.takeSleepRequest() && !timers::keepsAwake())) {
    leave();
    return Pass::FullSleep;
  }

  if (!forTimer) follow(now);

  // The CPU runs at full speed only while sound plays; the loop polls less often when quiet.
  powerManager.setPowerSaving(!player.playing());
  delay(player.playing() ? 20 : 50);
  return Pass::Asleep;
}

}  // namespace audiosleep

