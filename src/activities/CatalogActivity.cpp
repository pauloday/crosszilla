#include "CatalogActivity.h"

#include <Arduino.h>
#include <FontCacheManager.h>
#include <FreeInkUIIcon.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include "MappedInputManager.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/CatalogScreens.h"
#include "components/InputFeedback.h"
#include "components/StatusLine.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "components/icons/search32.h"

void CatalogActivity::onEnter() {
  UiListActivity::onEnter();
  app.on(ACTION_SEARCH, &CatalogActivity::onSearchEvent, this);
  app.on(ACTION_CANCEL, &CatalogActivity::onCancelEvent, this);
}

void CatalogActivity::onExit() {
  if (ownsStatusLine) statusline::clear();
  ownsStatusLine = false;
  Activity::onExit();
  if (WiFi.getMode() != WIFI_MODE_NULL) {
    WiFi.disconnect(false);
    delay(30);
    if (exitToSettings) {
      silentRestartToSettingsList();
    } else {
      silentRestart();
    }
  }
}

bool CatalogActivity::wifiConnected() {
  return WiFi.status() == WL_CONNECTED && WiFi.localIP() != IPAddress(0, 0, 0, 0);
}

BaseTheme::EmptyIcon CatalogActivity::errorIconFor(const StrId message) const {
  switch (message) {
    case StrId::STR_SET_CREDENTIALS_FIRST:
    case StrId::STR_OPDS_AUTH_FAILED:
    case StrId::STR_FEED_UNAUTHORIZED:
    case StrId::STR_PLUGIN_AUTH_FAILED:
      return BaseTheme::EmptyIcon::Lock;
    case StrId::STR_WIFI_CONN_FAILED:
      return BaseTheme::EmptyIcon::WifiFailed;
    case StrId::STR_NO_ENTRIES:
      return BaseTheme::EmptyIcon::List;
    case StrId::STR_PLUGIN_MANIFEST_INVALID:
      return BaseTheme::EmptyIcon::Plugins;
    default:
      return BaseTheme::EmptyIcon::Cloud;
  }
}

void CatalogActivity::fail(const StrId message, const std::string& detail) {
  errorIcon = errorIconFor(message);
  state = State::ERROR;
  // One assignment: a render may read errorMessage once the state is ERROR.
  errorMessage = detail.empty() ? std::string(I18N.get(message)) : std::string(I18N.get(message)) + " (" + detail + ")";
  requestUpdate();
}

void CatalogActivity::beginLoading() {
  state = State::LOADING;
  statusMessage = tr(STR_LOADING);
  requestUpdate(true);
}

void CatalogActivity::checkAndConnectWifi() {
  if (wifiConnected())
    startBrowse();
  else
    launchWifiSelection();
}

void CatalogActivity::launchWifiSelection() {
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    LOG_ERR("CAT", "OOM: Wi-Fi selection");
    fail(StrId::STR_MEMORY_ERROR);
    return;
  }
  state = State::WIFI_SELECTION;
  requestUpdate();
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    if (result.isCancelled)
      wifiSelectionCancelled();
    else
      startBrowse();
  });
}

void CatalogActivity::wifiSelectionCancelled() { fail(StrId::STR_WIFI_CONN_FAILED); }

void CatalogActivity::launchSearch() {
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_SEARCH), searchPrefill());
  if (!keyboard) {
    LOG_ERR("CAT", "OOM: search keyboard");
    fail(StrId::STR_MEMORY_ERROR);
    return;
  }
  state = State::SEARCH_INPUT;
  requestUpdate();
  startActivityForResult(std::move(keyboard), [this](const ActivityResult& result) {
    state = State::BROWSING;
    if (!result.isCancelled)
      performSearch(std::get<KeyboardResult>(result.data).text);
    else
      requestUpdate();
  });
}

void CatalogActivity::onSearchEvent(const freeink::ui::ActionEvent&, void* user) {
  auto* self = static_cast<CatalogActivity*>(user);
  if (self->state != State::BROWSING || !self->hasSearch()) return;
  self->app.clearTapFlash();
  self->launchSearch();
}

void CatalogActivity::onCancelEvent(const freeink::ui::ActionEvent&, void* user) {
  auto* self = static_cast<CatalogActivity*>(user);
  if (self->state != State::DOWNLOADING) return;
  self->app.clearTapFlash();
  self->cancelDownload = true;
}

bool CatalogActivity::handleCustomInput() {
  if (state == State::WIFI_SELECTION || state == State::SEARCH_INPUT || state == State::DOWNLOADING) return true;
  if (state == State::ERROR) {
    // Back first: a header back tap is also a screen tap, which means Retry here.
    int x = 0, y = 0;
    if (UITheme::getInstance().isKaft()) {
      // Kaft shows a Retry button: only it (or Confirm) retries, a tap elsewhere does nothing.
      const StatusConfirm answer = statusConfirmInput(renderer, mappedInput);
      if (answer == StatusConfirm::Cancel) {
        onBackButton();
      } else if (answer == StatusConfirm::Confirm) {
        if (wifiConnected())
          retryBrowse();
        else
          launchWifiSelection();
      }
      return true;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      onBackButton();
    } else if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) || mappedInput.wasScreenTapped(x, y)) {
      if (wifiConnected())
        retryBrowse();
      else
        launchWifiSelection();
    }
    return true;
  }
  if (state == State::CHECK_WIFI || state == State::LOADING) {
    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) onBackButton();
    return true;
  }
  // Previous on a searchable list's top row opens search on release. Lists
  // move on press, so latch that press instead of stepping; holding still
  // pages (navigateButtons() drops the latch when the selection moves).
  if (mappedInput.wasPressed(MappedInputManager::Button::NavPrevious)) {
    searchPending = state == State::BROWSING && hasSearch() && nav.selected == 0;
    return searchPending;
  }
  if (searchPending && mappedInput.wasReleased(MappedInputManager::Button::NavPrevious)) {
    searchPending = false;
    launchSearch();
    return true;
  }
  return false;
}

void CatalogActivity::navigateButtons() {
  const int before = nav.selected;
  UiListActivity::navigateButtons();
  if (nav.selected != before) searchPending = false;
}

void CatalogActivity::beginDownload(const std::string& title) {
  state = State::DOWNLOADING;
  statusMessage = title;
  downloadProgress = downloadTotal = 0;
  cancelDownload = goHomeAfterCancel = false;
  requestUpdate(true);
}

void CatalogActivity::onDownloadProgress(const size_t downloaded, const size_t total) {
  downloadProgress = downloaded;
  downloadTotal = total;
  // Home cancels immediately; other configured actions are deferred to the
  // next main-loop pass by the transfer input pump.
  mappedInput.update(true);
  inputfeedback::pressTarget(renderer, mappedInput);
  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) cancelDownload = true;
  if (mappedInput.wasHomeGesture()) cancelDownload = goHomeAfterCancel = true;
  if (UITheme::getInstance().isKaft()) {
    // The Kaft download screen's Cancel is drawn, not a ui-kit button.
    int tx = 0, ty = 0;
    if (mappedInput.wasScreenTapped(tx, ty)) {
      const Rect b = statusButtonRect(renderer);
      if (tx >= b.x && tx < b.x + b.width && ty >= b.y && ty < b.y + b.height) cancelDownload = true;
    }
  }
  routeTouch(mappedInput);
  const int percent = total > 0 ? static_cast<int>(static_cast<uint64_t>(downloaded) * 100 / total) : 0;
  const unsigned long now = millis();
  if (percent >= 100 || lastRenderedPercent < 0 || percent >= lastRenderedPercent + 5 ||
      now - lastProgressUpdateMs >= 5000) {
    lastRenderedPercent = percent;
    lastProgressUpdateMs = now;
    requestUpdate(true);
  }
}

HttpDownloader::DownloadError CatalogActivity::downloadFile(const std::string& url, const std::string& dest,
                                                            const std::string& user, const std::string& password,
                                                            const std::vector<HttpDownloader::Header>& headers,
                                                            const std::string* postBody, const char* postContentType) {
  downloadProgress = downloadTotal = 0;
  lastDownloadStatus = 0;
  lastRenderedPercent = -1;
  lastProgressUpdateMs = 0;
  // Rebuildable SD-font caches can hold tens of KB the TLS session needs for
  // a multi-MB file; release them up front (they repopulate on demand) and
  // refuse to start below the floor. A doomed transfer otherwise dies
  // mid-stream with MEMORY_E, or abort()s on an interior allocation.
  if (auto* fcm = renderer.getFontCacheManager()) fcm->releaseSdFontCaches();
  if (ESP.getFreeHeap() < HttpDownloader::MIN_TLS_FREE_HEAP ||
      ESP.getMaxAllocHeap() < HttpDownloader::MIN_TLS_MAX_ALLOC) {
    LOG_ERR("CAT", "Low heap for download (%u free, %u max block)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    return HttpDownloader::HTTP_ERROR;
  }
  if (postBody) {
    return HttpDownloader::postToFile(
        url, *postBody, postContentType ? postContentType : "application/octet-stream", dest,
        [this](size_t downloaded, size_t total) { onDownloadProgress(downloaded, total); }, &cancelDownload);
  }
  const auto result = HttpDownloader::downloadToFile(
      url, dest, [this](size_t downloaded, size_t total) { onDownloadProgress(downloaded, total); }, &cancelDownload,
      user, password, headers);
  // lastStatus() is only fresh when this request reached the server.
  if (result == HttpDownloader::HTTP_ERROR || result == HttpDownloader::UNAUTHORIZED) {
    lastDownloadStatus = HttpDownloader::lastStatus();
  }
  return result;
}

void CatalogActivity::finishDownload(const HttpDownloader::DownloadError result, const std::string& detail) {
  if (result == HttpDownloader::ABORTED && goHomeAfterCancel) {
    onGoHome();
  } else if (result == HttpDownloader::OK || result == HttpDownloader::ABORTED) {
    downloadFinished(result == HttpDownloader::ABORTED);
  } else {
    LOG_ERR("CAT", "Download failed: %d %s", static_cast<int>(result), detail.c_str());
    fail(StrId::STR_DOWNLOAD_FAILED, detail);
  }
}

// Kaft has no loading screen: while the catalog connects or loads, the message shows in the header's
// status line (without the trailing "...") over an empty page.
bool CatalogActivity::kaftLoading() const {
  return UITheme::getInstance().isKaft() && (state == State::CHECK_WIFI || state == State::LOADING);
}

void CatalogActivity::syncStatusLine() {
  if (kaftLoading()) {
    std::string text = statusMessage;
    while (!text.empty() && text.back() == '.') text.pop_back();
    if (text.size() >= 3 && text.compare(text.size() - 3, 3, "\xE2\x80\xA6") == 0) text.resize(text.size() - 3);
    statusline::set(text.c_str());
    ownsStatusLine = true;
  } else if (ownsStatusLine) {
    statusline::clear();
    ownsStatusLine = false;
  }
}

void CatalogActivity::dropStatusLine() {
  if (ownsStatusLine) statusline::clear();
  ownsStatusLine = false;
}

void CatalogActivity::render(RenderLock&& lock) {
  const auto visit = state == State::DOWNLOADING ? activityManager.visit() : 0;
  if (!visit || downloadVisit != visit) {
    downloadVisit = 0;
    UiListActivity::render(std::move(lock));
    downloadVisit = visit;
    return;
  }

  // The cancel button moves when a transfer switches from byte count to bar.
  const auto margin = catalogContentMargin();
  const int width = renderer.getScreenWidth();
  const int height = renderer.getScreenHeight() - margin.top - margin.bottom;
  renderer.fillRect(0, margin.top, width, height, false);
  renderUi();
  renderer.displayWindow(0, margin.top, width, height);
}

void CatalogActivity::screenHeader(UiScreen& screen, const char* title) {
  if (downloadVisit) {
    screen.setContentMarginFromScreen(catalogContentMargin());
    return;
  }
  syncStatusLine();
  const bool search = state == State::BROWSING && hasSearch();
  catalogScreenHeader(screen, renderer, title,
                      search ? freeink::ui::bitmapFromIcon(icon_search_32) : freeink::ui::BitmapRef{},
                      search ? ACTION_SEARCH : freeink::ui::NO_ACTION);
}

bool CatalogActivity::buildStatusScreen(UiScreen& screen, const bool boldError, const bool showDownloadTotal) {
  switch (state) {
    case State::DOWNLOADING:
      if (UITheme::getInstance().isKaft()) {
        // As the firmware update's "Updating" screen, under a cloud icon: title, item, bar, and Cancel in
        // the bottom band.
        const Rect area = statusMessageArea(renderer, true);
        const int y = drawStatusMessage(renderer, area, tr(STR_DOWNLOADING), statusMessage.c_str(),
                                        downloadTotal > 0 ? statusProgressReserve(renderer) : 0, MessageIcon::Cloud);
        if (downloadTotal > 0) {
          drawStatusProgress(renderer, area, y,
                             static_cast<int>(static_cast<uint64_t>(downloadProgress) * 100 / downloadTotal));
        }
        drawStatusButton(renderer, tr(STR_CANCEL));
        break;
      }
      catalogDownloadScreen(screen, statusMessage.c_str(), downloadProgress, showDownloadTotal ? downloadTotal : 0,
                            ACTION_CANCEL);
      break;
    case State::ERROR:
      if (UITheme::getInstance().isKaft()) {
        drawMessageScreen(renderer, errorIcon, tr(STR_ERROR_TITLE), errorMessage.c_str(), tr(STR_RETRY), true);
        break;
      }
      if (mappedInput.hasTouch()) {
        catalogCenteredBlock(screen, {{tr(STR_ERROR_MSG), boldError}, {errorMessage.c_str()}, {tr(STR_TAP_TO_RETRY)}});
      } else {
        catalogCenteredBlock(screen, {{tr(STR_ERROR_MSG), boldError}, {errorMessage.c_str()}});
      }
      break;
    case State::CHECK_WIFI:
    case State::WIFI_SELECTION:
    case State::SEARCH_INPUT:
    case State::LOADING:
      if (kaftLoading()) break;  // the status line carries it
      screen.centeredText(statusMessage.c_str(), screen.theme().bodyText);
      break;
    default:
      return false;
  }
  return true;
}
