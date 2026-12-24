#include "OtaUpdateActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <utility>

#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/InputFeedback.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "network/FirmwareFlasher.h"
#include "util/BackgroundService.h"

namespace {
constexpr const char* LIBRARY_FIRMWARE = "/firmware.bin";
constexpr uint32_t POLL_EVERY_MS = 30;
constexpr uint32_t REDRAW_EVERY_MS = 2000;  // the panel takes about a second

const char* syncError(const CardSync::Result result) {
  switch (result) {
    case CardSync::Result::NoAccess:
      return tr(STR_LIBRARY_NO_ACCESS);
    case CardSync::Result::Limit:
      return tr(STR_LIBRARY_LIMIT);
    case CardSync::Result::Card:
      return tr(STR_SD_CARD_ERROR);
    default:
      return tr(STR_CONNECTION_FAILED);
  }
}
}  // namespace

void OtaUpdateActivity::onEnter() {
  Activity::onEnter();
  WiFi.mode(WIFI_STA);
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput),
                         [this](const ActivityResult& result) {
                           if (result.isCancelled) {
                             finish();
                             return;
                           }
                           runUpdate();
                         });
}

void OtaUpdateActivity::onExit() {
  Activity::onExit();

  // Wi-Fi leaves the heap in pieces: restart to free it, as the other Wi-Fi screens do. New firmware
  // never gets here, it restarts by itself.
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    silentRestartToSettingsList();
  }
}

void OtaUpdateActivity::show(const State newState, std::string newTitle, std::string newBody, const int newPercent) {
  {
    RenderLock lock(*this);
    state = newState;
    title = std::move(newTitle);
    body = std::move(newBody);
    percent = newPercent;
  }
  shownAt = millis();
  requestUpdateAndWait();
}

void OtaUpdateActivity::showPercent(const int newPercent, std::string newBody) {
  const uint32_t now = millis();
  if (now - shownAt < REDRAW_EVERY_MS || (newPercent == percent && newBody == body)) return;
  {
    RenderLock lock(*this);
    percent = newPercent;
    body = std::move(newBody);
  }
  shownAt = now;
  // immediate: the main loop does not run while a transfer blocks this task.
  requestUpdate(true);
}

// The main loop does not run during a transfer, so the Cancel button and Back are read here.
bool OtaUpdateActivity::pollCancel() {
  const uint32_t now = millis();
  if (cancelled || now - polledAt < POLL_EVERY_MS) return cancelled;
  polledAt = now;
  mappedInput.update(true);
  inputfeedback::pressTarget(renderer, mappedInput);
  if (mappedInput.wasReleased(MappedInputManager::Button::Back) || mappedInput.wasHomeGesture()) cancelled = true;
  int x = 0;
  int y = 0;
  const Rect button = statusButtonRect(renderer);
  if (mappedInput.wasScreenTapped(x, y) && x >= button.x && x < button.x + button.width && y >= button.y &&
      y < button.y + button.height) {
    haptic_feedback::touchAction();
    cancelled = true;
  }
  return cancelled;
}

CardSync::Result OtaUpdateActivity::syncLibrary(bool& firmwareChanged, size_t& changed) {
  const auto sync = std::make_unique<CardSync>([this](const size_t done, const size_t total, const int newPercent) {
    if (total > 0) {
      char count[48];
      snprintf(count, sizeof(count), tr(STR_LIBRARY_FILE_OF), static_cast<unsigned>(std::min(done + 1, total)),
               static_cast<unsigned>(total));
      showPercent(newPercent, count);
    }
    return pollCancel();
  });
  if (!sync->configured()) return CardSync::Result::Ok;
  show(State::Running, tr(STR_LIBRARY_UPDATING), "");
  const CardSync::Result result = sync->run();
  firmwareChanged = sync->firmwareChanged();
  changed = sync->changedFiles();
  return result;
}

void OtaUpdateActivity::installFromCard(std::string& error) {
  show(State::Installing, tr(STR_UPDATING), tr(STR_FIRMWARE_UPDATE_DO_NOT_POWER_OFF), 0);
  // Bluetooth audio cannot keep up while flash is written: stop it and the player first.
  background::shutdown();
  const auto result = firmware_flash::flashFromSdPath(
      LIBRARY_FIRMWARE,
      [](const size_t written, const size_t total, void* ctx) {
        static_cast<OtaUpdateActivity*>(ctx)->showPercent(
            total > 0 ? static_cast<int>(static_cast<uint64_t>(written) * 100 / total) : 0,
            tr(STR_FIRMWARE_UPDATE_DO_NOT_POWER_OFF));
      },
      this);
  if (result == firmware_flash::Result::OK) restart();
  LOG_ERR("OTA", "library firmware: %s", firmware_flash::resultName(result));
  const bool wrongDevice =
      result == firmware_flash::Result::BAD_CHIP || result == firmware_flash::Result::WRONG_BOARD;
  error = wrongDevice ? tr(STR_FIRMWARE_WRONG_DEVICE) : tr(STR_FIRMWARE_WRITE_FAILED);
}

void OtaUpdateActivity::installRelease(std::string& error) {
  if (!OtaUpdater::updatesConfigured()) return;
  show(State::Installing, tr(STR_CHECKING_UPDATE), "");
  const auto found = updater.checkForUpdate();
  if (found != OtaUpdater::OK && found != OtaUpdater::NO_UPDATE) {
    error = tr(STR_CONNECTION_FAILED);
    return;
  }
  if (found == OtaUpdater::NO_UPDATE || !updater.isUpdateNewer()) return;

  show(State::Installing, tr(STR_UPDATING), tr(STR_FIRMWARE_UPDATE_DO_NOT_POWER_OFF), 0);
  background::shutdown();
  const auto result = updater.installUpdate(
      [](void* ctx) {
        auto* self = static_cast<OtaUpdateActivity*>(ctx);
        const uint64_t total = std::max<size_t>(self->updater.getTotalSize(), 1);
        self->showPercent(static_cast<int>(static_cast<uint64_t>(self->updater.getProcessedSize()) * 100 / total),
                          tr(STR_FIRMWARE_UPDATE_DO_NOT_POWER_OFF));
      },
      this);
  if (result == OtaUpdater::OK) restart();
  error = result == OtaUpdater::WRONG_DEVICE_ERROR ? tr(STR_FIRMWARE_WRONG_DEVICE) : tr(STR_FIRMWARE_WRITE_FAILED);
}

void OtaUpdateActivity::restart() {
  show(State::Installing, tr(STR_UPDATE_COMPLETE), tr(STR_RESTARTING_HINT));
  delay(3000);
  ESP.restart();
}

void OtaUpdateActivity::runUpdate() {
  bool firmwareChanged = false;
  size_t changed = 0;
  const CardSync::Result synced = syncLibrary(firmwareChanged, changed);
  if (synced == CardSync::Result::Cancelled) {
    finish();
    return;
  }
  std::string error;
  if (synced != CardSync::Result::Ok) error = syncError(synced);

  // A library that cannot be reached does not keep the reader from newer firmware.
  std::string firmwareError;
  if (firmwareChanged && !firmware_flash::isRunningImage(LIBRARY_FIRMWARE)) {
    installFromCard(firmwareError);
  } else {
    installRelease(firmwareError);
  }
  if (error.empty()) error = std::move(firmwareError);

  if (!error.empty()) {
    show(State::Ended, tr(STR_UPDATE_FAILED), std::move(error));
  } else if (changed > 0) {
    char count[48];
    snprintf(count, sizeof(count), tr(STR_LIBRARY_FILES_CHANGED), static_cast<unsigned>(changed));
    show(State::Ended, tr(STR_LIBRARY_UPDATED), count);
  } else {
    show(State::Ended, tr(STR_NO_UPDATE), "");
  }
}

void OtaUpdateActivity::loop() {
  if (state != State::Ended) return;
  int x = 0;
  int y = 0;
  if (mappedInput.wasPressed(MappedInputManager::Button::Back)) {
    finish();
  } else if (mappedInput.wasScreenTapped(x, y)) {
    haptic_feedback::touchAction();
    finish();
  }
}

void OtaUpdateActivity::render(RenderLock&&) {
  const auto& metrics = UITheme::getMetrics();
  renderer.clearScreen();
  GUI.drawHeader(renderer, Rect{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight},
                 tr(STR_UPDATE));
  const bool cancellable = state == State::Running;
  const Rect area = statusMessageArea(renderer, cancellable);
  const char* line = body.empty() ? nullptr : body.c_str();
  if (percent >= 0) {
    const int y = drawStatusMessage(renderer, area, title.c_str(), line, statusProgressReserve(renderer));
    drawStatusProgress(renderer, area, y, percent);
  } else if (!title.empty()) {
    drawStatusMessage(renderer, area, title.c_str(), line, 0,
                      state == State::Ended ? MessageIcon::Settings : MessageIcon::None);
  }
  if (cancellable) drawStatusButton(renderer, tr(STR_CANCEL));
  renderer.displayBuffer();
}
