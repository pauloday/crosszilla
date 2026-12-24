#include "ActivityManager.h"

#include <BlePageTurner.h>
#include <BoardConfig.h>
#include <FontCacheManager.h>
#include <FsHelpers.h>
#include <HalDisplay.h>
#include <HalPowerManager.h>
#include <Memory.h>
#include <VectorFontSupport.h>

#include <algorithm>

#include "Activity.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "HapticFeedback.h"
#include "OpdsServerStore.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "audio/AudioHomeActivity.h"
#include "audio/AudioService.h"
#include "audio/NotesActivity.h"
#include "boot_sleep/BootActivity.h"
#include "boot_sleep/SleepActivity.h"
#include "browser/OpdsBookBrowserActivity.h"
#include "components/HeaderBackTapTarget.h"
#include "components/InputFeedback.h"
#include "components/OptionPopup.h"
#include "components/StripTapTarget.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "home/CrashActivity.h"
#include "home/FileBrowserActivity.h"
#include "library/LibraryListActivity.h"
#include "map/OfflineMapActivity.h"
#include "network/CrossPointWebServerActivity.h"
#include "network/UsbDriveActivity.h"
#include "plugins/PluginCatalogActivity.h"
#include "reader/ReaderActivity.h"
#include "reader/RemoteTurnGate.h"
#include "settings/OpdsServerListActivity.h"
#include "settings/SettingsListActivity.h"
#include "util/BmpViewerActivity.h"
#include "util/FrontlightPanelActivity.h"
#include "util/FullScreenMessageActivity.h"
#include "wiki/WikiActivity.h"

static portMUX_TYPE activityManagerSpinlock = portMUX_INITIALIZER_UNLOCKED;

ActivityManager::ActivityManager(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : renderer(renderer), mappedInput(mappedInput), renderingMutex(xSemaphoreCreateMutex()) {
  assert(renderingMutex != nullptr && "Failed to create rendering mutex");
  stackActivities.reserve(10);
}

ActivityManager::~ActivityManager() { assert(false); /* should never be called */ }

void ActivityManager::begin() {
#if defined(configNUM_CORES) && configNUM_CORES > 1
  constexpr BaseType_t renderTaskCore = 1;
#else
  constexpr BaseType_t renderTaskCore = 0;
#endif
#if CROSSPOINT_VECTOR_FONTS
  // FreeType rasterization and bitmap UI fonts share this task. The bitmap
  // path peaks at 6.2KB (task high-water, S31). The vector-font chain — a
  // glyph fault during layout: expat + parser + layout frames plus the scan
  // converter's 4KB stack-resident FT_RENDER_POOL_SIZE band pool — measured
  // about 8KB on Xtensa boards and is unmeasured on RISC-V, where frames run
  // deeper. 16KB keeps headroom over both; measure the vector chain on this
  // architecture before trimming.
  constexpr uint32_t renderTaskStackBytes = 16384;
#else
  constexpr uint32_t renderTaskStackBytes = 8192;
#endif
  xTaskCreatePinnedToCore(&renderTaskTrampoline, "ActivityManagerRender",
                          renderTaskStackBytes,  // Stack size
                          this,                  // Parameters
                          1,                     // Priority
                          &renderTaskHandle,     // Task handle
                          renderTaskCore  // Keep long renders/cover decodes off CPU 0's idle watchdog when available
  );
  assert(renderTaskHandle != nullptr && "Failed to create render task");
}

void ActivityManager::renderTaskTrampoline(void* param) {
  auto* self = static_cast<ActivityManager*>(param);
  self->renderTaskLoop();
}

void ActivityManager::renderTaskLoop() {
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    // A tap whose action is about to finish takes one frame; a longer action shows its progress.
    bool waited = false;
    for (int i = 0; i < 30 && inputfeedback::working() && !waitingTaskHandle; ++i) {
      vTaskDelay(pdMS_TO_TICKS(10));
      waited = true;
    }
    if (waited) ulTaskNotifyTake(pdTRUE, 0);  // the frame below is the one the pass has asked for since
    // Acquire the lock before reading currentActivity to avoid a TOCTOU race
    // where the main task deletes the activity between the null-check and render().
    RenderLock lock;
    if (currentActivity && (waitingTaskHandle || !inputfeedback::framesWait())) {
      HalPowerManager::Lock powerLock;  // Ensure we don't go into low-power mode while rendering
      // Night mode is a global output polarity applied to every activity.
      // The sleep screen forces normal polarity itself (SleepActivity).
      display.setInverted(SETTINGS.screenInverted != 0);
#if CROSSPOINT_VECTOR_FONTS
      sdFontSystem.applyTextWeights();
#endif
      const uint32_t renderingVisit = screenVisit;
#if CROSSPOINT_GRAY_UI
      // Frames this render shows go out as 16-level images.
      const bool grayFrame = currentActivity->wantsGrayFrame() && renderer.beginGrayFrame();
#endif
      inputfeedback::restorePage(renderer);
      NavTabBar::beginFrame();
      navstrip::setHere(place());
      currentActivity->render(std::move(lock));
      StripTapTarget::dropStale(renderer.inkResetCount());
#if CROSSPOINT_GRAY_UI
      if (grayFrame) renderer.endGrayFrame();
#endif
      paintedVisit.store(renderingVisit, std::memory_order_release);
    }
    // Notify any task blocked in requestUpdateAndWait() that the render is done.
    TaskHandle_t waiter = nullptr;
    taskENTER_CRITICAL(&activityManagerSpinlock);
    waiter = waitingTaskHandle;
    waitingTaskHandle = nullptr;
    taskEXIT_CRITICAL(&activityManagerSpinlock);
    if (waiter) {
      xTaskNotify(waiter, 1, eIncrement);
    }
  }
}

void ActivityManager::loop() {
  int touchX = 0;
  int touchY = 0;
  inputfeedback::Pass feedbackPass(mappedInput.isScreenTouchHeld(touchX, touchY));
#if CROSSPOINT_VECTOR_FONTS
  if (sdFontSystem.uiTtfFailed()) {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock()) {
      sdFontSystem.recoverUiFont(renderer);
      refreshSharedUiThemeTokens(makeUiTarget(renderer));
      requestUpdate();
    }
  }
#endif
  if (mappedInput.consumeSuppressedRelease()) return;

  if (currentActivity && currentActivity->requiresExclusiveStorageLoop()) {
    currentActivity->loop();
    // An exclusive-storage activity must restart rather than navigate away:
    // processing a pending action here could re-enable filesystem users while
    // the USB host still owns the raw SD card.
    if (requestedUpdate.exchange(false) && renderTaskHandle) {
      xTaskNotify(renderTaskHandle, 1, eIncrement);
    }
    return;
  }

#if CROSSPOINT_GRAY_UI_4TONE
  // Once scrolling has stopped, one clean frame clears what the no-flash
  // scroll steps left behind.
  if (currentActivity && renderer.scrollSettleDue(millis())) {
    renderer.markSettleFrame();
    requestUpdate();
  }
#endif

  if (currentActivity && mappedInput.hasTouch()) inputfeedback::pressTarget(renderer, mappedInput);

  // Radio shutdown can defer a screen change after the outgoing activity has released its resources.
  if (currentActivity && pendingAction == PendingAction::None) {
    if (mappedInput.wasHomeGesture()) {
      if (currentActivity->handleHomeGesture()) {
        return;
      }
      goHome();
      return;
    }
    // A reader turns the page itself. The dark screen of a playing sleep stays as it is.
    if (mappedInput.homeButtonAction() == HomeButtonAction::BookOrPage && !currentActivity->isReaderActivity() &&
        currentActivity->name != "AudioSleep") {
      goToBook();
      return;
    }

    // The icon strip above a title row.
    if (mappedInput.hasTouch()) {
      int tx = 0;
      int ty = 0;
      navstrip::Place tapped;
      if (mappedInput.wasScreenTapped(tx, ty) && StripTapTarget::hit(tx, ty, tapped)) {
        haptic_feedback::touchAction();
        currentActivity->leaveFor(tapped);
        return;
      }
    }

    // Tap-first control-center entry: a tap on the status-bar band of the
    // top-level tab screens opens it, mirroring the top-edge swipe (which some
    // panels' etched glass makes unreliable). The reader keeps its clean page
    // (no status bar there to tap). Touch boards only, like the swipe itself.
    bool statusBarTap = false;
    if (mappedInput.hasTouch() && !GUI.hasLibraryHeader() &&
        (currentActivity->name == "Home" || currentActivity->name == "FileBrowser" ||
         currentActivity->name == "Settings" || currentActivity->name == "SettingsList" ||
         currentActivity->name == "NetworkModeSelection")) {
      int tx = 0;
      int ty = 0;
      // The header back button shares this band; its taps stay Back.
      statusBarTap = mappedInput.wasScreenTapped(tx, ty) && ty < 44 && !HeaderBackTapTarget::contains(tx, ty);
    }
    if (mappedInput.hasTouch() && currentActivity->name != "FrontlightPanel" &&
        (statusBarTap || mappedInput.wasLightPanelGesture())) {
      if (statusBarTap) haptic_feedback::touchAction();  // the swipe-down gesture stays silent
      if (!currentActivity->handleLightPanelGesture()) {
        pushActivity(std::make_unique<FrontlightPanelActivity>(renderer, mappedInput));
      }
      return;
    }

    // The header back button is not an interactive UI element, so its tap vibrates here.
    if (mappedInput.hasTouch() && mappedInput.wasHeaderBackTap()) haptic_feedback::touchAction();

    // Bottom tab bar (touch themes): a tap on another tab replaces the whole
    // stack with that screen; a tap on the current tab does nothing. Only while
    // the last frame drew the bar: popups and menus draw none.
    const NavTabBar::Tab shownTab = NavTabBar::drawn();
    if (shownTab != NavTabBar::Tab::None) {
      int tx = 0;
      int ty = 0;
      if (mappedInput.wasScreenTapped(tx, ty)) {
        const NavTabBar::Tab tapped = NavTabBar::hit(renderer, tx, ty);
        if (tapped != NavTabBar::Tab::None) {
          if (tapped != shownTab) {
            haptic_feedback::touchAction();
            NavTabBar::open(tapped);
          }
          return;
        }
      }
    }

    // What it notes from here on is about what it opens now; an open sheet still needs its own.
    if (!screenstate::openSheet()) currentActivity->steps_.clear();

    // Note: do not hold a lock here, the loop() method must be responsible for acquire one if needed
    currentActivity->loop();
  }

  while (pendingAction != PendingAction::None) {
    // The page turner's radio gives its heap back before the next screen allocates. Its teardown
    // can span loop passes and runs outside the render lock.
    if (pendingAction != PendingAction::ReplaceForSleep &&
        !bleturner::beforeScreenChange(0, pendingActivity && pendingActivity->isReaderActivity())) {
      return;
    }
    inputfeedback::reset();
    {
      RenderLock lock;
      inputfeedback::clearTargets();
    }
    if (pendingAction == PendingAction::Pop) {
      RenderLock lock;

      if (!currentActivity) {
        // Should never happen in practice
        LOG_ERR("ACT", "Pop set but currentActivity is null; ignoring pop request");
        pendingAction = PendingAction::None;
        continue;
      }

      mappedInput.discardBufferedTouch();
      ++screenVisit;
      ActivityResult pendingResult = std::move(currentActivity->result);

      // A missing book can pop the reader before it paints over the A4 splash.
      const bool cleanHome = BoardConfig::isEegoA4() && stackActivities.empty() && currentActivity->isReaderActivity();
      exitActivity(lock);
      pendingAction = PendingAction::None;

      if (stackActivities.empty()) {
        LOG_DBG("ACT", "No more activities on stack, going home");
        lock.unlock();  // goHome may acquire its own lock
        goHome(cleanHome);
        continue;  // Will launch goHome immediately

      } else {
        currentActivity = std::move(stackActivities.back());
        stackActivities.pop_back();
        LOG_DBG("ACT", "Popped from activity stack, new size = %zu", stackActivities.size());
        currentActivity->steps_.clear();
        // Handle result if necessary
        if (currentActivity->resultHandler) {
          LOG_DBG("ACT", "Handling result for popped activity");

          // Move it here to avoid the case where handler calling another startActivityForResult()
          auto handler = std::move(currentActivity->resultHandler);
          currentActivity->resultHandler = nullptr;
          lock.unlock();  // Handler may acquire its own lock
          handler(pendingResult);
        }

        // Request an update to ensure the popped activity gets re-rendered
        if (pendingAction == PendingAction::None) {
          requestUpdate();
        }

        // Handler may request another pending action, we will handle it in the next loop iteration
        continue;
      }

    } else if (pendingActivity) {
      // Current activity has requested a new activity to be launched
      RenderLock lock;

      if (pendingAction == PendingAction::Replace || pendingAction == PendingAction::ReplaceForSleep) {
        // Destroy the current activity
        exitActivity(lock);
        // Clear the stack
        while (!stackActivities.empty()) {
          stackActivities.back()->onExit();
          stackActivities.pop_back();
        }
        setSilentRestartPlace(navstrip::NOWHERE);
      } else if (pendingAction == PendingAction::Push) {
        // Move current activity to stack
        stackActivities.push_back(std::move(currentActivity));
        // The parent's header back rect must not route taps on the pushed
        // screen (which may draw no header of its own).
        HeaderBackTapTarget::clear();
        StripTapTarget::clear();
        LOG_DBG("ACT", "Pushed to activity stack, new size = %zu", stackActivities.size());
      }
      mappedInput.discardBufferedTouch();
      ++screenVisit;
      pendingAction = PendingAction::None;
      currentActivity = std::move(pendingActivity);

      lock.unlock();  // onEnter may acquire its own lock
      currentActivity->onEnter();

      // onEnter may request another pending action, we will handle it in the next loop iteration
      continue;
    }
  }

  feedbackPass.end();
  if (requestedUpdate.exchange(false)) {
    // Using direct notification to signal the render task to update
    // Increment counter so multiple rapid calls won't be lost
    if (renderTaskHandle) {
      xTaskNotify(renderTaskHandle, 1, eIncrement);
    }
  }
}

void ActivityManager::exitActivity(const RenderLock& lock) {
  // Note: lock must be held by the caller
  if (currentActivity) {
    currentActivity->onExit();
    currentActivity.reset();
  }
  // The outgoing screen's header back button must not eat taps on the next
  // screen; the next header draw re-records it.
  HeaderBackTapTarget::clear();
  StripTapTarget::clear();
}

void ActivityManager::replaceActivity(std::unique_ptr<Activity>&& newActivity) {
  mappedInput.resetHomeButtonInput();
  NavTabBar::beginFrame();  // the bar belongs to the screen being left
  // Note: no lock here, this is usually called by loop() and we may run into deadlock
  if (currentActivity) {
    // Defer launch if we're currently in an activity, to avoid deleting the current activity
    // leading to the "delete this" problem
    pendingActivity = std::move(newActivity);
    pendingAction = PendingAction::Replace;
  } else {
    // No current activity, safe to launch immediately
    mappedInput.discardBufferedTouch();
    currentActivity = std::move(newActivity);
    currentActivity->onEnter();
  }
}

void ActivityManager::goToFileTransfer() {
  replaceActivity(std::make_unique<CrossPointWebServerActivity>(renderer, mappedInput));
}

void ActivityManager::goToJoinNetwork() {
  // Post heap-defrag reboot: enter the web-server activity straight in Join
  // Network mode (skips mode selection, does not reboot again).
  replaceActivity(std::make_unique<CrossPointWebServerActivity>(renderer, mappedInput, /*startInJoinNetwork=*/true));
}

void ActivityManager::goToUsbDrive() {
#if FREEINK_CAP_USB_MSC
#if CROSSFADE_AUDIO
  // Earphones have used the USB port as a host: only a restart gives it back to a computer.
  if (audioservice::releaseForUsbDrive()) {
    silentRestartToUsbDrive();
    return;
  }
#endif
  auto activity = makeUniqueNoThrow<UsbDriveActivity>(renderer, mappedInput);
  if (!activity) {
    LOG_ERR("ACT", "OOM: USB Drive activity");
    return;
  }
  replaceActivity(std::move(activity));
#else
  LOG_ERR("ACT", "USB Drive requested in a build without USB Drive capability");
#endif
}

void ActivityManager::goToSettings(const SettingsSection openSection) {
  replaceActivity(std::make_unique<SettingsListActivity>(renderer, mappedInput, openSection));
}

void ActivityManager::goToMaps() {
#if CROSSPOINT_OFFLINE_MAPS
  auto activity = makeUniqueNoThrow<OfflineMapActivity>(renderer, mappedInput);
  if (!activity) {
    LOG_ERR("ACT", "OOM: map activity");
    return;
  }
  replaceActivity(std::move(activity));
#endif
}

void ActivityManager::goToWiki(const bool resume) {
#if CROSSPOINT_WIKI
  auto activity = makeUniqueNoThrow<WikiActivity>(renderer, mappedInput, resume);
  if (!activity) {
    LOG_ERR("ACT", "OOM: wiki activity");
    return;
  }
  replaceActivity(std::move(activity));
#else
  (void)resume;
#endif
}

void ActivityManager::goToFileBrowser(std::string path) {
  replaceActivity(std::make_unique<FileBrowserActivity>(renderer, mappedInput, std::move(path)));
}

void ActivityManager::goToRecorder() {
#if CROSSFADE_AUDIO && CROSSPOINT_VOICE_NOTES
  auto activity = makeUniqueNoThrow<NotesActivity>(renderer, mappedInput);
  if (!activity) {
    LOG_ERR("ACT", "OOM: recorder activity");
    return;
  }
  replaceActivity(std::move(activity));
#endif
}

void ActivityManager::goToAudio(const bool openPlayer) {
#if CROSSFADE_AUDIO
  auto activity = makeUniqueNoThrow<AudioHomeActivity>(renderer, mappedInput, openPlayer);
  if (!activity) {
    LOG_ERR("ACT", "OOM: audio activity");
    return;
  }
  replaceActivity(std::move(activity));
#else
  (void)openPlayer;
#endif
}

void ActivityManager::goToBrowser() {
  const auto& servers = OPDS_STORE.getServers();
  // Skip the server picker when there's only one server configured
  if (servers.size() == 1) {
    replaceActivity(std::make_unique<OpdsBookBrowserActivity>(renderer, mappedInput, servers[0]));
  } else {
    replaceActivity(std::make_unique<OpdsServerListActivity>(renderer, mappedInput, true));
  }
}

void ActivityManager::goToPlugins() {
  replaceActivity(std::make_unique<PluginCatalogActivity>(renderer, mappedInput, /*rootMode=*/true));
}

void ActivityManager::goToReader(std::string path, const bool allowFastInitialRefresh) {
  if (path.empty()) {
    goToFileBrowser("/");
    return;
  }

  if (FsHelpers::hasImageExtension(path)) {
    auto activity = makeUniqueNoThrow<BmpViewerActivity>(renderer, mappedInput, std::move(path));
    if (!activity) {
      LOG_ERR("ACT", "OOM: bitmap viewer activity");
      return;
    }
    replaceActivity(std::move(activity));
    return;
  }

  auto activity = ReaderActivity::create(renderer, mappedInput, std::move(path), allowFastInitialRefresh);
  if (activity) {
    replaceActivity(std::move(activity));
  }
}

std::string ActivityManager::contentTitle() const {
  std::string title = currentActivity ? currentActivity->contentTitle() : std::string();
  for (auto it = stackActivities.rbegin(); title.empty() && it != stackActivities.rend(); ++it) {
    title = (*it)->contentTitle();
  }
  return title;
}

navstrip::Place ActivityManager::place() const {
  if (currentActivity && currentActivity->place() != navstrip::NOWHERE) return currentActivity->place();
  for (auto it = stackActivities.rbegin(); it != stackActivities.rend(); ++it) {
    if ((*it)->place() != navstrip::NOWHERE) return (*it)->place();
  }
  return navstrip::Place::Settings;  // Tools leads to every other screen
}

bool ActivityManager::goToSleep(bool fromTimeout) {
  auto sleep = std::make_unique<SleepActivity>(renderer, mappedInput, contentTitle(), fromTimeout);
  auto* screen = sleep.get();
  replaceActivity(std::move(sleep));
  if (pendingAction == PendingAction::Replace) pendingAction = PendingAction::ReplaceForSleep;
  loop();  // Important: sleep screen must be rendered immediately, the caller will go to sleep right after this returns
  return currentActivity.get() == screen && !screen->drewGray16Image;
}

void ActivityManager::goToBoot() { replaceActivity(std::make_unique<BootActivity>(renderer, mappedInput)); }

void ActivityManager::goToFullScreenMessage(std::string message, EpdFontFamily::Style style, MessageIcon icon) {
  replaceActivity(std::make_unique<FullScreenMessageActivity>(renderer, mappedInput, std::move(message), style,
                                                              HalDisplay::FAST_REFRESH, icon));
}

void ActivityManager::goToLibrary(bool cleanInitialRefresh) {
#if FREEINK_DEVICE_METALIO_EINK4_PLUS
  // Leaving a book: its anti-aliased greys and the fast page turns before them
  // leave traces that a changed-pixels-only update keeps, so draw Home clean
  // (every pixel), as the vendor firmware does on a screen change from greys.
  // Screens opened from the book (menu, footnotes, dictionary, clip selection)
  // sit on the stack above the reader, so look through it. Matches the reader
  // activity names "EpubReader" and "XtcReader".
  // Kaft does not: its Library is a gray frame, which clears each changed pixel
  // itself, and after a black and white page the driver runs a clear cycle.
  if (BoardConfig::isMetalioEInk4Plus() && !UITheme::getInstance().isKaft()) {
    const auto isReader = [](const Activity* a) { return a && (a->name == "EpubReader" || a->name == "XtcReader"); };
    bool fromBook = isReader(currentActivity.get());
    for (const auto& a : stackActivities) fromBook = fromBook || isReader(a.get());
    if (fromBook) cleanInitialRefresh = true;
  }
#endif
  // EEGO A4: after a gray reader page, a fast refresh leaves the page ghosting
  // in Home's dithered areas.
  if (BoardConfig::isEegoA4() && isReaderActivity()) cleanInitialRefresh = true;
  auto library = makeUniqueNoThrow<LibraryListActivity>(renderer, mappedInput);
  if (!library) {
    LOG_ERR("ACT", "OOM: library activity");
    return;
  }
  library->setCleanInitialRefresh(cleanInitialRefresh);
  replaceActivity(std::move(library));
}

// The book last read and rendered. A book that failed to open is not it (ReaderActivity::onEnter forgets the path).
bool ActivityManager::hasBook() const {
  return !APP_STATE.openEpubPath.empty() && Storage.exists(APP_STATE.openEpubPath.c_str());
}

void ActivityManager::goToBook() {
  if (hasBook()) {
    goToReader(APP_STATE.openEpubPath);
  } else {
    goToLibrary();
  }
}

void ActivityManager::leaveFor(const navstrip::Place to) {
  // A screen that used Wi-Fi restarts the reader on its way out.
  setSilentRestartPlace(to);
  if (to == navstrip::Place::Books && place() == to) {
    goToLibrary();
  } else {
    goToPlace(to);
  }
  if (pendingAction != PendingAction::Replace) setSilentRestartPlace(navstrip::NOWHERE);  // it could not open
}

void ActivityManager::goToPlace(const navstrip::Place place) {
  using navstrip::Place;
  switch (place) {
    case Place::Books:
      goToBook();
      break;
    case Place::Files:
      goToFileBrowser("/");
      break;
    case Place::Recorder:
      goToRecorder();
      break;
    case Place::Map:
      goToMaps();
      break;
    case Place::Wiki:
      goToWiki(/*resume=*/true);
      break;
    case Place::Audio:
      goToAudio();
      break;
    case Place::Settings:
      goToSettings();
      break;
  }
}

bool ActivityManager::openContent(const CrossPointState::Content content) {
  using Content = CrossPointState::Content;
  switch (content) {
    case Content::Book:
      if (!hasBook()) return false;
      goToBook();
      return true;
#if CROSSPOINT_OFFLINE_MAPS
    case Content::Map:
      goToMaps();
      return true;
#endif
#if CROSSPOINT_WIKI
    case Content::Wiki:
      goToWiki(/*resume=*/true);
      return true;
#endif
#if CROSSFADE_AUDIO
    case Content::Audio:
      goToAudio();
      return true;
#endif
    default:
      return false;
  }
}

bool ActivityManager::hasContent() const {
  using Content = CrossPointState::Content;
  return APP_STATE.lastContent != Content::None && (APP_STATE.lastContent != Content::Book || hasBook());
}

void ActivityManager::goBackFromAudio() {
  if (!openContent(APP_STATE.lastRead)) goToLibrary();
}

// With the icon strip there is no home screen: the reader is always on what was last viewed. Other themes, and a card
// where nothing has been opened, have the book list.
void ActivityManager::goHome(const bool cleanInitialRefresh) {
  if (GUI.hasLibraryHeader() && openContent(APP_STATE.lastContent)) return;
  goToLibrary(cleanInitialRefresh);
}

void ActivityManager::goToCrashReport() { replaceActivity(std::make_unique<CrashActivity>(renderer, mappedInput)); }

void ActivityManager::pushActivity(std::unique_ptr<Activity>&& activity) {
  mappedInput.resetHomeButtonInput();
  NavTabBar::beginFrame();  // the bar belongs to the screen being left
  if (pendingActivity) {
    // Should never happen in practice
    LOG_ERR("ACT", "pendingActivity while pushActivity is not expected");
    pendingActivity.reset();
  }
  pendingActivity = std::move(activity);
  pendingAction = PendingAction::Push;
}

void ActivityManager::popActivity() {
  mappedInput.resetHomeButtonInput();
  NavTabBar::beginFrame();  // the bar belongs to the screen being left
  if (pendingActivity) {
    // Should never happen in practice
    LOG_ERR("ACT", "pendingActivity while popActivity is not expected");
    pendingActivity.reset();
  }
  pendingAction = PendingAction::Pop;
}

bool ActivityManager::preventAutoSleep() const { return currentActivity && currentActivity->preventAutoSleep(); }

bool ActivityManager::requiresExclusiveStorageLoop() const {
  return currentActivity && currentActivity->requiresExclusiveStorageLoop();
}

bool ActivityManager::isReaderActivity() const {
  return std::any_of(stackActivities.begin(), stackActivities.end(),
                     [](const auto& activity) { return activity->isReaderActivity(); }) ||
         (currentActivity && currentActivity->isReaderActivity());
}

bool ActivityManager::isForegroundReader() const {
  return pendingAction == PendingAction::None && currentActivity && currentActivity->isReaderActivity();
}

bool ActivityManager::isRemoteReaderContext() const {
  return pendingAction == PendingAction::None && currentActivity && currentActivity->acceptsRemoteInput();
}

bool ActivityManager::remoteClick(const RemoteButton button) {
  if (!isRemoteReaderContext() || RenderLock::peek() || requestedUpdate.load()) return false;
  return mappedInput.injectRemoteClick(button);
}

bool ActivityManager::isForegroundHomeShown() const {
  return pendingAction == PendingAction::None && currentActivity && currentActivity->name == "Home" &&
         paintedVisit.load(std::memory_order_acquire) == screenVisit;
}

bool ActivityManager::remoteShortcut(const bool readerMenu) {
  if (!isForegroundReader()) return false;
  auto* reader = static_cast<ReaderActivity*>(currentActivity.get());
  if (!remoteTurnAccepted(reader->pageRendered.load(std::memory_order_acquire), RenderLock::peek(),
                          reader->inputOverPage())) {
    return false;
  }
  return reader->remoteShortcut(readerMenu);
}

bool ActivityManager::remoteTurn(const bool forward, const bool chapter) {
  if (!isRemoteReaderContext() || mappedInput.hasRemoteClick()) return false;
  auto* reader = isForegroundReader() ? static_cast<ReaderActivity*>(currentActivity.get()) : nullptr;
  if (!reader || reader->inputOverPage()) {
    return !chapter && remoteClick(forward ? RemoteButton::Next : RemoteButton::Previous);
  }
  if (!remoteTurnAccepted(reader->pageRendered.load(std::memory_order_acquire), RenderLock::peek(),
                          reader->inputOverPage())) {
    return false;
  }
  const bool turned = chapter ? reader->skipPages(forward ? 1 : -1) : reader->pageTurn(forward);
  if (turned) requestUpdate();
  return turned;
}

bool ActivityManager::handleForcedRefresh() { return currentActivity && currentActivity->handleForcedRefresh(); }

bool ActivityManager::skipLoopDelay() const { return currentActivity && currentActivity->skipLoopDelay(); }

ScreenshotInfo ActivityManager::getScreenshotInfo() const {
  if (currentActivity) {
    return currentActivity->getScreenshotInfo();
  }
  return {};
}

void ActivityManager::prepareForSleep() {
  RenderLock lock;
  for (const auto& activity : stackActivities) activity->prepareForSleep();
  if (currentActivity) currentActivity->prepareForSleep();
}

void ActivityManager::noteChoice(const int index) {
  if (currentActivity) currentActivity->noteStep({screenstate::Step::Kind::Choice, index, {}});
}

void ActivityManager::keepScreens() {
  JsonDocument doc;
  // The screen of a playing sleep: what it replaced was kept as it opened. The sound has moved on since.
  const bool kept = currentActivity && currentActivity->name == "AudioSleep";
  if (kept) {
    if (!screenstate::read(doc)) return;
  } else {
    RenderLock lock;
    const JsonArray screens = doc["screens"].to<JsonArray>();
    const size_t count = currentActivity ? stackActivities.size() + 1 : 0;
    const auto at = [this](const size_t i) {
      return i < stackActivities.size() ? stackActivities[i].get() : currentActivity.get();
    };
    // File transfer opens its list of ways by itself: nothing runs until one is chosen.
    if (count == 2 && at(1)->name == "NetworkModeSelection") screens.add<JsonObject>()["name"] = at(0)->name;
    for (size_t i = 0; i < count && screenstate::canReturnTo(at(i)->name); ++i) {
      const Activity& activity = *at(i);
      const JsonObject screen = screens.add<JsonObject>();
      screen["name"] = activity.name;
      activity.saveState(screen["state"].to<JsonObject>());
      if (i + 1 < count && screenstate::canReturnTo(at(i + 1)->name)) {
        screenstate::toJson(activity.steps_, screen["steps"].to<JsonArray>());
      } else if (const OptionPopup* sheet = screenstate::openSheet(); sheet && i + 1 == count) {
        screenstate::toJson(activity.steps_, screen["steps"].to<JsonArray>());
        doc["sheet"]["captions"] = sheet->captions();
        doc["sheet"]["cursor"] = sheet->cursor();
        doc["sheet"]["top"] = sheet->top();
      }
    }
  }
#if CROSSFADE_AUDIO
  audioservice::keep(doc["audio"].to<JsonObject>());
#endif
  // Another version can have other numbers for what is kept.
  doc["version"] = CROSSPOINT_VERSION;
  if (doc["screens"].size() == 0 || !screenstate::write(doc)) screenstate::discard();
}

bool ActivityManager::openKeptRoot(const std::string& name, const std::string& path,
                                   const bool allowFastInitialRefresh) {
  if (name == "EpubReader" || name == "XtcReader") {
    if (!Storage.exists(path.c_str())) return false;
    // As on any start into a book: counted until it opens, so that a book that crashes the reader is not opened again.
    APP_STATE.openEpubPath = "";
    APP_STATE.readerActivityLoadCount++;
    APP_STATE.saveToFile();
    goToReader(path, allowFastInitialRefresh);
  } else if (name == "BmpViewer") {
    if (!Storage.exists(path.c_str())) return false;
    goToReader(path);
  } else if (name == "Library") {
    goToLibrary();
  } else if (name == "FileBrowser") {
    goToFileBrowser(path);
  } else if (name == "CrossPointWebServer") {
    goToFileTransfer();
  } else if (name == "SettingsList") {
    goToSettings();
  } else if (name == "PluginCatalog") {
    goToPlugins();
#if CROSSPOINT_OFFLINE_MAPS
  } else if (name == "OfflineMap") {
    goToMaps();
#endif
#if CROSSPOINT_WIKI
  } else if (name == "Wiki") {
    goToWiki();
#endif
#if CROSSFADE_AUDIO
  } else if (name == "AudioHome") {
    goToAudio();
#if CROSSPOINT_VOICE_NOTES
  } else if (name == "Notes") {
    goToRecorder();
#endif
#endif
  } else {
    return false;
  }
  return true;
}

bool ActivityManager::repeatSteps(const screenstate::Steps& steps, const std::string& child) {
  if (steps.empty()) return false;
  for (const auto& step : steps) {
    if (step.kind == screenstate::Step::Kind::Choice) {
      OptionPopup* const sheet = screenstate::openSheet();
      if (!sheet || !sheet->choose(step.index)) return false;
    } else if (!currentActivity->repeat(step, child)) {
      return false;
    }
    if (pendingAction != PendingAction::None) break;  // a repeat may go straight to the screen
  }
  currentActivity->steps_ = steps;
  return true;
}

void ActivityManager::enterPushed() {
  {
    RenderLock lock;
    stackActivities.push_back(std::move(currentActivity));
    HeaderBackTapTarget::clear();
    StripTapTarget::clear();
    ++screenVisit;
    pendingAction = PendingAction::None;
    currentActivity = std::move(pendingActivity);
  }
  currentActivity->onEnter();
}

bool ActivityManager::restoreScreens(const bool allowFastInitialRefresh) {
  constexpr unsigned long SETTLE_MAX_MS = 10000;
  JsonDocument doc;
  if (!screenstate::take(doc)) return false;
  const JsonArrayConst screens = doc["screens"];
  const JsonObjectConst sheet = doc["sheet"];
  if (screens.size() == 0 || strcmp(doc["version"] | "", CROSSPOINT_VERSION) != 0) return false;
#if CROSSFADE_AUDIO
  audioservice::reopen(doc["audio"]);
#endif

  const auto hold = [this](const bool held) {
    restoring = held;
    RenderLock lock;
    renderer.holdDisplay(held);
  };
  // An image is drawn as it opens, not by render(): on its own it needs no holding, and could not be shown after it.
  hold(screens.size() > 1 || !sheet.isNull() || screens[0]["name"] != "BmpViewer");
  if (!openKeptRoot(screens[0]["name"] | "", screens[0]["state"]["path"] | "", allowFastInitialRefresh)) {
    hold(false);
    return false;
  }
  // The splash is on until here: its screen is replaced on a loop pass.
  for (int i = 0; i < 200 && pendingAction == PendingAction::Replace; ++i) {
    loop();
    delay(5);
  }

  for (size_t i = 0; i < screens.size(); ++i) {
    const JsonObjectConst kept = screens[i];
    const JsonObjectConst state = kept["state"];
    if (pendingAction != PendingAction::None || !currentActivity || currentActivity->name != (kept["name"] | "")) break;
    if (!currentActivity->restoreState(state)) {
      LOG_INF("ACT", "%s is not what was open", currentActivity->name.c_str());
      if (i > 0) popActivity();
      break;
    }
    const unsigned long start = millis();
    while (!currentActivity->settle() && millis() - start < SETTLE_MAX_MS) delay(1);
    currentActivity->restoreMenu(state);

    const bool last = i + 1 == screens.size();
    if (last && sheet.isNull()) break;
    // What opens next draws over this screen, or asks it what is on it.
    requestUpdateAndWait();
    const std::string child = last ? "" : screens[i + 1]["name"] | "";
    const auto steps = screenstate::fromJson(kept["steps"]);
    bool opened = true;
    if (child == "FrontlightPanel") {
      pushActivity(makeUniqueNoThrow<FrontlightPanelActivity>(renderer, mappedInput));
    } else if (!steps.empty() || !last) {  // a sheet without steps came with its screen
      opened = repeatSteps(steps, child);
    }
    if (last) {
      OptionPopup* const open = screenstate::openSheet();
      if (open && opened && pendingAction == PendingAction::None && open->captions() == (sheet["captions"] | "")) {
        open->setView(sheet["cursor"] | 0, sheet["top"] | 0);
        break;
      }
      opened = false;
    }
    if (!opened || pendingAction != PendingAction::Push || !pendingActivity || pendingActivity->name != child) {
      LOG_INF("ACT", "%s: what was open over it is gone", currentActivity->name.c_str());
      if (OptionPopup* const open = screenstate::openSheet()) open->dismiss();
      if (pendingAction == PendingAction::Push) {
        pendingActivity.reset();
        pendingAction = PendingAction::None;
      }
      currentActivity->resultHandler = nullptr;
      currentActivity->steps_.clear();
      break;
    }
    enterPushed();
  }
  hold(false);
  requestUpdate();
  return true;
}

void ActivityManager::requestUpdate(bool immediate) {
  // restoreScreens() draws when a screen is whole: a frame in between would run beside the next screen's onEnter().
  if (immediate && !restoring) {
    if (renderTaskHandle) {
      xTaskNotify(renderTaskHandle, 1, eIncrement);
    }
  } else {
    // Deferring the update until current loop is finished
    // This is to avoid multiple updates being requested in the same loop
    requestedUpdate = true;
  }
}
void ActivityManager::requestUpdateAndWait() {
  if (!renderTaskHandle) {
    return;
  }
  // Atomic section to perform checks
  taskENTER_CRITICAL(&activityManagerSpinlock);
  auto currTaskHandler = xTaskGetCurrentTaskHandle();
  auto mutexHolder = xSemaphoreGetMutexHolder(renderingMutex);
  bool isRenderTask = (currTaskHandler == renderTaskHandle);
  bool alreadyWaiting = (waitingTaskHandle != nullptr);
  bool holdingRenderLock = (mutexHolder == currTaskHandler);
  if (!alreadyWaiting && !isRenderTask && !holdingRenderLock) {
    waitingTaskHandle = currTaskHandler;
  }
  taskEXIT_CRITICAL(&activityManagerSpinlock);

  // Render task cannot call requestUpdateAndWait() or it will cause a deadlock
  assert(!isRenderTask && "Render task cannot call requestUpdateAndWait()");

  // There should never be the case where 2 tasks are waiting for a render at the same time
  assert(!alreadyWaiting && "Already waiting for a render to complete");

  // Cannot call while holding RenderLock or it will cause a deadlock
  assert(!holdingRenderLock && "Cannot call requestUpdateAndWait() while holding RenderLock");

  xTaskNotify(renderTaskHandle, 1, eIncrement);
  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
}

// RenderLock

RenderLock::RenderLock(Mode mode) {
  isLocked = xSemaphoreTake(activityManager.renderingMutex, mode == Mode::Try ? 0 : portMAX_DELAY) == pdTRUE;
  assert((mode == Mode::Try || isLocked) && "Blocking render lock acquisition failed");
}

RenderLock::RenderLock(Activity&) : RenderLock(Mode::Blocking) {}

RenderLock::~RenderLock() {
  if (isLocked) {
    xSemaphoreGive(activityManager.renderingMutex);
    isLocked = false;
  }
}

void RenderLock::unlock() {
  if (isLocked) {
    xSemaphoreGive(activityManager.renderingMutex);
    isLocked = false;
  }
}

/**
 *
 * Checks if renderingMutex is busy.
 *
 * @return true if renderingMutex is busy, otherwise false.
 *
 */
bool RenderLock::peek() { return xQueuePeek(activityManager.renderingMutex, NULL, 0) != pdTRUE; };
