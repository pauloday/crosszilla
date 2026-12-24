#include <Arduino.h>
#include <BlePageTurner.h>
#include <BoardConfig.h>
#include <Epub.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <HalFrontlight.h>
#include <HalGPIO.h>
#include <HalMemory.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <HalSystem.h>
#include <HalTiltSensor.h>
#include <I18n.h>
#include <Logging.h>
#include <SPI.h>
#include <TrustedTime.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_wifi.h>
#include <time.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdarg>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "KOReaderCredentialStore.h"
#include "LcpPassphraseStore.h"
#include "MappedInputManager.h"
#include "OpdsServerStore.h"
#include "OpdsTokenStore.h"
#include "ReadStateStore.h"
#include "RecentBooksStore.h"
#include "SdCardFontSystem.h"
#include "WifiCredentialStore.h"
#include "activities/Activity.h"
#include "activities/ActivityManager.h"
#include "activities/audio/AudioService.h"
#include "activities/audio/AudioSleep.h"
#include "activities/boot_sleep/SleepPage.h"
#include "activities/settings/SdFirmwareUpdateActivity.h"
#ifndef SIMULATOR
#include "btaudio/BluetoothRadio.h"
#endif
#include "audio/AudioPlayer.h"
#ifndef SIMULATOR
#include <HalWiredAudioPort.h>
#endif
#include "components/StatusLine.h"
#include "components/UITheme.h"
#include "components/icons/hiResIcons.h"
#include "UiFontIds.h"
#include "fontIds.h"
#include "network/CrossPointWebServer.h"
#include "platform/S31TlsMemory.h"
#include "platform/UsbSerialJtagHandoff.h"
#include "sync/SyncEngine.h"
#include "util/AutoWarmth.h"
#include "util/BackgroundService.h"
#include "util/ButtonNavigator.h"
#include "util/PluginEvents.h"
#include "util/ScreenInsets.h"
#include "util/ScreenshotUtil.h"
#include "util/TaskWatchdog.h"
#include "util/Timezones.h"

// Rendering (incl. FreeType TTF rasterization) runs on the Arduino loop task.
// The default 8 KB stack overflows inside FreeType's FT_Open_Face / variable-font
// parsing. This runtime override applies even with the prebuilt (dio_opi) core,
// where CONFIG_ARDUINO_LOOP_STACK_SIZE from sdkconfig is baked in and ignored.
// Vector-font boards only: without TTF the stock loop stack has always sufficed,
// and non-PSRAM boards need the 16KB back in DRAM.
SET_LOOP_TASK_STACK_SIZE(24 * 1024)

GfxRenderer renderer(display);
MappedInputManager mappedInputManager(gpio, renderer);
ActivityManager activityManager(renderer, mappedInputManager);
SdCardFontSystem sdFontSystem;
FontCacheManager fontCacheManager(renderer.getFontMap(), renderer.getSdCardFonts(), renderer.getTtfFonts());
static unsigned long allowSleepAt = 0;

// Debug hook: CMD:WIFI:<ssid>:<password> over serial joins WiFi and starts
// the web server directly, bypassing on-device button navigation. Useful for
// exercising the web server (e.g. reproducing network-related bugs) without
// physical access to the device.
static bool debugWifiConnecting = false;
static unsigned long debugWifiStartedAt = 0;
// A join that has not finished by then is a bad network or credentials; the
// hook gives up so the device can return to its normal sleep behavior.
static constexpr unsigned long kWifiDebugConnectTimeoutMs = 30000;
static std::unique_ptr<CrossPointWebServer> debugWebServer;

// Definitions for SilentRestart.h. RTC_NOINIT survives ESP.restart() but not power loss.
RTC_NOINIT_ATTR uint32_t silentRebootMagic;
RTC_NOINIT_ATTR uint32_t silentRebootTarget;
RTC_NOINIT_ATTR uint32_t silentRebootPayload;
constexpr uint32_t SILENT_REBOOT_MAGIC = 0xC1EAB007;
constexpr uint32_t SILENT_REBOOT_TARGET_HOME = 0;
constexpr uint32_t SILENT_REBOOT_TARGET_READER = 1;
constexpr uint32_t SILENT_REBOOT_TARGET_SETTINGS = 2;
constexpr uint32_t SILENT_REBOOT_TARGET_SETTINGS_LIST = 4;
constexpr uint32_t SILENT_REBOOT_TARGET_USB_DRIVE = 5;
constexpr uint32_t SILENT_REBOOT_TARGET_AUDIO = 6;
constexpr uint32_t SILENT_REBOOT_TARGET_PLACE = 7;  // plus a navstrip::Place
constexpr uint32_t SILENT_REBOOT_TARGET_MAX = SILENT_REBOOT_TARGET_PLACE + navstrip::COUNT - 1;
constexpr uint32_t SILENT_REBOOT_LIGHT_ON = 1U << 0;
constexpr uint32_t SILENT_REBOOT_SUPPRESS_POWER = 1U << 1;

// How the device is coming back to life, resolved once at boot. Both resume
// flows suppress the splash and leave the panel holding its pre-boot frame; a
// plain boot shows the splash. See setup() for the resolution.
enum class BootResume : uint8_t {
  Splash,          // cold boot, flash, panic, or plain reboot
  Silent,          // heap-defrag ESP.restart() (RTC flag; lost on power loss)
  SplashlessWake,  // wake from deep sleep with the splash suppressed by the SD flag
};

// Latched true once enterDeepSleep() commits to sleeping, before it tears down
// the current activity. WiFi activities call silentRestart() in onExit() to
// clear heap fragmentation on the way out, but deep sleep is a full chip reset
// on wake and already clears the heap, so rebooting here would just power the
// device back up against the user's sleep gesture. Never cleared:
// startDeepSleep() does not return, so a set latch only ends at the wakeup reset.
static bool deepSleepInProgress = false;
static unsigned long lastInputTime = 0;

// Screens that block auto-sleep can hold one static image for as long as they
// run. Once input stops, power the panel down as sleep does; the next paint wakes it.
static void idleDisplayWhileAwake() {
  if (!activityManager.preventAutoSleep() || millis() - lastInputTime < 30000) return;
  RenderLock lock(RenderLock::Mode::Try);
  if (lock.ownsLock()) display.controllerIdle();
}

static navstrip::Place silentRestartPlace = navstrip::NOWHERE;

void setSilentRestartPlace(const navstrip::Place place) { silentRestartPlace = place; }

// A silent restart is internal maintenance, so the light must come back exactly
// as the user left it. SETTINGS.frontlightOn is the saved preference and
// legitimately diverges from the live state (a wake with Restore Light on Wake
// off leaves the light off while the saved "was on" preference is kept), so
// carry the live state across the reboot instead of re-deriving it from
// settings. Cleared with the magic in setup().
static void armSilentReboot(const uint32_t target) {
  silentRebootTarget = silentRestartPlace == navstrip::NOWHERE
                           ? target
                           : SILENT_REBOOT_TARGET_PLACE + static_cast<uint32_t>(silentRestartPlace);
  silentRebootPayload = Frontlight.isOn() ? SILENT_REBOOT_LIGHT_ON : 0;
  if (mappedInputManager.suppressPowerAfterRestart()) silentRebootPayload |= SILENT_REBOOT_SUPPRESS_POWER;
  silentRebootMagic = SILENT_REBOOT_MAGIC;
}

// The panel keeps the old screen until the restarted firmware paints (~2-3 s): a status line says
// a tap now will not land.
static void showRestartNote() {
  statusline::show(renderer, tr(STR_STATUS_ONE_MOMENT), statusline::Tone::Working,
                   activityManager.isReaderActivity() ? statusline::Where::Reader : statusline::Where::Header);
}

// Returns instead of rebooting when sleep supersedes the reboot; callers keep
// running in that case.
static void silentRestartTo(const uint32_t target, const char* targetName) {
  if (deepSleepInProgress) return;  // sleeping supersedes the heap-defrag reboot
  background::shutdown();
  armSilentReboot(target);
  LOG_DBG("MAIN", "Silent restart (target=%s)", targetName);
  // E-ink retains the previous frame until the target's first paint lands
  // (~2-3s). Without an overlay, users don't see the reboot and fire input
  // through to the new activity. On Home, Select on the default
  // selectorIndex=0 opens the most-recent book, looking like a trampoline back
  // to the reader they just exited.
  showRestartNote();
  delay(50);
  ESP.restart();
}

void silentRestart() { silentRestartTo(SILENT_REBOOT_TARGET_HOME, "home"); }

void silentRestartToReader() { silentRestartTo(SILENT_REBOOT_TARGET_READER, "reader"); }

void silentRestartToSettings() { silentRestartTo(SILENT_REBOOT_TARGET_SETTINGS, "settings"); }

void silentRestartToSettingsList() { silentRestartTo(SILENT_REBOOT_TARGET_SETTINGS_LIST, "settings-list"); }

void silentRestartToUsbDrive() { silentRestartTo(SILENT_REBOOT_TARGET_USB_DRIVE, "usb-drive"); }

void silentRestartToAudio() { silentRestartTo(SILENT_REBOOT_TARGET_AUDIO, "audio"); }

void restartToHomeAfterStorageHandoff(const bool showNote) {
  if (deepSleepInProgress) return;  // sleeping supersedes the storage handoff reboot
  armSilentReboot(SILENT_REBOOT_TARGET_HOME);
  LOG_DBG("MAIN", "Restart after storage handoff (target=home)");
  if (showNote) showRestartNote();
  delay(50);
  handoffUsbOtgToSerialJtag();
  ESP.restart();
}

void toggleFrontlight() {
  if (!Frontlight.present()) return;
  const bool lightOn = !Frontlight.isOn();
  Frontlight.setOn(lightOn);
  SETTINGS.frontlightOn = lightOn ? 1 : 0;
  SETTINGS.saveToFile();
  LOG_INF("LIGHT", "Frontlight toggled %s", lightOn ? "on" : "off");
}

// Bluetooth page turner (lib/BlePageTurner): what the module may ask of this firmware. The module
// owns the radio; loop() tells it what is on screen, and the screen changes and sleep ask it to stop.
namespace pageturner {
std::atomic<bool> holdsCpu{false};

bleturner::Heap heap() {
  const auto h = HalMemory::getInternalHeap();
  return {h.freeBytes, h.largestBlockBytes};
}

// Runs on the radio's start task. Only TRIES the render lock: the render task can hold it through a
// chapter build that is waiting for this very radio.
bool releaseCaches() {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return false;
  fontCacheManager.releaseSdFontCaches();
  return true;
}

bool deliver(const bleturner::Action action) {
  switch (action) {
    case bleturner::Action::NextPage:
      return activityManager.remoteTurn(true, false);
    case bleturner::Action::PrevPage:
      return activityManager.remoteTurn(false, false);
    case bleturner::Action::NextChapter:
      return activityManager.remoteTurn(true, true);
    case bleturner::Action::PrevChapter:
      return activityManager.remoteTurn(false, true);
    case bleturner::Action::Confirm:
      return activityManager.remoteClick(RemoteButton::Confirm);
    case bleturner::Action::Back:
      return activityManager.remoteClick(RemoteButton::Back);
    case bleturner::Action::ReaderMenu:
      return activityManager.remoteShortcut(true);
    case bleturner::Action::SaveQuote:
      return activityManager.remoteShortcut(false);
    case bleturner::Action::None:
      return false;
  }
  return false;
}

bool yieldForRadio() { return true; }        // the reader keeps no parser alive between pages
bool fileTransferActive() { return false; }  // file transfer is a screen of its own: the radio is off there
void restartIntoBook() { silentRestartToReader(); }

// The radio needs a steady clock while it is up or changing state.
void holdFullSpeed(const bool hold) {
  holdsCpu.store(hold);
  if (hold) powerManager.setPowerSaving(false);
}

void log(const bool error, const char* format, va_list args) {
#ifdef ENABLE_SERIAL_LOG
  if (!error && LOG_LEVEL < 1) return;
  char line[160];
  vsnprintf(line, sizeof(line), format, args);
  logPrintf(error ? "ERR" : "INF", "BLE", "%s", line);
#else
  (void)error;
  (void)format;
  (void)args;
#endif
}

const bleturner::Host host{heap,          releaseCaches, deliver, yieldForRadio, fileTransferActive, restartIntoBook,
                           holdFullSpeed, log,           nullptr};
}  // namespace pageturner

// Set while a sleep is in progress once its WiFi join has failed.
static bool sleepJoinFailed = false;

// The saved networks to try at sleep, best first, at most two. One saved
// network is tried directly. With several, a scan finds which are in range:
// the last-used one comes first, then the strongest. The scan costs a few
// seconds but avoids waiting out the join deadline on a network that is not there.
static std::vector<WifiCredential> pickSleepNetworks() {
  std::vector<WifiCredential> picked;
  if (WIFI_STORE.getCredentialCount() <= 1) {
    if (auto only = WIFI_STORE.getCredentialAt(0)) picked.push_back(std::move(*only));
    return picked;
  }
  const std::string last = WIFI_STORE.getLastConnectedSsid();
  std::vector<std::pair<int32_t, WifiCredential>> inRange;
  const int16_t found = WiFi.scanNetworks();
  for (int16_t i = 0; i < found; i++) {
    auto cred = WIFI_STORE.findCredential(WiFi.SSID(i).c_str());
    if (!cred) continue;
    // A network can be listed once per access point; keep its strongest entry.
    const int32_t rssi = cred->ssid == last ? INT32_MAX : WiFi.RSSI(i);
    const auto same = std::find_if(inRange.begin(), inRange.end(),
                                   [&](const auto& entry) { return entry.second.ssid == cred->ssid; });
    if (same == inRange.end()) {
      inRange.emplace_back(rssi, std::move(*cred));
    } else if (rssi > same->first) {
      same->first = rssi;
    }
  }
  WiFi.scanDelete();
  for (size_t i = 0; i < inRange.size() && i < 2; i++) {
    const auto best = std::max_element(inRange.begin(), inRange.end(),
                                       [](const auto& a, const auto& b) { return a.first < b.first; });
    picked.push_back(std::move(best->second));
    best->first = INT32_MIN;  // taken
  }
  return picked;
}

// Joins a saved network for work done on the way into sleep.
// Bounded by a 10-second deadline per network, two networks at most, and
// skipped below 20% battery; every reason
// for not connecting is logged, because sleep itself never reports a failure.
static bool joinWifiForSleep() {
  if (WiFi.status() == WL_CONNECTED) return true;
  // Plugin delivery and book sync both call this; a failed join is not repeated in the same sleep.
  if (sleepJoinFailed) return false;
  sleepJoinFailed = true;
  // A failed reading is not a low battery: only a known low level skips the join.
  uint16_t battery = 0;
  if (!powerManager.readBatteryPercentage(battery)) {
    LOG_INF("SLP", "Battery level unreadable; joining WiFi anyway");
  } else if (battery < 20) {
    LOG_INF("SLP", "Sleep WiFi join skipped: battery %u%% is below 20%%", battery);
    return false;
  }
  // Sleep can be the first WiFi use since boot or deep-sleep wake.
  WIFI_STORE.loadFromFile();
  WiFi.mode(WIFI_STA);
  const std::vector<WifiCredential> networks = pickSleepNetworks();
  if (networks.empty()) {
    LOG_INF("SLP", "Sleep WiFi join skipped: no saved network in range");
    return false;
  }
  // A network can be in range and still refuse the join (changed password, weak
  // signal), so a second saved network gets one attempt.
  // Same preparation as the WiFi screen's connect: no SDK-stored network, a
  // clean station state after the scan, and the strongest access point of a
  // network that has several.
  WiFi.persistent(false);
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
  for (const WifiCredential& network : networks) {
    LOG_INF("SLP", "Joining %s", network.ssid.c_str());
    WiFi.disconnect(true, true);
    delay(100);
    WiFi.begin(network.ssid.c_str(), network.password.c_str());
    const unsigned long joinDeadline = millis() + 10000;
    while (WiFi.status() != WL_CONNECTED && millis() < joinDeadline) {
      delay(100);
    }
    if (WiFi.status() == WL_CONNECTED) break;
    LOG_INF("SLP", "Join of %s timed out (status %d)", network.ssid.c_str(), static_cast<int>(WiFi.status()));
  }
  if (WiFi.status() != WL_CONNECTED) return false;
  // Modem sleep can stall requests for seconds; the radio is torn down right after this work.
  WiFi.setSleep(false);
  trustedtime::startSync();  // snap the clock floor while the network is up
  sleepJoinFailed = false;
  return true;
}

constexpr pluginevents::DrainLimits SLEEP_DRAIN_LIMITS{4, 15000};

// Queues sleep.enter while the activity that is going to sleep still exists.
static void queueSleepPluginEvents() {
  // Activity-owned state must be queued before sleep.enter. The hook is
  // idempotent with ordinary activity teardown.
  activityManager.prepareForSleep();

  // Sleeping straight out of a book is the common flow: carry the book and
  // progress on sleep.enter itself, while the reader still exists to report them.
  pluginevents::Var vars[3];
  size_t varCount = 0;
  char percent[8];
  char endPercent[8];
  const ScreenshotInfo info = activityManager.getScreenshotInfo();
  if (info.readerType != ScreenshotInfo::ReaderType::None && !APP_STATE.openEpubPath.empty()) {
    snprintf(percent, sizeof(percent), "%d", info.progressPercent);
    snprintf(endPercent, sizeof(endPercent), "%d", info.endProgressPercent);
    vars[varCount++] = {"book", APP_STATE.openEpubPath.c_str()};
    vars[varCount++] = {"percent", percent};
    vars[varCount++] = {"end_percent", endPercent};
  }
  pluginevents::emit(pluginevents::Event::SleepEnter, vars, varCount);
}

// Delivers queued plugin events after the sleep screen is up, with nothing
// drawn: the device already looks asleep. An image a plugin fetches here shows
// on the next sleep. The connect path is bounded (join deadline + drain event
// budget) and skipped on low battery; a failed join or delivery leaves the
// events queued for the next drain (at-least-once). reader.exit, queued while
// the sleep screen replaced the reader, rides along.
static void deliverSleepPluginEvents(const bool allowNetwork) {
  if (!allowNetwork) {
    LOG_INF("SLP", "Sleep events not delivered: network not allowed");
    return;
  }
  if (WiFi.status() == WL_CONNECTED) {
    pluginevents::drain(nullptr, 4, SLEEP_DRAIN_LIMITS);
    return;
  }
  // Any connect-flagged queued event justifies the join, not only
  // sleep.enter: reader.session is queued while reading and delivered on this
  // same sleep, and a progress-sync plugin usually subscribes to it alone.
  if (!pluginevents::wantsConnectAny()) {
    LOG_INF("SLP", "Sleep events not delivered: no queued event asks for a connection");
    return;
  }
  if (joinWifiForSleep()) pluginevents::drain(nullptr, 4, SLEEP_DRAIN_LIMITS);
}

// Sync On Sleep: syncs the book the reader was showing. Runs after the sleep
// screen is up, so the reader's memory is free and nothing is drawn afterwards.
static void syncBookOnSleep(const bool allowNetwork) {
  if (!syncEngine::sleepSyncPending()) return;
  if (!allowNetwork) {
    LOG_INF("SLP", "Sync on sleep skipped: network not allowed");
    return;
  }
  if (!joinWifiForSleep()) return;
  {
    RenderLock lock;
    GfxRenderer::FrameBufferLoan loan(renderer);
    if (!syncEngine::prepareSleepSync()) return;
  }
  // The network runs without the render lock, as in the manual sync.
  syncEngine::syncOnSleep();
}

// Set by the frontlight panel's sleep tile; loop() then sleeps.
// Enter deep sleep mode
// `audioDone`: the screen sleep with sound on is over (activities/audio/AudioSleep.h) and has already saved what it
// interrupted.
void enterDeepSleep(bool fromTimeout = false, const bool audioDone = false) {
  // Sound playing: the screen sleeps and the sound goes on. It hands over to this full sleep once the sound stops.
  if (!audioDone && audiosleep::wanted()) {
    audiosleep::enter(fromTimeout);
    return;
  }
  HalPowerManager::Lock powerLock;  // Ensure we are at normal CPU frequency for sleep preparation
  background::shutdown();
  if (!audioDone) APP_STATE.lastSleepFromReader = activityManager.isReaderActivity();
  // Before anything below closes a screen or a sheet.
  activityManager.keepScreens();

  // Light off first: plugin delivery and Sync On Sleep below can hold the device
  // awake for a long time. SETTINGS.frontlightOn keeps the preference for wake.
  Frontlight.setOn(false);

  // Sleep may end in a power-off (battery death, latch); persist the clock
  // floor now so a later cold boot resumes from it.
  trustedtime::note();

  // Stop Bluetooth before plugin delivery can start WiFi; a timeout defers delivery.
  deepSleepInProgress = true;
  const bool bluetoothStopped = bleturner::beforeSleep(2000);
  if (!bluetoothStopped) LOG_ERR("SLP", "Bluetooth did not stop; deferring sleep-event delivery");
  sleepJoinFailed = false;
  queueSleepPluginEvents();

  const bool keepsPage = sleeppage::wanted(fromTimeout);
  // Every sleep mode leaves a complete retained frame on the e-ink panel. Keep
  // it visible until the first useful reader or home paint replaces it.
  APP_STATE.showBootScreen = false;

  APP_STATE.saveToFile();

  const bool canSaveSleepFrame = activityManager.goToSleep(fromTimeout);

  // A stale page must not replace the selected sleep screen during wake.
  const bool pageSaved = keepsPage && canSaveSleepFrame && sleeppage::save(renderer);
  if (!pageSaved) sleeppage::discard();

  deliverSleepPluginEvents(bluetoothStopped);
  syncBookOnSleep(bluetoothStopped);

  // Tear down WiFi so the modem power domain isn't held alive across deep sleep.
  // Wake from deep sleep is effectively a chip reset, so no state needs to survive.
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(true);
    WiFi.mode(WIFI_OFF);
  }


  halTiltSensor.deepSleep();
  display.deepSleep();
  Storage.prepareForDeepSleep();
  LOG_DBG("MAIN", "Entering deep sleep");

  powerManager.startDeepSleep(gpio);
}

void setupDisplayAndFonts(bool seamless = false) {
  display.begin(seamless);
  {
    uint8_t levels[4];
    display.imageGrayLevels(levels);
    setPanelGrayLevels(levels);
  }
  renderer.begin();
  activityManager.begin();
  LOG_DBG("MAIN", "Display initialized");

  renderer.setFontCacheManager(&fontCacheManager);
  renderer.setHiResIcons(kHiResIcons, sizeof(kHiResIcons) / sizeof(kHiResIcons[0]));
  // begin() binds Allo to the UI ids before anything draws.
  sdFontSystem.begin(renderer);

  LOG_DBG("MAIN", "Fonts setup");
}

void setup() {
  BoardConfig::holdPowerRails();
  // A deep-sleep wake is the power-off fallback (the Plus's only deep sleep),
  // woken by the expander's INT, which any key or the accelerometer can pull.
  // Unless the power key is held, sleep again now: before the rest of setup, so
  // a short press is still down, and without repeating the power-off pulses.
  if (esp_reset_reason() == ESP_RST_DEEPSLEEP && !freeink::metalioplus::powerKeyHeld()) {
    powerManager.sleepOnExpanderKey();
  }

#ifdef ENABLE_SERIAL_LOG
  Serial.begin(115200);
#if LOG_SERIAL_HAS_TX_TIMEOUT
  logSerial.setTxTimeoutMs(1);  // This is a load-bearing 1. Do not modify.
#endif
#endif

  HalSystem::begin();
  // checkPanic() clears the watchdog capture marker after a successful SD
  // dump, so retain the boot classification for the later activity route.
  const bool rebootedFromPanic = HalSystem::isRebootFromPanic();

  // Read-and-clear so a panic later in setup() doesn't loop into silent reboot.
  // Bound the target range too — RTC_NOINIT memory is uninitialized on cold boot.
  const bool isSilentReboot = (silentRebootMagic == SILENT_REBOOT_MAGIC);
  const uint32_t snapshotTarget =
      (isSilentReboot && silentRebootTarget <= SILENT_REBOOT_TARGET_MAX) ? silentRebootTarget : 0;
  const bool silentRebootLightOn = isSilentReboot && (silentRebootPayload & SILENT_REBOOT_LIGHT_ON) != 0;
  const bool suppressRestartPower = isSilentReboot && (silentRebootPayload & SILENT_REBOOT_SUPPRESS_POWER) != 0;
  silentRebootMagic = 0;
  silentRebootTarget = 0;
  silentRebootPayload = 0;

  gpio.begin();
#ifndef SIMULATOR
  wiredport::recoverAtBoot();
#endif
  powerManager.begin();

  // Board TX-power ceiling. It can only be set once WiFi has started, so it is
  // applied on every STA/AP start rather than at each place that brings WiFi up.
  if (BoardConfig::ACTIVE.wifiMaxTxPower != 0) {
    const auto applyTxCap = [](arduino_event_id_t, arduino_event_info_t) {
      const esp_err_t err = esp_wifi_set_max_tx_power(static_cast<int8_t>(BoardConfig::ACTIVE.wifiMaxTxPower));
      if (err != ESP_OK) LOG_ERR("WIFI", "TX power cap failed: %d", err);
    };
    WiFi.onEvent(applyTxCap, ARDUINO_EVENT_WIFI_STA_START);
    WiFi.onEvent(applyTxCap, ARDUINO_EVENT_WIFI_AP_START);
  }
  useS31PsramForTls();
  // The AP dropped the S31 for missing ACKs (802.11 reason 34) seconds after
  // joining and NTP replies went missing. Alongside the profile's 15 dBm TX cap:
  // no modem sleep from station start (the web server only turns it off once it
  // starts, after the NTP wait) and 802.11b/g/n only (the S31's 11ax runs on a
  // pre-release driver). Set before the station connects.
  WiFi.onEvent(
      [](arduino_event_id_t, arduino_event_info_t) {
        esp_err_t err = esp_wifi_set_ps(WIFI_PS_NONE);
        if (err != ESP_OK) LOG_ERR("WIFI", "Disabling power save failed: %d", err);
        err = esp_wifi_set_protocol(WIFI_IF_STA, WIFI_PROTOCOL_11B | WIFI_PROTOCOL_11G | WIFI_PROTOCOL_11N);
        if (err != ESP_OK) LOG_ERR("WIFI", "Limiting to 802.11b/g/n failed: %d", err);
      },
      ARDUINO_EVENT_WIFI_STA_START);

  const auto wakeupReason = gpio.getWakeupReason();
  const bool recoveryFirmwareMode = wakeupReason == HalGPIO::WakeupReason::PowerButton &&
                                    mappedInputManager.isPressed(MappedInputManager::Button::Up);

  halTiltSensor.begin();
  halClock.begin();

  LOG_INF("MAIN", "Device: %s", BoardConfig::ACTIVE.name);

  // Before any screen draws, including the SD card error below.

  // SD Card Initialization
  // We need 6 open files concurrently when parsing a new chapter
  if (!Storage.begin()) {
    LOG_ERR("MAIN", "SD card initialization failed");
    setupDisplayAndFonts(isSilentReboot);
    activityManager.goToFullScreenMessage(tr(STR_SD_CARD_ERROR), EpdFontFamily::BOLD, MessageIcon::SdCard);
    return;
  }

  HalSystem::checkPanic();
  audioservice::makeFolders();

  APP_STATE.loadFromFile();
  const bool isSleepWake = wakeupReason == HalGPIO::WakeupReason::PowerButton;
  const bool isPersistedSleepWake = isSleepWake && !APP_STATE.showBootScreen;

  if (recoveryFirmwareMode) {
    LOG_INF("MAIN", "Recovery firmware mode (UP + POWER held at boot)");
  }

  SETTINGS.loadFromFile();
  SETTINGS.keepOfferedSleepScreen();
  screeninsets::applyFromSettings();
  // Push the saved timezone's POSIX rule into the clock (migrating the legacy
  // UTC-offset setting on first boot after the update).
  timezones::applyToClock();
  RECENT_BOOKS.loadFromFile();
  READ_STATE.loadFromFile();
  I18N.setLanguage(static_cast<Language>(SETTINGS.language));
  KOREADER_STORE.loadFromFile();
  OPDS_STORE.loadFromFile();
  OPDS_TOKENS.loadFromFile();
  LCP_PASSPHRASES.loadFromFile();
  ButtonNavigator::setMappedInputManager(mappedInputManager);
  pluginevents::refreshSubscriptions();
  // Seed the system clock from the battery-backed RTC: on RTC boards it is the
  // only real clock across power-off, and time() is what plugin event
  // timestamps, TLS and file dates read. Placed before trustedtime::init(),
  // whose floor restore vetoes a lagging RTC and restores the floor instead.
  struct tm rtcLocal;
  if (halClock.localTime(rtcLocal)) {
    // localTime() renders the RTC's UTC epoch under the TZ rule applied above,
    // so mktime() inverts it exactly (tm_isdst included).
    trustedtime::adopt(static_cast<int64_t>(mktime(&rtcLocal)));
    LOG_INF("CLK", "RTC clock read: %04d-%02d-%02d %02d:%02d", rtcLocal.tm_year + 1900, rtcLocal.tm_mon + 1,
            rtcLocal.tm_mday, rtcLocal.tm_hour, rtcLocal.tm_min);
  }
  // Restore the monotonic clock floor before anything reads time() (event
  // timestamps, loan-expiry checks).
  trustedtime::init();
  bleturner::begin(pageturner::host, SETTINGS.ble);

  // The brightness of both lights is always restored. A normal wake starts with the
  // light off unless Restore Light on Wake is enabled; silent maintenance
  // reboots replay the live state captured at restart, so they neither go dark
  // nor light up against the user's wake preference.
  const bool restoreLightOn =
      isSilentReboot ? silentRebootLightOn : (SETTINGS.frontlightOn != 0 && SETTINGS.frontlightRestoreOnWake != 0);
  // Auto warmth starts the light at the scheduled warmth, so a wake shows no jump.
  Frontlight.begin(autowarmth::bootTones(), restoreLightOn);
  // No light to toggle: drop the action so single clicks do not wait for a double click.
  if (!Frontlight.present() && SETTINGS.doublePwrBtn == CrossPointSettings::PWR_FRONTLIGHT) {
    SETTINGS.doublePwrBtn = CrossPointSettings::IGNORE;
  }

  LOG_DBG("MAIN", "Starting CrossPoint version " CROSSPOINT_VERSION);

  // Resolve the single boot-presentation decision. Skipping the splash also
  // skips the panel-clearing pass (see HalDisplay::begin), so the first paint is FAST_REFRESH (~500ms) over the
  // retained frame and input dispatches against a visible UI.
  // Only a verified deep-sleep wake may use the one-shot persisted flag.
  // Otherwise a stale flag could suppress the splash on a cold boot.
  const BootResume resume = isSilentReboot         ? BootResume::Silent
                            : isPersistedSleepWake ? BootResume::SplashlessWake
                                                   : BootResume::Splash;
  bool allowFastInitialReaderRefresh = false;
  bool cleanInitialHome = false;

  setupDisplayAndFonts(resume != BootResume::Splash);

  switch (resume) {
    case BootResume::Silent:
      // Splash skipped: the routing block below picks the target activity; the
      // panel keeps showing the pre-reboot popup until that first paint lands.
      break;
    case BootResume::SplashlessWake:
      // One-shot flag: re-arm the splash for the next ordinary boot. Save
      // before any painting so a hang in the blocking paint path can't strand
      // us in a splashless-with-no-frame loop on the next boot.
      APP_STATE.showBootScreen = true;
      APP_STATE.saveToFile();
      if (RenderLock lock; sleeppage::restore(renderer)) {
        // The saved frame is the baseline for the first reader paint, without refreshing the panel.
        // The page stays and only its header changes; the first screen then draws over it without a clean pass.
        sleeppage::showState(renderer, sleeppage::State::Loading, /*wait=*/false);
        renderer.setOrientation(GfxRenderer::Orientation::Portrait);  // as on any start
        allowFastInitialReaderRefresh = true;
        sleeppage::discard();
      } else {
        // Clean the retained sleep image on the first Home paint.
        cleanInitialHome = true;
      }
      break;
    case BootResume::Splash:
      activityManager.goToBoot();
      break;
  }

  // Output polarity is resolved per render by ActivityManager (night mode
  // inverts only the reading surfaces), so nothing to restore here.

  const bool toLibrary =
      APP_STATE.readerActivityLoadCount > 0 || mappedInputManager.isPressed(MappedInputManager::Button::Back);
  // The screens kept by a sleep are for the start right after it, and only for an ordinary one.
  if (recoveryFirmwareMode || rebootedFromPanic || resume == BootResume::Silent || toLibrary) screenstate::discard();
  if (recoveryFirmwareMode) {
    // Skip normal home/reader routing: jump straight into the SD firmware picker.
    activityManager.replaceActivity(
        std::make_unique<SdFirmwareUpdateActivity>(renderer, mappedInputManager, /*recoveryMode=*/true));
  } else if (rebootedFromPanic) {
    // If we rebooted from a panic, go to crash report screen to show the panic info
    activityManager.goToCrashReport();
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_READER &&
             !APP_STATE.openEpubPath.empty()) {
    activityManager.goToReader(APP_STATE.openEpubPath);
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_SETTINGS) {
    // Back out of the WiFi rows and the user is where they left off, not on Home.
    activityManager.goToSettings(SettingsSection::Network);
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_SETTINGS_LIST) {
    activityManager.goToSettings();
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_USB_DRIVE) {
    activityManager.goToUsbDrive();
  } else if (resume == BootResume::Silent && snapshotTarget == SILENT_REBOOT_TARGET_AUDIO) {
    activityManager.goToAudio();
  } else if (resume == BootResume::Silent && snapshotTarget >= SILENT_REBOOT_TARGET_PLACE) {
    activityManager.goToPlace(static_cast<navstrip::Place>(snapshotTarget - SILENT_REBOOT_TARGET_PLACE));
  } else if (resume == BootResume::Silent) {
    // target == home (or reader with no open book): land on home — don't fall
    // through to the sleep-wake "resume reader" logic, which fires on stale
    // openEpubPath + lastSleepFromReader from a prior session.
    activityManager.goHome();
  } else if (!toLibrary && !SETTINGS.returnToReaderOnWake &&
             activityManager.restoreScreens(allowFastInitialReaderRefresh)) {
    // On the screen it was turned off on, with everything that was open.
  } else if (APP_STATE.openEpubPath.empty() ||
             (!SETTINGS.returnToReaderOnWake && APP_STATE.lastContent != CrossPointState::Content::Book) || toLibrary) {
    // Boot to home screen if no book is open, last sleep was not from reader (with the icon strip: something else was
    // viewed last), back button is held, or reader activity crashed (indicated by readerActivityLoadCount > 0).
    // Return to reader on wake skips the last-content check: a book in progress always reopens.
    if (toLibrary) {
      activityManager.goToLibrary(cleanInitialHome);
    } else {
      activityManager.goHome(cleanInitialHome);
    }
  } else {
    // Clear app state to avoid getting into a boot loop if the epub doesn't load
    const auto path = APP_STATE.openEpubPath;
    APP_STATE.openEpubPath = "";
    APP_STATE.readerActivityLoadCount++;
    APP_STATE.saveToFile();
    activityManager.goToReader(path, allowFastInitialReaderRefresh);
  }

  if (resume == BootResume::Silent) {
    // Wait for the first paint before dispatching input. A boot-time
    // confirm edge could otherwise open the most recent book before Home is visible.
    activityManager.requestUpdateAndWait();
    // Absorb any button held at this point into currentState as a non-edge:
    // two gpio.update() calls separated by > InputManager's 5ms debounce
    // transition the held bit through lastDebounceTime into currentState
    // without setting pressedEvents, so the first loop()'s own gpio.update()
    // sees state == currentState and emits nothing.
    gpio.update();
    delay(10);
    gpio.update();
  }

  mappedInputManager.beginPowerInput(!isSilentReboot || suppressRestartPower, mappedInputManager.isPowerHeld());
  allowSleepAt = millis() + (isSilentReboot ? 0 : 2000);
}

void loop() {
  static unsigned long maxLoopDuration = 0;
  const unsigned long loopStartTime = millis();
  static unsigned long lastMemPrint = 0;

  mappedInputManager.update();
  if (gpio.wasAnyPressed() || gpio.wasAnyReleased() || gpio.wasTouchActivity()) {
    // Full speed first: a clock change while the panel powers up can break its I2C transfers, and the frame fails.
    powerManager.setPowerSaving(false);
    renderer.powerUpSoon();
  }

  // Bluetooth page turner, before the USB drive's early return: a card handed to USB stops the radio
  // before anything else.
  bleturner::Scene scene{};
  // Home counts only for builds whose radio may start there (the S3 profile, RadioPolicy.h).
  const bool homeShown = activityManager.isForegroundHomeShown();
  const bool remoteContext = activityManager.isRemoteReaderContext();
  scene.where = remoteContext ? bleturner::Where::Reader
                : homeShown   ? bleturner::Where::Home
                              : bleturner::Where::Elsewhere;
  scene.visit = activityManager.visit();
  scene.pageShown = homeShown || remoteContext;
  scene.storageBusy = activityManager.requiresExclusiveStorageLoop();
  scene.wifiOn = WiFi.getMode() != WIFI_MODE_NULL;
#ifndef SIMULATOR
  // One radio, two users: while Bluetooth audio holds or wants it, the page turner is off (told the card is busy,
  // which stops its radio and keeps it from starting), and the link hears when it is down.
  const bool audioHoldsRadio = btaudio::radioClaimed();
  if (audioHoldsRadio) scene.storageBusy = true;
#endif
  bool remoteActed = bleturner::tick(scene);
  if (remoteActed) {
    powerManager.setPowerSaving(false);
    renderer.powerUpSoon();
  }
#ifndef SIMULATOR
  if (audioHoldsRadio) {
    const auto turner = bleturner::status();
    btaudio::pageTurnerDown(!turner.running && !turner.starting && !turner.stopping);
  }
#endif

  if (activityManager.requiresExclusiveStorageLoop()) {
    // USB Drive handed the raw SD card to the host. Do not run screenshots,
    // sleep, shortcuts, or normal navigation while its filesystem is detached.
    activityManager.loop();
    if (gpio.wasAnyPressed() || gpio.wasAnyReleased() || gpio.wasTouchActivity() || remoteActed) {
      lastInputTime = millis();
    }
    idleDisplayWhileAwake();
    if (activityManager.preventAutoSleep()) {
      powerManager.setPowerSaving(false);
      delay(10);
    } else {
      // No host is active, so a slower loop is safe. The activity itself times
      // out the raw-storage handoff rather than entering deep sleep detached.
      powerManager.setPowerSaving(true);
      delay(50);
    }
    return;
  }

  // After the exclusive-storage return: services may use the SD card.
  background::tick();
  static bool audioJustWoke = false;
  // While the screen sleeps with sound on, its own loop runs instead of the rest (input, sleep, navigation).
  switch (audiosleep::loop()) {
    case audiosleep::Pass::Asleep:
      return;
    case audiosleep::Pass::Woke:
      lastInputTime = millis();
      audioJustWoke = true;
      return;
    case audiosleep::Pass::FullSleep:
      enterDeepSleep(audiosleep::fromTimeout(), /*audioDone=*/true);
      return;
    case audiosleep::Pass::Off:
      break;
  }

  // After the exclusive-storage return: it saves settings to the SD card.
  halTiltSensor.update(SETTINGS.tiltPageTurn, SETTINGS.orientation, activityManager.isReaderActivity());

  // Under the render lock, so a step never overlaps the themes' gauge reads.
  static bool gaugeCapacityPending = true;
  if (gaugeCapacityPending) {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock()) gaugeCapacityPending = BatteryMonitor::loadDesignCapacity();
  }


  // The ROM console does not depend on Arduino USB CDC's connection state.
  if ((Serial || FREEINK_LOG_TRANSPORT == FREEINK_LOG_TRANSPORT_ROM_PRINTF) && millis() - lastMemPrint >= 10000) {
    const auto heap = HalMemory::getInternalHeap();
    LOG_INF("MEM", "Free: %zu bytes, Total: %zu bytes, Min Free: %zu bytes, MaxAlloc: %zu bytes", heap.freeBytes,
            heap.totalBytes, heap.minFreeBytes, heap.largestBlockBytes);
    const auto psram = HalMemory::getPsramHeap();
    LOG_INF("MEM", "PSRAM: Free: %zu bytes, Total: %zu bytes, Min Free: %zu bytes, MaxAlloc: %zu bytes",
            psram.freeBytes, psram.totalBytes, psram.minFreeBytes, psram.largestBlockBytes);
    lastMemPrint = millis();
  }

  // Handle incoming serial commands,
  // nb: we use logSerial from logging to avoid deprecation warnings
  if (logSerial.available() > 0) {
    String line = logSerial.readStringUntil('\n');
    if (line.startsWith("CMD:")) {
      String cmd = line.substring(4);
      cmd.trim();
      if (cmd == "SCREENSHOT") {
        const uint32_t bufferSize = display.getBufferSize();
        logSerial.printf("SCREENSHOT_START:%d\n", bufferSize);
        uint8_t* buf = display.getFrameBuffer();
        logSerial.write(buf, bufferSize);
        logSerial.printf("SCREENSHOT_END\n");
      }
    }
  }

  // Debug hook: poll WiFi connection state and start the web server once
  // joined, then pump handleClient() every loop tick.
  if (debugWifiConnecting) {
    if (WiFi.status() == WL_CONNECTED) {
      debugWifiConnecting = false;
      LOG_INF("DEBUGHOOK", "WiFi connected, IP=%s", WiFi.localIP().toString().c_str());
      debugWebServer.reset(new CrossPointWebServer());
      debugWebServer->begin(renderer);
      LOG_INF("DEBUGHOOK", "Web server running: %d", debugWebServer->isRunning());
    } else if (millis() - debugWifiStartedAt > kWifiDebugConnectTimeoutMs) {
      // Invalid credentials must not hold the device awake indefinitely.
      debugWifiConnecting = false;
      WiFi.mode(WIFI_OFF);
      LOG_ERR("DEBUGHOOK", "WiFi connect timed out after %lu ms", kWifiDebugConnectTimeoutMs);
    } else {
      static unsigned long lastWifiLog = 0;
      if (millis() - lastWifiLog > 2000) {
        lastWifiLog = millis();
        LOG_DBG("DEBUGHOOK", "WiFi status: %d", WiFi.status());
      }
    }
  }
  if (debugWebServer && debugWebServer->isRunning()) {
    // Mirror CrossPointWebServerActivity::loop()'s watchdog-safe burst
    // handling so this debug hook doesn't trip the watchdog on its own.
    resetTaskWatchdogIfSubscribed();
    for (int i = 0; i < 500 && debugWebServer->isRunning(); i++) {
      debugWebServer->handleClient();
      if ((i & 0x1F) == 0x1F) resetTaskWatchdogIfSubscribed();
      if ((i & 0x3F) == 0x3F) yield();
    }
  }

  // Check for any user activity (button press or release) or active background work
  static unsigned long lastActivityTime = millis();
  if (audioJustWoke) {
    audioJustWoke = false;
    lastActivityTime = millis();
  }
  const bool userInput = gpio.wasAnyPressed() || gpio.wasAnyReleased() || gpio.wasTouchActivity() ||
                         halTiltSensor.hadActivity() || remoteActed || mappedInputManager.hasRemoteClick();
  if (userInput) lastInputTime = millis();
  idleDisplayWhileAwake();
  if (userInput || activityManager.preventAutoSleep() || background::keepsAwake() || debugWifiConnecting ||
      (debugWebServer && debugWebServer->isRunning())) {
    lastActivityTime = millis();         // Reset inactivity timer
    powerManager.setPowerSaving(false);  // Restore normal CPU frequency on user activity
    if (mappedInputManager.hasRemoteClick()) renderer.powerUpSoon();
  }

  static bool screenshotButtonsReleased = true;
  static bool screenshotComboActive = false;
  if (gpio.isPressed(HalGPIO::BTN_POWER) && gpio.isPressed(HalGPIO::BTN_DOWN)) {
    mappedInputManager.resetPowerButtonInput();
    screenshotComboActive = true;
    if (screenshotButtonsReleased) {
      screenshotButtonsReleased = false;
      mappedInputManager.consumePowerGesture();
      {
        RenderLock lock;
        ScreenshotUtil::takeScreenshot(renderer);
      }
    }
    return;
  }
  if (screenshotComboActive) {
    mappedInputManager.resetPowerButtonInput();
    if (gpio.isPressed(HalGPIO::BTN_POWER)) return;
    if (gpio.wasReleased(HalGPIO::BTN_POWER)) {
      screenshotButtonsReleased = true;
      screenshotComboActive = false;
      return;
    }
    screenshotButtonsReleased = true;
    screenshotComboActive = false;
  }

  if (mappedInputManager.wasPowerReleaseConsumed()) {
    mappedInputManager.resetPowerButtonInput();
    if (!mappedInputManager.powerSleepRequested()) return;
  }

  if (mappedInputManager.powerSleepClick()) {
    enterDeepSleep();
    return;
  }
  const bool powerDoubleClickEnabled = SETTINGS.doublePwrBtn != CrossPointSettings::IGNORE;

  const unsigned long sleepTimeoutMs = SETTINGS.getSleepTimeoutMs();
  autowarmth::tick();  // about once a minute

  // Sound playing keeps the device up, so auto-sleep would never come. No input for the auto-sleep time starts the
  // screen sleep instead, but not over a screen that keeps the device up for its own work (a transfer, the keyboard).
  if (sleepTimeoutMs > 0 && millis() - lastInputTime >= sleepTimeoutMs && audiosleep::wanted() &&
      !activityManager.preventAutoSleep()) {
    enterDeepSleep(true);
    return;
  }
  // The sleep timer ran out with the screen on.
  if (audio::Player::get().takeSleepRequest()) {
    enterDeepSleep(true);
    return;
  }
  if (sleepTimeoutMs > 0 && millis() - lastActivityTime >= sleepTimeoutMs) {
    LOG_DBG("SLP", "Auto-sleep triggered after %lu ms of inactivity", sleepTimeoutMs);
    enterDeepSleep(true);
    // This should never be hit as `enterDeepSleep` calls esp_deep_sleep_start
    return;
  }

  // With a double-click action and SLEEP, a press still within the click window is a
  // double-click candidate — let it be released and evaluated above instead
  // of sleeping on button-down.
  const bool awaitingClickWindow = powerDoubleClickEnabled &&
                                   SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::SLEEP &&
                                   gpio.getPowerButtonHeldTime() <= PowerButtonClickInput::MAX_CLICK_HOLD_MS;

  if (!awaitingClickWindow && millis() >= allowSleepAt && mappedInputManager.powerSleepRequested()) {
    // If the screenshot combination is potentially being pressed, don't sleep
    if (gpio.isPressed(HalGPIO::BTN_DOWN)) {
      return;
    }
    LOG_DBG("MAIN", "Power button held %lums, sleeping", gpio.getPowerButtonHeldTime());
    enterDeepSleep();
    // This should never be hit as `enterDeepSleep` calls esp_deep_sleep_start
    return;
  }

  // A completed long hold stays consumed even when sleep is temporarily blocked.
  if (mappedInputManager.wasPowerReleaseConsumed()) return;

  // Refresh screen when power button is short-pressed with FORCE_REFRESH setting.
  if (mappedInputManager.homeButtonAction() == HomeButtonAction::PlayPause && audio::Player::get().active()) {
    audio::Player::get().togglePause();
  }
  if (mappedInputManager.homeButtonAction() == HomeButtonAction::ToggleFrontlight) {
    toggleFrontlight();
  }
  if (mappedInputManager.homeButtonAction() == HomeButtonAction::Refresh ||
      (SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::FORCE_REFRESH &&
       mappedInputManager.wasPowerSingleClick())) {
    LOG_DBG("MAIN", "Manual screen refresh triggered");
    if (!activityManager.handleForcedRefresh()) {
      RenderLock lock;
      renderer.displayBuffer(HalDisplay::HALF_REFRESH);
    }
  }

  // Refresh the battery icon when USB is plugged or unplugged.
  // Placed after sleep guards so we never queue a render that won't be processed.
  // Not while reading: there a repaint is a full page re-render (visible
  // flash, the AA pass re-running, and a frontlight dip under the refresh
  // load); the reader's status bar picks the charging state up on the next
  // page turn instead.
  if (gpio.wasUsbStateChanged() && !activityManager.isReaderActivity()) {
    activityManager.requestUpdate();
  }
  // A status line note ran out: redraw so the clock comes back. The reader drops its notes with the
  // next page turn instead, for the reason above.
  if (statusline::expiredSinceDrawn() && !activityManager.isReaderActivity()) {
    activityManager.requestUpdate();
  }

  const unsigned long activityStartTime = millis();
  activityManager.loop();
  const unsigned long activityDuration = millis() - activityStartTime;
  // Time blocked in the activity (e.g. a synchronous download) is not idle
  // time, so it is not counted toward auto-sleep.
  lastActivityTime += activityDuration;
  lastInputTime += activityDuration;

  const unsigned long loopDuration = millis() - loopStartTime;
  if (loopDuration > maxLoopDuration) {
    maxLoopDuration = loopDuration;
    if (maxLoopDuration > 50) {
      LOG_DBG("LOOP", "New max loop duration: %lu ms (activity: %lu ms)", maxLoopDuration, activityDuration);
    }
  }

  bool skipLoopDelay = false;
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (!lock.ownsLock()) {
      // Let rendering advance without treating lock contention as idle.
      delay(10);
      return;
    }
    skipLoopDelay = activityManager.skipLoopDelay();
  }

  // Add delay at the end of the loop to prevent tight spinning
  // When an activity requests skip loop delay (e.g., webserver running), use yield() for faster response
  // Otherwise, use longer delay to save power
  if (skipLoopDelay) {
    powerManager.setPowerSaving(false);  // Make sure we're at full performance when skipLoopDelay is requested
    yield();                             // Give FreeRTOS a chance to run tasks, but return immediately
  } else {
#ifndef SIMULATOR
    // Bluetooth audio keeps the full clock while its radio is up, as the page turner's does.
    const bool radioHoldsCpu = pageturner::holdsCpu.load() || btaudio::radioClaimed();
    if (radioHoldsCpu) powerManager.setPowerSaving(false);
#else
    const bool radioHoldsCpu = pageturner::holdsCpu.load();
#endif
    if (millis() - lastActivityTime >= HalPowerManager::IDLE_POWER_SAVING_MS && !radioHoldsCpu &&
        !gpio.isTouchDown()) {  // what follows a finger is drawn straight away, and the panel needs the full clock
      // If we've been inactive for a while, increase the delay to save power
      powerManager.setPowerSaving(true);  // Lower CPU frequency after extended inactivity
      // Sleep in short slices and wake the poll as soon as a button contact closes
      // or the touch controller reports a contact.
      // InputManager commits a press only when two consecutive polls agree, so a
      // press shorter than one 50 ms sleep could land in a single sample and be lost.
      const unsigned long idleStart = millis();
      while (millis() - idleStart < 50) {
        delay(10);
        if (gpio.rawInputActive()) break;
      }
    } else {
      // Short delay to prevent tight loop while still being responsive
      delay(10);
    }
  }
}
