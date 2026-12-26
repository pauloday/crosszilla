#include "BluetoothFilesActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>

#include "MappedInputManager.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "network/WifiSwitch.h"

using btfiles::State;

namespace {
// How often a frame shows how far a file is: the panel takes about a second.
constexpr uint32_t REDRAW_EVERY_MS = 1500;
constexpr int REDRAW_PERCENT = 5;
}  // namespace

void BluetoothFilesActivity::onEnter() {
  Activity::onEnter();
  wifiswitch::turnOff();
  shown_.state = State::Starting;
  requestUpdateAndWait();  // Bluetooth takes a moment to start
  btfiles::start();
}

void BluetoothFilesActivity::onExit() {
  btfiles::stop();
  Activity::onExit();
}

void BluetoothFilesActivity::loop() {
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
    return;
  }
  btfiles::Status now = btfiles::status();
  if (now == shown_) return;
  btfiles::Status before = shown_;
  before.percent = now.percent;
  // Only the bar moved: not a frame for every percent.
  if (now == before && (millis() - shownAt_ < REDRAW_EVERY_MS || now.percent < shown_.percent + REDRAW_PERCENT)) return;
  {
    RenderLock lock(*this);
    shown_ = std::move(now);
  }
  shownAt_ = millis();
  requestUpdate();
}

void BluetoothFilesActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getMetrics();
  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                 tr(STR_AUDIO_BLUETOOTH), nullptr, /*backButton=*/true, /*battery=*/true);

  const Rect area = statusMessageArea(renderer, false);
  switch (shown_.state) {
    case State::Off:
    case State::Starting:
      drawStatusMessage(renderer, area, tr(STR_BT_FILES_STARTING), nullptr, 0, MessageIcon::Bluetooth);
      break;
    case State::Failed:
      drawStatusMessage(renderer, area, tr(STR_BT_FILES_FAILED), tr(STR_BT_FILES_FAILED_BODY), 0, MessageIcon::Error);
      break;
    case State::Receiving: {
      const bool bar = shown_.percent >= 0;
      const int y = drawStatusMessage(renderer, area, tr(STR_BT_FILES_RECEIVING), shown_.file.c_str(),
                                      bar ? statusProgressReserve(renderer) : 0, MessageIcon::Bluetooth);
      if (bar) drawStatusProgress(renderer, area, y, shown_.percent);
      break;
    }
    case State::Ready: {
      char body[192];
      snprintf(body, sizeof(body), tr(STR_BT_FILES_READY_BODY_FORMAT), btfiles::RADIO_NAME);
      const bool any = shown_.lost || shown_.saved > 0;
      GUI.drawEmptyState(renderer, area, MessageIcon::Bluetooth,
                         shown_.lost ? tr(STR_BT_FILES_LOST)
                         : any       ? tr(STR_BT_FILES_SAVED)
                                     : tr(STR_BT_FILES_READY),
                         body, any ? shown_.file.c_str() : nullptr);
      break;
    }
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
