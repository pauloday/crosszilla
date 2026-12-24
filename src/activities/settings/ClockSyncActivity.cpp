#include "ClockSyncActivity.h"

#include <GfxRenderer.h>
#include <HalClock.h>
#include <I18n.h>
#include <Logging.h>
#include <WiFi.h>

#include <cstdio>

#include "CrossPointSettings.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/StatusLine.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "fontIds.h"

void ClockSyncActivity::onEnter() {
  Activity::onEnter();
  state = SYNCING;
  syncedTime[0] = '\0';
  quiet = false;

  if (WiFi.status() == WL_CONNECTED) {
    quiet = UITheme::getInstance().isKaft();
    requestUpdate();
    return;
  }

  shouldTearDownWifiOnExit = true;
  launchWifiSelection();
}

void ClockSyncActivity::onExit() {
  Activity::onExit();

  if (shouldTearDownWifiOnExit && WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    silentRestart();
  }
}

void ClockSyncActivity::launchWifiSelection() {
  LOG_INF("CLK", "Manual sync requested without WiFi, launching WiFi selection");
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
}

void ClockSyncActivity::onWifiSelectionComplete(const bool connected) {
  if (!connected) {
    LOG_INF("CLK", "WiFi selection cancelled before manual clock sync");
    finish();
    return;
  }

  state = SYNCING;
  requestUpdate();
}

void ClockSyncActivity::runSync() {
  if (WiFi.status() != WL_CONNECTED) {
    LOG_INF("CLK", "Manual sync requested but WiFi is not connected after selection");
    state = NO_WIFI;
    requestUpdate();
    return;
  }

  const bool ok = halClock.syncFromNTP();
  if (!ok) {
    state = FAILED;
    requestUpdate();
    return;
  }

  // Mark as synced so the auto-sync hook stops firing on future WiFi connects.
  SETTINGS.clockHasBeenSynced = 1;
  SETTINGS.saveToFile();

  // Read the freshly synced time back for the user-facing confirmation.
  char buf[9];
  if (halClock.formatTime(buf, sizeof(buf), SETTINGS.clockFormat == 1)) {
    snprintf(syncedTime, sizeof(syncedTime), "%s", buf);
  }
  state = SUCCESS;
  if (quiet) {
    // Kaft: back on the Clock screen, with the result in its status row (Figma comment on "Clock synced").
    statusline::set(tr(STR_CLOCK_SYNC_OK), statusline::Tone::Note, statusline::NOTE_MS);
    finish();
    return;
  }
  requestUpdate();
}

void ClockSyncActivity::loop() {
  if (state == SYNCING) {
    if (quiet) {
      // Kaft draws no screen: "Setting the clock" goes over the Clock screen below, then the sync blocks.
      RenderLock lock(*this);
      statusline::show(renderer, tr(STR_STATUS_SETTING_CLOCK), statusline::Tone::Working);
    } else {
      // First-tick: render the "Syncing..." screen, then perform the (blocking) sync.
      // requestUpdateAndWait below forces the render before we block on WiFi.
      requestUpdateAndWait();
    }
    runSync();
    return;
  }

  int x = 0;
  int y = 0;
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    finish();
  } else if (mappedInput.wasScreenTapped(x, y)) {
    haptic_feedback::touchAction();
    finish();
  }
}

void ClockSyncActivity::render(RenderLock&&) {
  // Kaft's sync phase draws nothing: the screen below stays for the status line to paint over.
  if (state == SYNCING && quiet) return;

  const auto& metrics = UITheme::getInstance().getMetrics();
  const auto pageWidth = renderer.getScreenWidth();
  renderer.clearScreen();

  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, pageWidth, metrics.headerHeight}, tr(STR_CLOCK_SYNC));

  const Rect area = statusMessageArea(renderer, false);

  switch (state) {
    case SYNCING:
      drawStatusMessage(renderer, area, tr(STR_CLOCK_SYNCING), nullptr);
      break;
    case SUCCESS: {
      // Sized for the label in any language: STR_CURRENT_TIME is 26 bytes in
      // Russian (UTF-8 Cyrillic is 2 bytes per letter) versus 13 in English,
      // plus a separator and up to "08:56 PM".
      char line[64] = "";
      if (syncedTime[0] != '\0') snprintf(line, sizeof(line), "%s %s", tr(STR_CURRENT_TIME), syncedTime);
      drawStatusMessage(renderer, area, tr(STR_CLOCK_SYNC_OK), line);
      break;
    }
    case NO_WIFI:
      drawStatusMessage(renderer, area, tr(STR_CLOCK_SYNC_NO_WIFI), tr(STR_CLOCK_SYNC_NO_WIFI_HINT), 0,
                        MessageIcon::WifiFailed);
      break;
    case FAILED:
      drawStatusMessage(renderer, area, tr(STR_CLOCK_SYNC_FAIL), tr(STR_CHECK_SERIAL_OUTPUT), 0, MessageIcon::Error);
      break;
  }

  if (state != SYNCING) {
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
  }

  renderer.displayBuffer();
}
