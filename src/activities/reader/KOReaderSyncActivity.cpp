#include "KOReaderSyncActivity.h"

#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <TrustedTime.h>
#include <WiFi.h>
#include <esp_wifi.h>

#include <algorithm>
#include <cassert>

#include "Epub/Section.h"
#include "EpubReaderUtils.h"
#include "KOReaderCredentialStore.h"
#include "MappedInputManager.h"
#include "ProgressComparison.h"
#include "ReaderUtils.h"
#include "SilentRestart.h"
#include "activities/ActivityManager.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/FocusVisibility.h"
#include "components/StatusLine.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "components/theme/Theme.h"
#include "fontIds.h"
#include "network/WifiPowerSaveGuard.h"
#include "sync/SyncEngine.h"
#include "util/PluginEvents.h"
#include "util/PluginHttp.h"

namespace fui = freeink::ui;

namespace {
// One action id for both interactive states: the compare rows (SHOWING_RESULT)
// and the upload button (NO_REMOTE_PROGRESS) never coexist, so state
// disambiguates them in the handler.
constexpr fui::ActionId ACTION_ROW = 1;
}  // namespace

KOReaderSyncActivity::KOReaderSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                           const std::string& epubPath, CrossPointPosition localPosition,
                                           SavedProgressPosition localKoPos, std::string localChapterName,
                                           const bool pluginEventsOnly)
    : Activity("KOReaderSync", renderer, mappedInput),
      UiAppHost(renderer),
      epubPath(epubPath),
      localChapterName(std::move(localChapterName)),
      localPosition(localPosition),
      remoteProgress{},
      remotePosition{},
      localProgress(std::move(localKoPos)),
      pluginEventsOnly(pluginEventsOnly) {}

void KOReaderSyncActivity::ensureEpubLoaded() {
  if (!epub) {
    LOG_DBG("KOSync", "Loading epub for progress mapping (heap: %u)", (unsigned)ESP.getFreeHeap());
    epub = std::make_shared<Epub>(epubPath, "/.crosspoint");
    epub->setupCacheDir();
    // Load metadata only (no CSS needed for progress mapping, don't rebuild if cache is missing).
    if (!epub->load(false, true)) {
      LOG_ERR("KOSync", "Failed to load epub for progress mapping");
      epub.reset();
      return;
    }
    LOG_DBG("KOSync", "Epub loaded (heap: %u)", (unsigned)ESP.getFreeHeap());
  }
}

void KOReaderSyncActivity::saveProgressAndReturn(int spineIndex, int page) {
  // epub is guaranteed non-null here: ensureEpubLoaded() was called in performSync() before
  // SHOWING_RESULT state is entered, and this method is only called from that state.
  assert(epub);
  std::optional<uint32_t> offset;
  if (remotePosition.hasVisibleTextOffset && remotePosition.spineIndex == spineIndex) {
    offset = remotePosition.visibleTextOffset;
  }
  if (!EpubReaderUtils::saveProgress(*epub, spineIndex, page, 0, offset)) {
    {
      RenderLock lock(*this);
      state = SYNC_FAILED;
      statusMessage = tr(STR_SAVE_PROGRESS_FAILED);
    }
    requestUpdate(true);
    return;
  }
  returnToReader();
}

void KOReaderSyncActivity::returnToReader() { activityManager.goToReader(epubPath); }

bool KOReaderSyncActivity::smartSyncEnabled() const {
  return KOREADER_STORE.getSyncBehavior() == KOReaderSyncBehavior::SMART;
}

void KOReaderSyncActivity::markAutoReturn() { autoReturnAt = millis() + AUTO_RETURN_DELAY_MS; }

// Moves to `next` and paints the message now (the work that follows blocks the main loop). The
// render lock is taken here, never inside render().
void KOReaderSyncActivity::showStatus(const State next, const char* text, const statusline::Tone tone) {
  RenderLock lock(*this);
  state = next;
  statusline::show(renderer, text, tone, statusInHeader ? statusline::Where::Header : statusline::Where::Reader);
}

// Done: "Synced" for a moment, then back to the reader. (Leaving restarts the firmware, so the
// note cannot outlive this activity; the short delay is what shows it.)
void KOReaderSyncActivity::completeAlreadySynced() {
  showStatus(SYNC_COMPLETE, tr(STR_STATUS_SYNCED), statusline::Tone::Note);
  markAutoReturn();
}

void KOReaderSyncActivity::onWifiSelectionComplete(const bool success) {
  if (!success) {
    LOG_DBG("KOSync", "WiFi connection failed, exiting");
    returnToReader();
    return;
  }

  LOG_DBG("KOSync", "WiFi connected, starting sync");

  // Keep the station fully awake for the short sync transaction. The web server
  // does the same because ESP32 modem sleep can introduce multi-second network
  // stalls that surface as HTTP timeouts. WiFi is torn down when this activity exits.
  WiFi.setSleep(false);
  LOG_DBG("KOSync", "WiFi sleep disabled for sync");

  showStatus(SYNCING, tr(STR_STATUS_SYNCING), statusline::Tone::Working);

  if (pluginEventsOnly) {
    pluginevents::drain(&renderer);
    completeAlreadySynced();
    return;
  }

  // KOSync requests from CrossPoint do not include a client timestamp.
  performSync();
}

void KOReaderSyncActivity::performSync() {
  WifiPowerSaveGuard psGuard;
  // The "Syncing" status line (shown by the caller) covers the whole exchange.
  syncEngine::Pull pull;
  {
    pull = syncEngine::pull(epubPath, smartSyncEnabled());
  }
  documentHash = pull.documentHash;
  if (documentHash.empty() || !pull.extensionsSynced) {
    {
      RenderLock lock(*this);
      state = SYNC_FAILED;
      statusMessage = documentHash.empty() ? tr(STR_HASH_FAILED) : tr(STR_CLIPPING_SYNC_FAILED);
    }
    requestUpdate(true);
    return;
  }
  const std::string primaryHash = documentHash;
  const KOReaderSyncClient::Error result = pull.result;
  remoteProgress = std::move(pull.remote);
  const bool hasAlternateProgress = pull.alternate.has_value();
  KOReaderProgress alternateProgress;
  if (hasAlternateProgress) alternateProgress = std::move(*pull.alternate);
  LOG_DBG("KOSync", "Remote: result=%d doc=%s local=%.6f remote=%.6f xpath=%s", result, documentHash.c_str(),
          localProgress.percentage, remoteProgress.percentage, remoteProgress.progress.c_str());

  if (result == KOReaderSyncClient::NOT_FOUND) {
    if (smartSyncEnabled()) {
      LOG_DBG("KOSync", "Smart sync: no remote progress found for known document hashes; uploading local %.6f",
              localProgress.percentage);
      performUpload();
      return;
    }

    // No remote progress - offer to upload
    {
      RenderLock lock(*this);
      state = NO_REMOTE_PROGRESS;
      hasRemoteProgress = false;
    }
    requestUpdate(true);
    return;
  }

  if (result != KOReaderSyncClient::OK) {
    {
      RenderLock lock(*this);
      state = SYNC_FAILED;
      statusMessage = KOReaderSyncClient::errorString(result);
    }
    requestUpdate(true);
    return;
  }

  // Epub was released before sync to free RAM for the TLS handshake — reload it now.
  hasRemoteProgress = true;
  ensureEpubLoaded();
  if (!epub) {
    {
      RenderLock lock(*this);
      state = SYNC_FAILED;
      statusMessage = "";
    }
    requestUpdate(true);
    return;
  }

  {
    RenderLock lock;
    GfxRenderer::FrameBufferLoan loan(renderer);

    const auto mapRemoteProgress = [&](const KOReaderProgress& progress) {
      // The standard KOReader progress XPath is the authoritative content anchor.
      // The CrossPoint server's existing rich page hints remain a legacy fallback.
      const SavedProgressPosition koPos = {progress.progress, progress.percentage};
      CrossPointPosition mapped =
          ProgressMapper::toCrossPoint(epub, koPos, renderer, localPosition.spineIndex, localPosition.totalPages);
      if (!mapped.hasVisibleTextOffset && progress.position.has_value()) {
        // toCrossPoint above already tried koPos.xpath; if the rich position carries the same XPath,
        // tell fromRichPosition to skip re-resolving it and use its page hints directly.
        const bool sameXPath = progress.position->xpath == progress.progress;
        if (const auto richMapped = ProgressMapper::fromRichPosition(epub, *progress.position, renderer, sameXPath)) {
          mapped = *richMapped;
        }
      }
      return mapped;
    };

    remotePosition = mapRemoteProgress(remoteProgress);
    if (hasAlternateProgress) {
      const CrossPointPosition alternatePosition = mapRemoteProgress(alternateProgress);
      if (selectRemoteRecord(remotePosition, remoteProgress.percentage, alternatePosition,
                             alternateProgress.percentage) == RemoteRecordChoice::Alternate) {
        remoteProgress = std::move(alternateProgress);
        remotePosition = alternatePosition;
        LOG_DBG("KOSync", "Selected alternate remote record after mapped-position comparison");
      } else {
        LOG_DBG("KOSync", "Kept primary remote record after mapped-position comparison");
      }
    }
  }

  const ProgressComparison comparison =
      compareProgress(localPosition, localProgress.percentage, remotePosition, remoteProgress.percentage);
  if (smartSyncEnabled()) {
    LOG_DBG("KOSync", "Smart decision: doc=%s result=%d local=%.6f remote=%.6f remoteXpath=%s mapped=%d/%d",
            primaryHash.c_str(), static_cast<int>(comparison), localProgress.percentage, remoteProgress.percentage,
            remoteProgress.progress.c_str(), remotePosition.spineIndex, remotePosition.pageNumber);
    switch (comparison) {
      case ProgressComparison::Synchronized:
        completeAlreadySynced();
        return;
      case ProgressComparison::LocalAhead:
        performUpload();
        return;
      case ProgressComparison::RemoteAhead:
        saveProgressAndReturn(remotePosition.spineIndex, remotePosition.pageNumber);
        return;
      case ProgressComparison::Unknown:
        LOG_DBG("KOSync", "Smart sync comparison unknown; opening manual selection");
        break;
    }
  }

  // localProgress was pre-computed in EpubReaderActivity before the Epub was released.
  {
    RenderLock lock(*this);
    state = SHOWING_RESULT;

    selectedOption = comparison == ProgressComparison::LocalAhead ? 1 : 0;
  }
  requestUpdate(true);
}

void KOReaderSyncActivity::performUpload() {
  if (state == SYNCING) {
    // Smart sync: "Syncing" is already on the panel.
    RenderLock lock(*this);
    state = UPLOADING;
  } else {
    // From a full screen the user acted on: the message goes in that screen's header row.
    statusInHeader = true;
    showStatus(UPLOADING, tr(STR_STATUS_SYNCING), statusline::Tone::Working);
  }

  // The Epub is released before the sync network calls and is only reloaded on the
  // remote-progress path (performSync). When uploading from NO_REMOTE_PROGRESS the
  // Epub is still null, so reload it here for the metadata.
  if (KOREADER_STORE.getSendMetadata()) ensureEpubLoaded();
  // localProgress was pre-computed in EpubReaderActivity before the Epub was released.
  const KOReaderProgress progress =
      syncEngine::localProgress(documentHash, epubPath, epub.get(), localPosition, localProgress);

  // Release the Epub before the network call so the TLS handshake has enough free heap
  // (consistent with the release-before-sync pattern in performSync); nothing below needs it.
  epub.reset();

  KOReaderSyncClient::Error result;
  {
    // Restore power-save before esp_wifi_stop below; set_ps on a stopped radio fails.
    WifiPowerSaveGuard psGuard;
    result = syncEngine::push(progress);
  }

  // Drop the radio while user reads the result; full teardown happens at silent reboot.
  esp_wifi_stop();

  if (result != KOReaderSyncClient::OK) {
    {
      RenderLock lock(*this);
      state = SYNC_FAILED;
      statusMessage = KOReaderSyncClient::errorString(result);
    }
    requestUpdate();
    return;
  }

  completeAlreadySynced();
}

void KOReaderSyncActivity::onEnter() {
  Activity::onEnter();
  ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);

  resetUi();
  app.on(ACTION_ROW, &KOReaderSyncActivity::onResultRow, this);
  app.setScreen(&KOReaderSyncActivity::resultScreen, this);

  // Check for credentials first (plugin-events-only mode needs none).
  if (!pluginEventsOnly && !KOREADER_STORE.hasCredentials()) {
    state = NO_CREDENTIALS;
    requestUpdate();
    return;
  }

  // Past this point every path uses WiFi.
  wifiActivated = true;

  // Check if already connected (e.g. from settings page auth)
  if (WiFi.status() == WL_CONNECTED) {
    LOG_DBG("KOSync", "Already connected to WiFi");
    onWifiSelectionComplete(true);
    return;
  }

  // Launch WiFi selection subactivity
  LOG_DBG("KOSync", "Launching WifiSelectionActivity...");
  startActivityForResult(std::make_unique<WifiSelectionActivity>(renderer, mappedInput, /*autoConnect=*/true,
                                                                 /*statusOverReader=*/!statusInHeader),
                         [this](const ActivityResult& result) { onWifiSelectionComplete(!result.isCancelled); });
}

void KOReaderSyncActivity::onExit() {
  Activity::onExit();
  statusline::dropScreen();

  if (wifiActivated) {
    WiFi.disconnect(false);
    delay(30);
    silentRestartToReader();
  }
}

void KOReaderSyncActivity::chooseResultOption() {
  if (selectedOption == 0) {
    saveProgressAndReturn(remotePosition.spineIndex, remotePosition.pageNumber);
  } else {
    performUpload();
  }
}

void KOReaderSyncActivity::startUpload() {
  if (documentHash.empty()) {
    documentHash = syncEngine::documentId(epubPath);
  }
  performUpload();
}

void KOReaderSyncActivity::onResultRow(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<KOReaderSyncActivity*>(user);
  // Activation leaves this screen (applies/uploads); drop the flash so it does
  // not ghost onto the next paint.
  self->app.clearTapFlash();
  if (self->state == SHOWING_RESULT) {
    if (event.value < 0 || event.value > 1) return;
    self->selectedOption = event.value;
    self->chooseResultOption();
  } else if (self->state == NO_REMOTE_PROGRESS) {
    self->startUpload();
  }
}

void KOReaderSyncActivity::resultScreen(UiScreen& screen, void* user) {
  static_cast<KOReaderSyncActivity*>(user)->buildResultScreen(screen);
}

void KOReaderSyncActivity::buildResultScreen(UiScreen& screen) {
  if (state == SHOWING_RESULT) {
    // The two blocks are drawn in drawResult(); here their buttons take taps.
    for (int i = 0; i < 2; ++i) {
      const Rect& r = resultButtons[i];
      screen.frame().hit(fui::Rect{static_cast<int16_t>(r.x), static_cast<int16_t>(r.y),
                                   static_cast<int16_t>(r.width), static_cast<int16_t>(r.height)},
                         ACTION_ROW, static_cast<int16_t>(i), fui::InputTouch);
    }
    return;
  }
  if (state == NO_REMOTE_PROGRESS) {
    // render() draws the message and its button; the button takes the tap.
    const Rect r = statusButtonRect(renderer);
    screen.frame().hit(fui::Rect{static_cast<int16_t>(r.x), static_cast<int16_t>(r.y), static_cast<int16_t>(r.width),
                                 static_cast<int16_t>(r.height)},
                       ACTION_ROW, 0, fui::InputTouch);
  }
}

// Figma "Sync: progress found" (484:30359): the remote and the local position as two blocks, each with its
// own button. The remote block is titled with the other device's name when it sent one.
void KOReaderSyncActivity::drawResult() {
  const int remoteTocIndex = epub->getTocIndexForSpineIndex(remotePosition.spineIndex);
  const std::string remoteChapter =
      (remoteTocIndex >= 0) ? epub->getTocItem(remoteTocIndex).title
                            : (std::string(tr(STR_SECTION_PREFIX)) + std::to_string(remotePosition.spineIndex + 1));
  const std::string localChapter =
      localChapterName.empty() ? std::string(tr(STR_SECTION_PREFIX)) + std::to_string(localPosition.spineIndex + 1)
                               : localChapterName;
  char remotePage[32];
  char remoteOverall[32];
  char localPage[32];
  char localOverall[32];
  snprintf(remotePage, sizeof(remotePage), tr(STR_SYNC_PAGE), remotePosition.pageNumber + 1);
  snprintf(remoteOverall, sizeof(remoteOverall), tr(STR_SYNC_OVERALL), remoteProgress.percentage * 100);
  snprintf(localPage, sizeof(localPage), tr(STR_SYNC_PAGE_OF_TOTAL), localPosition.pageNumber + 1,
           localPosition.totalPages);
  snprintf(localOverall, sizeof(localOverall), tr(STR_SYNC_OVERALL), localProgress.percentage * 100);
  const char* remoteLines[3] = {remoteChapter.c_str(), remotePage, remoteOverall};
  const char* localLines[3] = {localChapter.c_str(), localPage, localOverall};

  const Rect content = UITheme::getContentArea(renderer);
  const Rect header = UITheme::getHeaderRect(renderer);
  int y = header.y + header.height;
  const bool cursor = !focusvis::hidden();
  const char* remoteTitle = remoteProgress.device.empty() ? tr(STR_REMOTE_LABEL) : remoteProgress.device.c_str();
  y += syncBlock(renderer, Rect(content.x, y, content.width, renderer.getScreenHeight() - y), UIIcon::Globe,
                 remoteTitle, remoteLines, 3, tr(STR_APPLY_REMOTE), cursor && selectedOption == 0, resultButtons[0]);
  syncBlock(renderer, Rect(content.x, y, content.width, renderer.getScreenHeight() - y), UIIcon::Device,
            tr(STR_LOCAL_LABEL), localLines, 3, tr(STR_UPLOAD_LOCAL), cursor && selectedOption == 1, resultButtons[1]);
}

void KOReaderSyncActivity::render(RenderLock&&) {
  // Syncing and Synced are status lines: draw nothing, so the screen below stays on the panel.
  // Return before clearScreen() for the same reason.
  if (isQuietState()) return;
  statusline::clear();  // a full screen (choice, failure): the header row shows the clock again
  statusline::dropScreen();  // the kept reader screen is no longer what the panel shows

  renderer.clearScreen();

  Rect screen = UITheme::getContentArea(renderer);

  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer),
                 state == SHOWING_RESULT ? tr(STR_PROGRESS_FOUND) : tr(STR_KOREADER_SYNC));

  int top = screen.y + screen.height / 2 - 40;
  if (state == NO_CREDENTIALS) {
    UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top, tr(STR_NO_CREDENTIALS_MSG), true,
                              EpdFontFamily::BOLD);
    UITheme::drawCenteredText(renderer, screen, UI_10_FONT_ID, top + 40, tr(STR_KOREADER_SETUP_HINT), true,
                              EpdFontFamily::BOLD);

    renderer.displayBuffer();
    return;
  }

  if (state == SHOWING_RESULT) {
    drawResult();
    renderUi();

    renderer.displayBuffer();
    return;
  }

  if (state == NO_REMOTE_PROGRESS) {
    // Prompt text + upload button render through the FreeInkApp (the message screen, with the
    // button's tap registered by buildResultScreen).
    drawMessageScreen(renderer, MessageIcon::CrossPoint, tr(STR_NO_REMOTE_MSG), tr(STR_UPLOAD_PROMPT),
                      tr(STR_UPLOAD_LOCAL), true);
    renderUi();

    renderer.displayBuffer();
    return;
  }

  if (state == SYNC_FAILED) {
    drawMessageScreen(renderer, MessageIcon::Sync, tr(STR_SYNC_FAILED_MSG), statusMessage.c_str(), nullptr, true);
    renderer.displayBuffer();
    return;
  }
}

void KOReaderSyncActivity::loop() {
  if (state == NO_CREDENTIALS || state == SYNC_FAILED || state == UPLOAD_COMPLETE || state == SYNC_COMPLETE) {
    if (autoReturnAt != 0 && millis() >= autoReturnAt) {
      returnToReader();
      return;
    }
    if (mappedInput.wasReleased(MappedInputManager::Button::Back) ||
        mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      returnToReader();
    }
    return;
  }

  if (state == SHOWING_RESULT) {
    // Touch goes through the FreeInkApp: render() registered the compare rows;
    // route the snapshot and let onResultRow apply/upload on tap.
    const auto route = routeTouch(mappedInput);
    if (route.routed && app.invalidated()) requestUpdate();
    if (route) return;  // dispatched to onResultRow

    // Navigate the two options with physical buttons.
    if (mappedInput.wasReleased(MappedInputManager::Button::Up) ||
        mappedInput.wasReleased(MappedInputManager::Button::Left) ||
        mappedInput.wasReleased(MappedInputManager::Button::Down) ||
        mappedInput.wasReleased(MappedInputManager::Button::Right)) {
      selectedOption = (selectedOption + 1) % 2;  // Wrap around among 2 options
      requestUpdate();
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      chooseResultOption();
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      returnToReader();
    }
    return;
  }

  if (state == NO_REMOTE_PROGRESS) {
    // Touch goes through the FreeInkApp: render() registered the upload button.
    const auto route = routeTouch(mappedInput);
    if (route.routed && app.invalidated()) requestUpdate();
    if (route) return;  // dispatched to onResultRow -> startUpload

    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
      startUpload();
    }

    if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
      returnToReader();
    }
    return;
  }
}
