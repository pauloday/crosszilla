#include "AudioTransferActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include "AudioUi.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/InputFeedback.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"

namespace {
constexpr uint32_t PUMP_EVERY_MS = 30;
constexpr uint32_t REDRAW_EVERY_MS = 5000;
constexpr int REDRAW_PERCENT = 5;
}  // namespace

void AudioTransferActivity::onEnter() {
  Activity::onEnter();
  title_ = tr(STR_CONNECTING);
  if (audionet::connected()) {
    state_ = State::Ready;
    requestUpdate();
  } else {
    connect();
  }
}

void AudioTransferActivity::connect() {
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    LOG_ERR("AUDIO", "OOM: Wi-Fi selection");
    giveUp();
    return;
  }
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    if (result.isCancelled || !audionet::connected()) {
      giveUp();
      return;
    }
    state_ = State::Ready;
    requestUpdate();
  });
}

void AudioTransferActivity::loop() {
  if (state_ == State::Ready) {
    state_ = State::Running;
    title_ = tr(STR_LOADING);
    // An episode's or a feed's address can carry the listener's own key: the log names the host only.
    const HttpDownloader::PrivateAddresses hidden;
    Run run(*this);
    if (audionet::memoryOk()) {
      job_(run);
    } else {
      run.end(tr(STR_DOWNLOAD_FAILED), tr(STR_MEMORY_ERROR));
    }
    if (goHome_) {
      onGoHome();
      return;
    }
    if (cancel_) {
      giveUp();
      return;
    }
    if (run.endTitle.empty()) {
      finish();
      return;
    }
    {
      RenderLock lock(*this);
      title_ = run.endTitle;
      item_ = run.endText;
      state_ = State::Ended;
    }
    requestUpdate();
    return;
  }
  using B = MappedInputManager::Button;
  if (state_ == State::Ended && (mappedInput.wasPressed(B::Back) || mappedInput.wasPressed(B::Confirm))) giveUp();
}

// Stopped or failed: the screen before hears that nothing (or not all) came.
void AudioTransferActivity::giveUp() {
  ActivityResult result;
  result.isCancelled = true;
  setResult(std::move(result));
  finish();
}

void AudioTransferActivity::pump() {
  const uint32_t now = millis();
  if (cancel_ || now - pumpedAt_ < PUMP_EVERY_MS) return;
  pumpedAt_ = now;
  mappedInput.update(true);
  inputfeedback::pressTarget(renderer, mappedInput);
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) cancel_ = true;
  if (mappedInput.wasHomeGesture()) cancel_ = goHome_ = true;
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y) && headerActionTapped(renderer, x, y)) {
    haptic_feedback::touchAction();
    cancel_ = true;
  }
}

void AudioTransferActivity::Run::say(const char* title, const char* item) {
  {
    RenderLock lock(host_);
    host_.title_ = title;
    host_.item_ = item ? item : "";
    host_.percent_ = -1;
    host_.shownPercent_ = -1;
  }
  host_.shownAt_ = millis();
  host_.requestUpdate(true);
}

void AudioTransferActivity::Run::progress(const int percent) {
  host_.pump();
  const uint32_t now = millis();
  const bool step = percent >= host_.shownPercent_ + REDRAW_PERCENT || (percent >= 0 && host_.shownPercent_ < 0);
  // The panel takes about a second: not more often than that, however fast the network is.
  if (!(step && now - host_.shownAt_ >= 1000) && now - host_.shownAt_ < REDRAW_EVERY_MS) return;
  if (percent == host_.shownPercent_) return;
  {
    RenderLock lock(host_);
    host_.percent_ = percent;
  }
  host_.shownPercent_ = percent;
  host_.shownAt_ = now;
  host_.requestUpdate(true);
}

bool AudioTransferActivity::Run::cancelled() {
  host_.pump();
  return host_.cancel_;
}

HttpDownloader::DownloadError AudioTransferActivity::Run::save(const std::string& url, const std::string& path,
                                                               const bool resume, const int from, const int to,
                                                               const std::vector<HttpDownloader::Header>& headers) {
  const auto onProgress = [this, from, to](const size_t done, const size_t total) {
    progress(total > 0 ? from + static_cast<int>(static_cast<uint64_t>(done) * (to - from) / total) : -1);
  };
  return resume ? HttpDownloader::downloadToFileResumable(url, path, onProgress, &host_.cancel_)
                : HttpDownloader::downloadToFile(url, path, onProgress, &host_.cancel_, {}, {}, headers);
}

void AudioTransferActivity::render(RenderLock&&) {
  renderer.clearScreen();
  if (state_ == State::Running) {
    GUI.drawActionHeader(renderer, header_.c_str(), {&icon_k_x});
  } else {
    GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer), header_.c_str());
  }
  if (state_ == State::Ended) {
    drawMessageScreen(renderer, endIcon_, title_.c_str(), item_.c_str(), true);
  } else {
    const Rect area = statusMessageArea(renderer);
    const bool bar = percent_ >= 0;
    const int y = drawStatusMessage(renderer, area, title_.c_str(), item_.c_str(),
                                    bar ? statusProgressReserve(renderer) : 0, MessageIcon::Cloud);
    if (bar) drawStatusProgress(renderer, area, y, percent_);
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

