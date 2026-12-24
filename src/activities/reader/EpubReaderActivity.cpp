#include "EpubReaderActivity.h"

#include <BlePageTurner.h>
#include <Epub/Page.h>
#include <Epub/blocks/TextBlock.h>
#include <FontCacheManager.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalClock.h>
#include <HalDisplay.h>
#include <HalFrontlight.h>
#include <HalGPIO.h>
#include <HalMemory.h>
#include <HalPowerManager.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <TrustedTime.h>
#include <WiFi.h>

#include "HomeButtonSettings.h"
#include "components/InputFeedback.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/kaftIcons.h"
#include "util/PluginEvents.h"
#ifdef SIMULATOR
#include <esp_heap_caps.h>  // the device gets it through other headers
#endif
#include <esp_system.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <functional>
#include <iterator>
#include <limits>

#include "../../util/BookPagesFile.h"
#include "../../util/BookmarkFile.h"
#include "BookFontSystem.h"
#include "BookmarkEntry.h"
#include "ChapterBuildGate.h"
#include "ClipSelectionActivity.h"
#include "ClippingStore.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "DictionaryWordSelectActivity.h"
#include "EpubReaderBookmarksActivity.h"
#include "EpubReaderChapterSelectionActivity.h"
#include "EpubReaderClippingListActivity.h"
#include "EpubReaderFootnoteSelectActivity.h"
#include "EpubReaderPercentSelectionActivity.h"
#include "EpubReaderUtils.h"
#include "KOReaderCredentialStore.h"
#include "KOReaderSyncActivity.h"
#include "MappedInputManager.h"
#include "ProgressMapper.h"
#include "QrDisplayActivity.h"
#include "QueuedTurns.h"
#include "ReadStateStore.h"
#include "ReaderActivity.h"
#include "ReaderFontSizes.h"
#include "ReaderLineSpacing.h"
#include "ReaderToolbarUi.h"
#include "ReaderUtils.h"
#include "RecentBooksStore.h"
#include "SdCardFont.h"
#include "SdCardFontSystem.h"
#include "SilentRestart.h"
#include "TapTargetsActivity.h"
#include "XRayActivity.h"
#include "activities/network/WifiSelectionActivity.h"
#include "clippings/ClippingText.h"
#include "clippings/ClippingsManager.h"
#include "components/MaskIcon.h"
#include "components/StatusMessage.h"
#include "components/StripTapTarget.h"
#include "components/UITheme.h"
#include "components/themes/kaft/KaftTheme.h"
#include "fontIds.h"
#include "sync/SyncEngine.h"
#include "util/BookmarkUtil.h"
#include "util/ButtonNavigator.h"
#include "util/ScreenshotUtil.h"

namespace {
// The X4 Pro and X4 Classic carry the X4's panel but sit outside isXteinkDevice()
// (that helper also gates power management). Overlay refresh choices are per-panel:
// this family runs the grayscale anti-aliasing pass, so chrome painted over a
// fresh page needs the HALF ghost-cleanup and closing re-renders the page.
bool xteinkClassPanel() {
  return gpio.isXteinkDevice() || BoardConfig::isX4Pro() || BoardConfig::isX4Classic() || BoardConfig::isEegoA4();
}

constexpr int PAGE_TURN_RATES[] = {1, 1, 3, 6, 12};
using MenuAction = EpubReaderMenuActivity::MenuAction;
// Beside the menu's actions, for repeat(): the definition of a word chosen on the page.
constexpr int STEP_LOOKUP = 1000;
constexpr int STEP_XRAY = 1001;  // the same for the X-Ray
constexpr float bookmarkProgressEpsilon = 0.0001f;
constexpr int CLIP_SELECTION_PAGE_WINDOW = 3;

// Word i's font: headings and CSS font-size runs can differ from the section font.
int clippingWordFont(const GfxRenderer& renderer, const int fontId, const TextBlock& block, const uint16_t i) {
  return TextBlock::renderFontId(renderer, block.wordFontId(i, fontId), fontId);
}

Rect clippingWordRect(const GfxRenderer& renderer, const int fontId, const PageLine& line, const uint16_t i,
                      const int top, const int left, const int wordWidth) {
  const auto& block = line.getBlock();
  const int wordFont = clippingWordFont(renderer, fontId, *block, i);
  const char* text = block->wordText(i);
  const auto style = static_cast<EpdFontFamily::Style>(block->wordStyle(i) & ~EpdFontFamily::UNDERLINE);
  const int skipX =
      clippingText::hasEmSpacePrefix(text) ? renderer.getTextAdvanceX(wordFont, "\xe2\x80\x83", style) : 0;
  int width = wordWidth - skipX;
  if (i + 1 < block->wordCount() && block->wordXpos(i + 1) > block->wordXpos(i)) {
    width = std::min(width, static_cast<int>(block->wordXpos(i + 1) - block->wordXpos(i) - skipX));
  }
  const int lineFont = TextBlock::renderFontId(renderer, block->blockFontId(fontId), fontId);
  return Rect{left + line.xPos + block->wordXpos(i) + skipX,
              top + line.yPos + block->getRubyShift(renderer.getFontAscenderSize(lineFont)) +
                  block->wordYOffset(renderer, fontId, i),
              width, renderer.getLineHeight(wordFont)};
}

int clampPercent(int percent) {
  if (percent < 0) {
    return 0;
  }
  if (percent > 100) {
    return 100;
  }
  return percent;
}

constexpr char READ_FOLDER[] = "/read";

bool isInReadFolder(const std::string& path) {
  constexpr size_t n = sizeof(READ_FOLDER) - 1;
  return path.size() > n && path.compare(0, n, READ_FOLDER) == 0 && path[n] == '/';
}

struct ProgressRange {
  float start;
  float end;
};

ProgressRange getPageProgressRange(const std::shared_ptr<Epub>& epub, const int spineIndex, const int page,
                                   const int pageCount) {
  if (pageCount <= 1) {
    return {epub->calculateProgress(spineIndex, 0.0f), epub->calculateProgress(spineIndex, 1.0f)};
  }

  const float step = 1.0f / static_cast<float>(pageCount - 1);
  const float anchor = std::clamp(static_cast<float>(page) * step, 0.0f, 1.0f);
  const float start = std::max(0.0f, anchor - (step * 0.5f));
  const float end = std::min(1.0f, anchor + (step * 0.5f));
  return {epub->calculateProgress(spineIndex, start), epub->calculateProgress(spineIndex, end)};
}

bool bookmarkMatchesProgress(const BookmarkEntry& bookmark, const int spineIndex, const int page, const int pageCount,
                             const ProgressRange& pageRange) {
  if (bookmark.computedSpineIndex == spineIndex && bookmark.computedChapterPageCount == pageCount &&
      bookmark.computedChapterProgress == page) {
    return true;
  }

  const float bookmarkProgress = std::clamp(bookmark.percentage, 0.0f, 1.0f);
  return bookmarkProgress + bookmarkProgressEpsilon >= pageRange.start &&
         bookmarkProgress - bookmarkProgressEpsilon <= pageRange.end;
}

std::string buildReadFolderDestination(const std::string& srcPath) {
  const size_t lastSlash = srcPath.rfind('/');
  const std::string filename = (lastSlash != std::string::npos) ? srcPath.substr(lastSlash + 1) : srcPath;

  Storage.mkdir(READ_FOLDER);
  std::string dstPath = std::string(READ_FOLDER) + "/" + filename;
  if (!Storage.exists(dstPath.c_str())) {
    return dstPath;
  }

  const size_t dotPos = filename.rfind('.');
  const std::string base = (dotPos != std::string::npos) ? filename.substr(0, dotPos) : filename;
  const std::string ext = (dotPos != std::string::npos) ? filename.substr(dotPos) : "";
  int suffix = 2;
  do {
    dstPath = std::string(READ_FOLDER) + "/" + base + " (" + std::to_string(suffix) + ")" + ext;
    suffix++;
  } while (Storage.exists(dstPath.c_str()) && suffix < 100);
  return dstPath;
}

void moveFinishedBookToReadFolder(const std::string& srcPath, const std::string& dstPath,
                                  const std::string& oldCachePath) {
  LOG_INF("ERS", "Moving finished epub: %s -> %s", srcPath.c_str(), dstPath.c_str());
  if (!ClippingStore::moveBook(srcPath, dstPath)) {
    LOG_ERR("ERS", "Failed to move finished book and clippings to '/Read' folder");
    return;
  }

  // Sidecars travel with the book: a protected book separated from its key no
  // longer opens, and sync reads the plugin metadata next to the book. A failed
  // move rolls everything back.
  static constexpr const char* SIDECARS[] = {".key", ".rights", ".meta.json"};
  for (size_t i = 0; i < std::size(SIDECARS); i++) {
    const std::string from = srcPath + SIDECARS[i];
    if (!Storage.exists(from.c_str())) continue;
    const std::string to = dstPath + SIDECARS[i];
    if (Storage.rename(from.c_str(), to.c_str())) continue;
    LOG_ERR("ERS", "Failed to move sidecar %s -> %s", from.c_str(), to.c_str());
    for (size_t j = 0; j < i; j++) {
      Storage.rename((dstPath + SIDECARS[j]).c_str(), (srcPath + SIDECARS[j]).c_str());
    }
    if (!Storage.rename(dstPath.c_str(), srcPath.c_str())) {
      LOG_ERR("ERS", "Failed to restore epub after sidecar move failure: %s -> %s", dstPath.c_str(), srcPath.c_str());
    }
    return;
  }

  const std::string newCachePath = Epub::makeCachePath(dstPath, "/.crosspoint", dstPath);
  bool cacheMoved = false;
  if (!oldCachePath.empty() && Storage.exists(oldCachePath.c_str())) {
    cacheMoved = Storage.rename(oldCachePath.c_str(), newCachePath.c_str());
    if (!cacheMoved) {
      LOG_ERR("ERS", "Failed to rename cache dir %s -> %s (non-fatal)", oldCachePath.c_str(), newCachePath.c_str());
    }
  }

  // Bookmarks are stored under the book's path. Like the cache, a failed move
  // is not fatal: the book is already in place.
  const std::string oldBookmarkPath = BookmarkUtil::getBookmarkPath(srcPath);
  const std::string newBookmarkPath = BookmarkUtil::getBookmarkPath(dstPath);
  if (Storage.exists(oldBookmarkPath.c_str()) &&
      (Storage.exists(newBookmarkPath.c_str()) || !Storage.rename(oldBookmarkPath.c_str(), newBookmarkPath.c_str()))) {
    LOG_ERR("ERS", "Failed to move bookmarks %s -> %s (non-fatal)", oldBookmarkPath.c_str(), newBookmarkPath.c_str());
  }

  RECENT_BOOKS.updatePath(srcPath, dstPath, oldCachePath, cacheMoved ? newCachePath : oldCachePath);
  READ_STATE.updatePath(srcPath, dstPath);
  syncEngine::sleepBookMoved(srcPath, dstPath);
  if (APP_STATE.openEpubPath == srcPath) {
    APP_STATE.openEpubPath = dstPath;
    APP_STATE.saveToFile();
  }
}

// A button contact is closed right now. Reads the Xteink ADC ladder, power pin, and T5S3 expander
// key only; on other boards a press stops the build once the loop has debounced it.
bool buttonContactClosed() { return gpio.rawInputActive(); }

// Only single-page selections can be restored: the reader moves to the end page
// after a clipping, so a multi-page range can no longer be mapped back.
ClipSelectionActivity::Selection lookupReturnSelectionFor(const ClippingResult& clipping) {
  if (clipping.startPageOffset != clipping.endPageOffset) return {};
  // The restored cursor lands on lastWord, so make that the end the user was extending.
  if (clipping.cursorAtStart) return {0, 0, clipping.endWordIndex, clipping.startWordIndex, true};
  return {0, 0, clipping.startWordIndex, clipping.endWordIndex, true};
}

}  // namespace

namespace {
// The build messages go with the page they were waiting for; notes set elsewhere stay.
void clearBuildMessage() {
  const char* text = statusline::text();
  if (text && (strcmp(text, tr(STR_STATUS_PREPARING_CHAPTER)) == 0 || strcmp(text, tr(STR_STATUS_OPENING_BOOK)) == 0)) {
    statusline::clear();
  }
}
}  // namespace

EpubReaderActivity::~EpubReaderActivity() {
  ImageBlock::setExtractor(nullptr, nullptr);
  // ActivityManager destroys activities with its RenderLock already held;
  // taking another here self-deadlocks (renderingMutex is non-recursive).
  settleOverlayRefresh();
  discardOverlayPage();  // free the overlay's page snapshot if one is held
  dropBuildPageSnapshot();
  statusline::clearReaderSlot();  // the next screen's status line goes back to the header
  clearBuildMessage();
  // A radio still stopped for this book's build may start again in the next one.
  if (radioReleasedForBuild.load()) bleturner::afterPaint();

  if (footnoteDepth > 0 && epub) saveLinkStack();

  section.reset();
  CLIPPINGS.unload();
#if CROSSPOINT_VECTOR_FONTS
  bookFontSystem.close();  // holds a reference to epub
#endif
  if (pendingReadFolderMove && epub) {
    const std::string srcPath = epub->getPath();
    const std::string oldCachePath = epub->getCachePath();
    const std::string dstPath = buildReadFolderDestination(srcPath);
    epub.reset();
    moveFinishedBookToReadFolder(srcPath, dstPath, oldCachePath);
  } else {
    epub.reset();
  }
}

bool EpubReaderActivity::loadBook() {
  auto loadedEpub = makeUniqueNoThrow<Epub>(bookPath, "/.crosspoint");
  if (!loadedEpub) {
    LOG_ERR("ERS", "Failed to allocate EPUB object");
    return false;
  }

  const bool uncached = !Storage.exists((loadedEpub->getCachePath() + "/book.bin").c_str());
  if (uncached) {
    disableFastInitialRefresh();
    statusline::show(renderer, tr(STR_STATUS_OPENING_BOOK), statusline::Tone::Working, statusline::Where::Reader);
  }

  bool loaded;
  {
    std::optional<GfxRenderer::FrameBufferLoan> loan;
    if (uncached) loan.emplace(renderer);
    loaded = loadedEpub->load(true, SETTINGS.embeddedStyle == 0);
  }
  if (!loaded) {
    // Surfaced by handleLoadFailure() as a dialog; loadedEpub dies with this
    // scope, so carry the reason out in a member.
    loadProtectionError = loadedEpub->getProtectionError();
    LOG_ERR("ERS", "Failed to load EPUB%s%s", loadProtectionError.empty() ? "" : ": ", loadProtectionError.c_str());
    return false;
  }
  epub = std::move(loadedEpub);
  spineEndsLoaded = false;
  chapterMarksLoaded = false;
  vocabularyMetadata.reset();
  xrayFile.reset();
  xrayPath = xray::XRayFile::find(epub->getPath());
#if CROSSPOINT_VECTOR_FONTS
  bookFontSystem.open(epub, renderer);
#endif

  ImageBlock::clearRenderFailures();
  ImageBlock::setExtractor(epub.get(), [](void* ctx, const char* src, const char* dest) {
    return static_cast<Epub*>(ctx)->extractItemToFile(src, dest);
  });

  epub->setupCacheDir();

  bool progressLoaded = false;
  HalFile f;
  if (Storage.openFileForRead("ERS", epub->getCachePath() + "/progress.bin", f)) {
    uint8_t data[10];
    int dataSize = f.read(data, sizeof(data));
    if (dataSize == 4 || dataSize == 6 || dataSize == 10) {
      progressLoaded = true;
      currentSpineIndex = data[0] + (data[1] << 8);
      nextPageNumber = data[2] + (data[3] << 8);
      if (nextPageNumber == UINT16_MAX) {
        LOG_DBG("ERS", "Ignoring stale last-page sentinel from progress cache");
        nextPageNumber = 0;
      }
      cachedSpineIndex = currentSpineIndex;
      LOG_DBG("ERS", "Loaded cache: %d, %d", currentSpineIndex, nextPageNumber);
    }
    if (dataSize == 6) {
      cachedChapterTotalPageCount = data[4] + (data[5] << 8);
    } else if (dataSize == 10) {
      cachedChapterTotalPageCount = data[4] + (data[5] << 8);
      cachedVisibleTextOffset = static_cast<uint32_t>(data[6]) | (static_cast<uint32_t>(data[7]) << 8) |
                                (static_cast<uint32_t>(data[8]) << 16) | (static_cast<uint32_t>(data[9]) << 24);
    }
  }

  // Only a book with no saved position starts at the text reference; a reader
  // who paged back into spine 0 stays there.
  if (!progressLoaded && currentSpineIndex == 0) {
    int textSpineIndex = epub->getSpineIndexForTextReference();
    if (textSpineIndex != 0) {
      currentSpineIndex = textSpineIndex;
      cachedVisibleTextOffset.reset();
      LOG_DBG("ERS", "Opened for first time, navigating to text reference at index %d", textSpineIndex);
    }
  }

  // A finished book reopens on its last page.
  if (isAtEndOfBook()) onReturnFromEndOfBook();

  loadLinkStack();
  loadCachedBookmarks();
  if (!CLIPPINGS.loadForBook(epub->getPath(), epub->getTitle(), epub->getAuthor(), "epub")) {
    LOG_ERR("CLIP", "Failed to load clippings for %s", epub->getPath().c_str());
  }
  return true;
}

ChapterPosition EpubReaderActivity::chapterPosition() const {
  if (section) return {section->currentPage, section->estimatedTotalPages()};
  return {nextPageNumber, cachedChapterTotalPageCount};
}

int EpubReaderActivity::bookPercentFor(const ChapterPosition& position) const {
  if (!epub || epub->getBookSize() == 0 || !position.hasTotal()) return 0;
  // The page index can run past the chapter's estimated total while it is still
  // building, so the fraction is clamped before the cast.
  const float fraction = epub->calculateProgress(currentSpineIndex, position.chapterFraction());
  return static_cast<int>(std::clamp(fraction, 0.0f, 1.0f) * 100.0f + 0.5f);
}

void EpubReaderActivity::openReaderMenu(const Overlay target) {
  pendingManualTurn = 0;
  // Reached from a child activity's result handler (footnotes, bookmarks,
  // go-to-percent... cancelled back to the menu), so the framebuffer holds
  // that screen, not the page: re-render the page and let renderBook() put
  // the toolbar on top. The in-reader fast path is openOverlay().
  overlay = target;
  if (target == Overlay::Toolbar) {
    spacingPage = 0;
    settingsPage = 0;
    pickerPage = -1;
  }
  panelCursorShown = !mappedInput.hasTouch();
  if (!toolbarUi) toolbarUi = std::make_unique<ReaderToolbarUi>(renderer);
  toolbarUi->begin();
  toolbarUi->sheet().cursor = -1;
  discardOverlayPage();
  requestUpdate();
}

// Runs on the render task, under its lock, right before every chapter build. The page turner's
// radio holds about 50 KB while it runs, and no heap figure taken before a build tells whether the
// build fits next to it (X3: with the radio up, 55 KB free and a 47 KB block, a 6 KB chapter ran
// out of memory). So the radio stops for every build and starts again once the chapter is built
// and its page is shown. A radio that did not stop within the module's 3 s, or a start still
// settling, usually lets go soon after: the build waits up to BUILD_ROOM_WAIT_MS more, then is
// refused rather than run next to it. The stop finishes on the main loop (the module's tick) and
// the start on its own task; neither needs the render lock this task holds.
bool EpubReaderActivity::makeRoomForChapterBuild() {
  bool asked = false;
  const auto roomMade = [this, &asked] {
    // The first ask stops the radio. A later one asks again only once a start that was still
    // settling has left the radio up.
    if (!radioReleasedForBuild.load() && (!asked || !bleturner::status().starting)) {
      radioReleasedForBuild = bleturner::beforeChapterBuild() != bleturner::BuildRelease::NotHeld;
    }
    asked = true;
    return chapterBuildMayRun(bleturner::status());
  };
  const auto nowMs = [] { return static_cast<uint32_t>(millis()); };
  const auto nap = [](const uint32_t ms) { delay(ms); };
  if (waitForBuildRoom(roomMade, nowMs, nap, BUILD_ROOM_WAIT_MS, BUILD_ROOM_STEP_MS)) return true;
  LOG_ERR("ERS", "Bluetooth radio still holds the heap after %u ms; chapter build refused",
          static_cast<unsigned>(BUILD_ROOM_WAIT_MS));
  return false;
}

bool EpubReaderActivity::buildTickHeapGate() {
  // The heap the build's malloc and new draw from. With PSRAM, small requests fall back to it once internal
  // RAM runs out, so internal RAM alone paused builds for good (OnePage). Without PSRAM both are the same.
  const auto heap = HalMemory::getDefaultHeap();
  const bool paused =
      heap.freeBytes < BACKGROUND_BUILD_MIN_FREE_HEAP || heap.largestBlockBytes < BACKGROUND_BUILD_MIN_MAX_ALLOC;
  if (paused && !buildHeapPaused) {
    LOG_DBG("ERS", "Background build paused: heap free=%u largest=%u", static_cast<unsigned>(heap.freeBytes),
            static_cast<unsigned>(heap.largestBlockBytes));
  }
  buildHeapPaused = paused;
  return !buildHeapPaused;
}

// A build that runs past BUILD_POPUP_DEADLINE_MS says so in the status line. The build lent the
// framebuffer and got it back white, so the page drawn before it is put back first: the message
// then changes only its own strip. Without that copy nothing is shown rather than a blank page.
void EpubReaderActivity::showBuildPopup() {
  if (!buildPopupPending || !renderer.hasFrameBuffer()) return;
  buildPopupPending = false;
  if (!UITheme::getInstance().isKaft()) {
    GUI.drawPopup(renderer, tr(STR_INDEXING));
    pagesUntilFullRefresh = 1;  // other themes wipe the pill with a full refresh, as before
    return;
  }
  if (!buildPageSnapshot) return;
  memcpy(renderer.getFrameBuffer(), buildPageSnapshot, renderer.getBufferSize());
  dropBuildPageSnapshot();
  statusline::show(renderer, tr(STR_STATUS_PREPARING_CHAPTER), statusline::Tone::Working, statusline::Where::Reader);
}

void EpubReaderActivity::takeBuildPageSnapshot() {
  dropBuildPageSnapshot();
  if (!UITheme::getInstance().isKaft() || !renderer.hasFrameBuffer()) return;
  // 104 KB on the E-Ink 4 Plus, in PSRAM: the build needs the internal heap.
  buildPageSnapshot = static_cast<uint8_t*>(heap_caps_malloc(renderer.getBufferSize(), MALLOC_CAP_SPIRAM));
  if (buildPageSnapshot) {
    memcpy(buildPageSnapshot, renderer.getFrameBuffer(), renderer.getBufferSize());
  } else {
    LOG_ERR("ERS", "No PSRAM for the build page copy: no message if the build runs long");
  }
}

void EpubReaderActivity::dropBuildPageSnapshot() {
  heap_caps_free(buildPageSnapshot);
  buildPageSnapshot = nullptr;
}

// The status line's place on a book page: the top margin above the first text line when a UI
// font fits there, else the bottom edge of the glass, over the text.
void EpubReaderActivity::updateStatusLineSlot(const int marginTop, const int marginLeft, const int marginRight) {
  int t, r, b, l;
  renderer.getOrientedViewableTRBL(&t, &r, &b, &l);
  const int width = renderer.getScreenWidth() - marginLeft - marginRight;
  const int space = marginTop - t;  // from the glass's top edge to the first text line
  for (const int font : {UI_10_FONT_ID, SMALL_FONT_ID}) {
    // Ascender plus a quarter for descenders, and 1 logical px clear above and below.
    const int needed = renderer.getTextHeight(font) * 5 / 4 + 2;
    if (space >= needed) {
      statusline::setReaderSlot({Rect(marginLeft, t, width, space), font});
      return;
    }
  }
  const int h = renderer.getLineHeight(SMALL_FONT_ID);
  statusline::setReaderSlot({Rect(marginLeft, renderer.getScreenHeight() - b - h, width, h), SMALL_FONT_ID});
}

const char* EpubReaderActivity::readerNote(const bleturner::LinkNote link, statusline::Tone& tone) const {
  tone = statusline::Tone::Note;
  if (const char* text = statusline::text()) {
    tone = statusline::tone();
    return text;
  }
  if (showFontDamagedMessage) return tr(STR_STATUS_FONT_DAMAGED);
  if (showDictionaryMessage) return tr(STR_STATUS_NO_DICTIONARY);
  // A saved or removed highlight shows on the page itself.
  if (showClippingMessage && clippingMessage != StrId::STR_CLIPPING_SAVED &&
      clippingMessage != StrId::STR_CLIPPING_REMOVED) {
    return I18N.get(clippingMessage);
  }
  if (syncSaveErrorTime != 0 && millis() - syncSaveErrorTime < ReaderUtils::BOOKMARK_MESSAGE_DURATION_MS) {
    return tr(STR_STATUS_PLACE_NOT_SAVED);
  }
  switch (link) {
    case bleturner::LinkNote::Connecting:
      tone = statusline::Tone::Working;
      return tr(STR_BT_CONNECTING);
    case bleturner::LinkNote::Connected: {
      static char connected[64];
      const auto peer = bleturner::linked();
      snprintf(connected, sizeof(connected), tr(STR_BT_CONNECTED_TO), peer.name[0] != '\0' ? peer.name : peer.addr);
      return connected;
    }
    case bleturner::LinkNote::LowMemory:
      return tr(STR_BT_LOW_MEMORY);
    case bleturner::LinkNote::None:
      return nullptr;
    default:
      return tr(STR_BT_FAILED);
  }
}

// Debounced state of every button. Covers the frame between a raw release and its debounced
// release edge, which would otherwise run a build step before the page turn.
bool EpubReaderActivity::anyButtonPressed() const {
  using Button = MappedInputManager::Button;
  for (const Button button :
       {Button::Back, Button::Confirm, Button::Left, Button::Right, Button::Up, Button::Down, Button::Power}) {
    if (mappedInput.isPressed(button)) return true;
  }
  return false;
}

bool EpubReaderActivity::backgroundBuildTick() {
  RenderLock lock(RenderLock::Mode::Try);
  // Not under an open toolbar or panel: those repaint straight onto the page in the framebuffer.
  if (!lock.ownsLock() || overlay != Overlay::None || !backgroundBuildWanted()) return false;
  // A button is down or a page turn is queued: the next loop frames act on it first.
  if (buttonContactClosed() || anyButtonPressed() || pendingManualTurn != 0 || !buildTickHeapGate()) return false;
  // A build step can lend the framebuffer (image probes), which hands it back white while the
  // panel still shows the page; redraw so nothing is later painted over the blank buffer.
  const uint32_t loansBefore = renderer.frameBufferLoanCount();
  const bool built = section->buildSomeMore(BACKGROUND_BUILD_PAGES_PER_TICK, &buttonContactClosed);
  if (renderer.frameBufferLoanCount() != loansBefore) {
    pageBufferStale = true;
    requestUpdate();
    return true;
  }
  if (!built) {
    LOG_ERR("ERS", "Background section build failed");
    backgroundBuildFailedSpine = currentSpineIndex;
    nextPageNumber = section->currentPage;
    section.reset();
    requestUpdate();
    return true;
  }
  // A finished layout can confirm the book's last page: redraw to show and save it.
  if (section->isBuildComplete() && (applyDeferredReposition() || (onLastPageOfBook() && !lastSavedAtEnd))) {
    requestUpdate();
    return true;
  }
  return false;
}

void EpubReaderActivity::idlePrewarmTick() {
  RenderLock lock(RenderLock::Mode::Try);
  if (!lock.ownsLock()) return;

  if (!section || section->isBuilding() || !renderer.hasFrameBuffer() || overlay != Overlay::None ||
      lastRenderCompleteMs == 0) {
    return;
  }
  if (idlePrewarmSpine != currentSpineIndex || idlePrewarmPage != section->currentPage) {
    // Look ahead in the direction the reader last moved; page 0 (e.g. a chapter jump) reads forward.
    idlePrewarmBackward =
        section->currentPage > 0 && (currentSpineIndex < idlePrewarmSpine ||
                                     (currentSpineIndex == idlePrewarmSpine && section->currentPage < idlePrewarmPage));
    idlePrewarmSpine = currentSpineIndex;
    idlePrewarmPage = section->currentPage;
    idlePrewarmOffset = 0;
  }
  auto* fcm = renderer.getFontCacheManager();
  if (!fcm) return;
  const int maxLookahead = fcm->getIdleLookaheadPages(SETTINGS.getReaderFontId());
  if (idlePrewarmOffset >= maxLookahead) return;

  // Single-page SD (.cpfont) reader fonts use a 400ms post-render debounce to protect
  // the SD card and avoid bus contention during rapid page turns (especially backward).
  // Multi-page TTF vector fonts on PSRAM prewarm immediately (0ms).
  const unsigned long debounceMs = (maxLookahead > 1) ? 0UL : 400UL;
  if (debounceMs > 0 && millis() - lastRenderCompleteMs <= debounceMs) {
    return;
  }

  if (ESP.getFreeHeap() <= RENDER_MIN_FREE_HEAP || ESP.getMaxAllocHeap() <= BACKGROUND_BUILD_MIN_MAX_ALLOC) {
    return;
  }

  float nx = 0.0f;
  float ny = 0.0f;
  if (buttonContactClosed() || anyButtonPressed() || pendingManualTurn != 0 ||
      (gpio.hasTouch() && gpio.isTouchHeldAt(nx, ny))) {
    return;
  }

  const int step = idlePrewarmOffset + 1;
  const int targetPage = idlePrewarmBackward ? section->currentPage - step : section->currentPage + step;
  if (targetPage < 0 || targetPage >= static_cast<int>(section->pageCount)) {
    idlePrewarmOffset = maxLookahead;
    return;
  }

  HalPowerManager::Lock powerLock;
  if (const auto p = section->loadPage(targetPage)) {
    const auto t0 = millis();
    auto scope = fcm->createPrewarmScope(true);
    p->render(renderer, SETTINGS.getReaderFontId(), 0, 0);
    if (!scope.endScanAndPrewarm()) {
      idlePrewarmOffset = maxLookahead;
      return;
    }
    LOG_DBG("ERS", "Idle prewarm: page %d in %lums", targetPage, millis() - t0);
    ++idlePrewarmOffset;
  } else {
    idlePrewarmOffset = maxLookahead;
  }
}

void EpubReaderActivity::openDictionaryWordSelect() {
  if (SETTINGS.dictionaryName[0] == '\0' && xrayPath.empty()) {
    pendingLookupSelection = {};
    showDictionaryMessage = true;
    dictionaryMessageTime = millis();
    requestUpdate();
    return;
  }
  startClipSelection(-1, -1, ClipSelectionActivity::Mode::Lookup);
}

void EpubReaderActivity::startClipSelection(const int initialX, const int initialY,
                                            const ClipSelectionActivity::Mode mode) {
  const auto restoreSelection = pendingLookupSelection;
  pendingLookupSelection = {};
  if (!section || !epub || section->currentPage < 0 || section->currentPage >= section->pageCount) return;

  const int pageNumber = section->currentPage;
  const uint16_t pageCount = section->pageCount;
  const uint16_t spineIndex = static_cast<uint16_t>(currentSpineIndex);
  std::vector<std::unique_ptr<Page>> pages;
  pages.reserve(CLIP_SELECTION_PAGE_WINDOW);
  for (int pageOffset = 0; pageOffset < CLIP_SELECTION_PAGE_WINDOW && pageNumber + pageOffset < pageCount;
       ++pageOffset) {
    auto page = section->loadPage(pageNumber + pageOffset);
    if (!page) break;
    if (pageOffset == 0 && initialX >= 0 && CLIPPINGS.hasClippings()) {
      RenderLock lock;
      const int clippingIndex = clippingAtPoint(*page, initialX, initialY);
      if (clippingIndex >= 0) {
        const bool removed = CLIPPINGS.removeClippingAt(static_cast<size_t>(clippingIndex));
        if (!removed) LOG_ERR("CLIP", "Failed to delete highlighted clipping %d", clippingIndex);
        clippingMessage = removed ? StrId::STR_CLIPPING_REMOVED : StrId::STR_CLIPPING_DELETE_FAILED;
        showClippingMessage = true;
        clippingMessageTime = millis();
        requestUpdate();
        return;
      }
    }
    pages.push_back(std::move(page));
  }
  if (pages.empty()) {
    LOG_ERR("CLIP", "Failed to load page %d for clipping selection", pageNumber);
    requestUpdate();
    return;
  }

  if (buildViewportWidth == 0 || buildViewportHeight == 0) {
    LOG_ERR("CLIP", "Cannot anchor clipping before the reader viewport is initialized");
    requestUpdate();
    return;
  }
  const uint32_t layoutSignature =
      readerRenderSpecSignature(SETTINGS.readerRenderSpec(buildViewportWidth, buildViewportHeight));

  int marginTop, marginRight, marginBottom, marginLeft;
  renderer.getOrientedViewableTRBL(&marginTop, &marginRight, &marginBottom, &marginLeft);
  marginTop += SETTINGS.screenMargin;
  marginLeft += SETTINGS.screenMargin;

  std::string chapterTitle;
  const int tocIndex = epub->getTocIndexForSpineIndex(currentSpineIndex);
  if (tocIndex >= 0) chapterTitle = epub->getTocItem(tocIndex).title;
  std::string bookTitle = epub->getTitle();
  std::string author = epub->getAuthor();

  auto activity = makeUniqueNoThrow<ClipSelectionActivity>(renderer, mappedInput, std::move(pages), marginLeft,
                                                           marginTop, initialX, initialY, mode);
  if (activity && restoreSelection.valid) activity->setInitialSelection(restoreSelection);
  if (activity && !xrayPath.empty()) activity->allowNameLookup();
  // Themed selection: the page's corner and note show when the toolbar moves to the top.
  if (activity && UITheme::getInstance().isKaft()) activity->setStatusBar([this] { renderStatusBar(); });
  if (!activity) {
    LOG_ERR("CLIP", "Failed to allocate clipping selection activity");
    requestUpdate();
    return;
  }
  noteStep({screenstate::Step::Kind::Action,
            static_cast<int32_t>(mode == ClipSelectionActivity::Mode::Clip ? MenuAction::SAVE_CLIPPING
                                                                           : MenuAction::DICTIONARY),
            {}});
  startActivityForResult(std::move(activity), [this, spineIndex, pageNumber, pageCount, layoutSignature,
                                               bookTitle = std::move(bookTitle), author = std::move(author),
                                               chapterTitle = std::move(chapterTitle)](const ActivityResult& result) {
    if (result.isCancelled) {
      requestUpdate();
      return;
    }
    const auto& clipping = std::get<ClippingResult>(result.data);
    const uint16_t startPage = static_cast<uint16_t>(pageNumber + clipping.startPageOffset);
    const uint16_t endPage = static_cast<uint16_t>(pageNumber + clipping.endPageOffset);
    if (section && currentSpineIndex == spineIndex && endPage < section->pageCount) {
      section->currentPage = endPage;
      currentPageVisibleOffset = section->getVisibleTextOffsetForPage(endPage);
    }
    if (clipping.action == ClippingResult::Action::Bookmark) {
      addBookmark();
      showBookmarkMessage = true;
      bookmarkMessageTime = millis();
      requestUpdate();
      return;
    }
    if (clipping.action == ClippingResult::Action::Lookup) {
      if (openXRayFor(clipping.text)) return;
      std::string dictionaryPath;
      if (!xrayPath.empty() && !DictionaryRegistry::resolveBasePath(SETTINGS.dictionaryName, dictionaryPath)) {
        if (!showClippingMessage) showNote(StrId::STR_XRAY_NOT_FOUND);  // or the file could not be read
        return;
      }
      auto page = section ? section->loadPage(section->currentPage) : nullptr;
      if (!page) {
        LOG_ERR("CLIP", "Failed to load lookup page");
        requestUpdate();
        return;
      }
      int top, right, bottom, left;
      renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
      std::string chapter = chapterTitle;
      if (section && currentSpineIndex == spineIndex) {
        // TOC anchors are indexed by rendered page, not by the selected word's offset.
        // Multiple chapter anchors on one page cannot be distinguished here.
        const int selectedTocIndex = section->getTocIndexForPage(startPage);
        if (selectedTocIndex >= 0) chapter = epub->getTocItem(selectedTocIndex).title;
      }
      VocabularyContext vocabulary;
      vocabulary.title = std::move(bookTitle);
      vocabulary.author = std::move(author);
      vocabulary.chapter = std::move(chapter);
      vocabulary.page = startPage + 1;
      vocabulary.spine = spineIndex;
      vocabulary.startOffset = clipping.startOffset;
      if (SETTINGS.vocabularyHistoryEnabled && !vocabularyMetadata) {
        auto metadata = makeUniqueNoThrow<Epub::SyncMetadata>();
        if (metadata && epub->loadSyncMetadata(*metadata)) {
          vocabularyMetadata = std::move(metadata);
        }
      }
      if (vocabularyMetadata) {
        vocabulary.series = vocabularyMetadata->series;
        vocabulary.seriesIndex = vocabularyMetadata->seriesIndex;
      }
      auto lookup = makeUniqueNoThrow<DictionaryWordSelectActivity>(
          renderer, mappedInput, std::move(page), left + SETTINGS.screenMargin, top + SETTINGS.screenMargin,
          clipping.text, std::move(vocabulary));
      if (!lookup) {
        LOG_ERR("CLIP", "OOM: dictionary lookup activity");
        requestUpdate();
        return;
      }
      lookupReturnSelection = lookupReturnSelectionFor(clipping);
      noteStep({screenstate::Step::Kind::Action, STEP_LOOKUP, clipping.text});
      startActivityForResult(std::move(lookup), [this](const ActivityResult& result) {
        if (!result.isCancelled && !mappedInput.hasTouch()) {
          pendingLookupSelection = lookupReturnSelection;
          openDictionaryWordSelect();
        }
      });
      return;
    }
    const uint16_t paragraphIndex =
        section ? section->getParagraphIndexForPage(startPage).value_or(UINT16_MAX) : UINT16_MAX;
    const auto addResult = CLIPPINGS.addClipping(
        spineIndex, startPage, endPage, pageCount, clipping.startWordIndex, clipping.endWordIndex, clipping.wordCount,
        chapterTitle.c_str(), paragraphIndex, clipping.text, layoutSignature, clipping.startOffset, clipping.endOffset);
    bool exported = false;
    if (addResult == ClippingStore::AddResult::Added) {
      exported = ClippingsManager::saveClipping(bookTitle, author, chapterTitle, startPage + 1, clipping.text);
    }
    clippingMessage = addResult == ClippingStore::AddResult::LimitReached ? StrId::STR_CLIPPING_LIMIT_REACHED
                      : exported                                          ? StrId::STR_CLIPPING_SAVED
                      : addResult == ClippingStore::AddResult::Added      ? StrId::STR_CLIPPING_EXPORT_FAILED
                                                                          : StrId::STR_CLIPPING_FAILED;
    showClippingMessage = true;
    clippingMessageTime = millis();
    requestUpdate();
  });
}

void EpubReaderActivity::openFootnoteSelect(const bool reopenMenuOnCancel) {
  if (!section || currentPageFootnotes.empty()) return;
  if (currentPageFootnotes.size() == 1) {
    navigateToHref(currentPageFootnotes[0].href, true);
    return;
  }

  auto page = section->loadPage(section->currentPage);
  if (!page) return;

  int orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft;
  renderer.getOrientedViewableTRBL(&orientedMarginTop, &orientedMarginRight, &orientedMarginBottom,
                                   &orientedMarginLeft);
  orientedMarginTop += SETTINGS.screenMargin;
  orientedMarginLeft += SETTINGS.screenMargin;
  auto selector = makeUniqueNoThrow<EpubReaderFootnoteSelectActivity>(renderer, mappedInput, std::move(page),
                                                                      orientedMarginLeft, orientedMarginTop);
  if (!selector) {
    LOG_ERR("ERA", "OOM: EpubReaderFootnoteSelectActivity");
    return;
  }
  if (UITheme::getInstance().isKaft()) selector->setStatusBar([this] { renderStatusBar(); });
  noteStep(
      {screenstate::Step::Kind::Action, static_cast<int32_t>(MenuAction::FOOTNOTES), reopenMenuOnCancel ? "menu" : ""});
  startActivityForResult(std::move(selector), [this, reopenMenuOnCancel](const ActivityResult& result) {
    if (result.isCancelled) {
      if (reopenMenuOnCancel) {
        openReaderMenu();
      } else {
        requestUpdate();
      }
      return;
    }
    const auto& footnoteResult = std::get<FootnoteResult>(result.data);
    navigateToHref(footnoteResult.href, true);
    requestUpdate();
  });
}

void EpubReaderActivity::showNote(const StrId message) {
  clippingMessage = message;
  showClippingMessage = true;
  clippingMessageTime = millis();
  requestUpdate();
}

bool EpubReaderActivity::loadXRay() {
  if (xrayFile) return true;
  if (xrayPath.empty()) return false;
  auto file = std::make_shared<xray::XRayFile>();
  std::vector<std::string> titles;
  const auto chapterByTitle = [&](const std::string_view title) {
    if (titles.empty()) {
      const int count = epub->getTocItemsCount();
      titles.reserve(count);
      for (int i = 0; i < count; ++i) titles.push_back(epub->getTocItem(i).title);
    }
    const auto found = std::find(titles.begin(), titles.end(), title);
    return found == titles.end() ? 0 : static_cast<int>(found - titles.begin()) + 1;
  };
  bool loaded;
  {
    RenderLock lock;  // the render task reads the contents too
    loaded = file->load(xrayPath, chapterByTitle);
  }
  if (!loaded) {
    showNote(StrId::STR_XRAY_DAMAGED);
    return false;
  }
  xrayFile = std::move(file);
  return true;
}

// How far into its contents entry the page is. An entry can cover several files of the book, or start inside one.
xray::Position EpubReaderActivity::xrayPosition() const {
  RenderLock lock;
  const int toc = currentTocIndex();
  xray::Position at;
  at.chapter = toc + 1;
  if (toc >= epub->getTocItemsCount()) return at;
  const ChapterPosition page = chapterPosition();
  const float pages = static_cast<float>(std::max(1, page.totalPages));
  const auto startOf = [&](int index) {
    auto entry = BookMetadataCache::TocEntry();
    while (entry.spineIndex < 0) {  // headings without a place of their own
      if (index >= epub->getTocItemsCount()) return 1.0f;
      entry = epub->getTocItem(index++);
    }
    float within = 0.0f;
    if (section && entry.spineIndex == currentSpineIndex && !entry.anchor.empty()) {
      if (const auto anchor = section->getPageForAnchor(entry.anchor)) within = static_cast<float>(*anchor) / pages;
    }
    return epub->calculateProgress(entry.spineIndex, within);
  };
  const float start = startOf(toc);
  const float here = epub->calculateProgress(currentSpineIndex, static_cast<float>(page.pageIndex) / pages);
  const float next = epub->calculateProgress(currentSpineIndex, static_cast<float>(page.pageIndex + 1) / pages);
  const float last = startOf(toc + 1) - (next - here);  // where its last page starts
  constexpr float SAME = 1e-5f;
  if (last > start + SAME) {
    at.progress = std::clamp((here - start) / (last - start), 0.0f, 1.0f);
  } else {
    // One page long; or its end is unknown, and then it counts as not read yet.
    at.progress = last > start - SAME ? 1.0f : 0.0f;
  }
  return at;
}

void EpubReaderActivity::openXRay() {
  if (!loadXRay()) return;
  const auto at = xrayPosition();
  auto list = makeUniqueNoThrow<XRayActivity>(renderer, mappedInput, tr(STR_XRAY), xrayFile, at,
                                              xrayFile->book.visible(at));
  if (!list) {
    LOG_ERR("XRAY", "OOM: list");
    return;
  }
  startActivityForResult(std::move(list), [this](const ActivityResult&) { openReaderMenu(Overlay::Navigation); });
}

bool EpubReaderActivity::openXRayFor(const std::string& text) {
  if (!loadXRay()) return false;
  const auto at = xrayPosition();
  auto found = xrayFile->book.find(text, at);
  if (found.empty()) return false;
  std::unique_ptr<Activity> page;
  if (found.size() == 1) {
    page = XRayActivity::entryPage(renderer, mappedInput, xrayFile->book, found.front(), at);
  } else {
    page = makeUniqueNoThrow<XRayActivity>(renderer, mappedInput, text, xrayFile, at, std::move(found));
  }
  if (!page) return false;
  noteStep({screenstate::Step::Kind::Action, STEP_XRAY, text});
  startActivityForResult(std::move(page), [this](const ActivityResult&) { requestUpdate(); });
  return true;
}

void EpubReaderActivity::openClippings() {
  if (!CLIPPINGS.hasClippings()) {
    requestUpdate();
    return;
  }
  auto list = makeUniqueNoThrow<EpubReaderClippingListActivity>(renderer, mappedInput);
  if (!list) {
    LOG_ERR("CLIP", "OOM: clipping list");
    return;
  }
  noteStep({screenstate::Step::Kind::Action, static_cast<int32_t>(MenuAction::VIEW_CLIPPINGS), {}});
  startActivityForResult(std::move(list), [this](const ActivityResult& result) {
    if (!result.isCancelled) {
      if (const auto* progress = std::get_if<ProgressChangeResult>(&result.data)) {
        applyProgressChange(*progress);
        return;
      }
    }
    requestUpdate();
  });
}

void EpubReaderActivity::loop() {
  if (loadFailurePopup.isActive()) {
    loadFailurePopup.handleInput(mappedInput, [this] { requestUpdate(); });
    return;
  }
  if (!epub) {
    finish();
    return;
  }

  rememberBookOnceRendered();

  // The radio stopped for a chapter build: once the render task has let go of the lock, that page
  // is on screen; once the build tick below has finished the chapter, no parser is left alive and
  // the radio may start again.
  if (radioReleasedForBuild.load()) {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock() && !(section && section->isBuilding())) {
      radioReleasedForBuild = false;
      bleturner::afterPaint();
    }
  }

  // The remote linked, or failed to, after the status bar showed its note: paint the page again.
  {
    RenderLock lock(RenderLock::Mode::Try);
    if (lock.ownsLock() && linkNoteTitle.repaint(bleturner::linkNote())) requestUpdate();
  }

  // Someone else turned the screen while this reader was stacked (the control
  // center's orientation tile). Reflow before the next render, or the page
  // would be drawn with a layout built for the previous frame size.
  if (appliedOrientation != SETTINGS.orientation) {
    applyOrientation(SETTINGS.orientation);
    requestUpdate();
    return;
  }

  {
    RenderLock lock(RenderLock::Mode::Try);
    // Never next to the radio: once the reader reaches the watermark, the build starts in
    // renderBook(), which stops the radio first.
    if (lock.ownsLock() && section && !section->isBuilding() && section->isPartial() && buildViewportWidth > 0 &&
        !partialRebuildStartFailed && !bleturner::holdsHeap() &&
        section->currentPage + PARTIAL_REBUILD_START_MARGIN >= static_cast<int>(section->pageCount)) {
      const ReaderRenderSpec buildSpec = SETTINGS.readerRenderSpec(buildViewportWidth, buildViewportHeight);
      if (!section->startBuild(buildSpec)) {
        partialRebuildStartFailed = true;
        LOG_ERR("ERS", "Failed to start deferred partial extension build");
      } else {
        LOG_DBG("ERS", "Reader near partial watermark (%d/%d), resuming extension build", section->currentPage,
                section->pageCount);
      }
    }
  }

  const bool atEndOfBook = currentSpineIndex > 0 && currentSpineIndex >= epub->getSpineItemsCount();
  clearEndOfBookOptionsIfNeeded();

  if (SETTINGS.removeReadBooksFromRecents) {
    if (atEndOfBook && !recentsEntryRemoved) {
      recentsEntryRemoved = RECENT_BOOKS.removeByPath(epub->getPath());
    } else if (!atEndOfBook && recentsEntryRemoved) {
      RECENT_BOOKS.addBook(epub->getPath(), epub->getTitle(), epub->getAuthor(), epub->getThumbBmpPath());
      recentsEntryRemoved = false;
    }
  }

  // Finished is recorded whether or not the book leaves recents. The check skips the SD write on later frames.
  if (atEndOfBook && !READ_STATE.isFinished(epub->getPath())) {
    READ_STATE.markFinished(epub->getPath());
  }

  if (atEndOfBook) {
    pendingReadFolderMove = SETTINGS.moveFinishedToReadFolder && !isInReadFolder(epub->getPath());
  } else {
    pendingReadFolderMove = false;
  }

  const auto touch =
      ReaderUtils::detectTouchPageTurn(renderer, mappedInput, ReaderUtils::isRtlBookLanguage(epub->getLanguage()));

  if (showBookmarkMessage && (millis() - bookmarkMessageTime) >= ReaderUtils::BOOKMARK_MESSAGE_DURATION_MS) {
    showBookmarkMessage = false;  // the note leaves with the next page turn, no refresh of its own
  }

  if (showDictionaryMessage && (millis() - dictionaryMessageTime) >= ReaderUtils::BOOKMARK_MESSAGE_DURATION_MS) {
    showDictionaryMessage = false;  // the note leaves with the next page turn, no refresh of its own
  }

  if (showFontDamagedMessage && (millis() - fontDamagedMessageTime) >= ReaderUtils::BOOKMARK_MESSAGE_DURATION_MS) {
    showFontDamagedMessage = false;  // the note leaves with the next page turn, no refresh of its own
  }

  // The toolbar reader menu owns all input while shown, ahead of the automatic page turn
  // below: the More panel's rate popup switches automatic turning on and leaves the panel
  // open, so the timer must neither flip the page under it nor eat the panel's next
  // Confirm/Back release.
  if (overlay != Overlay::None) {
    // Hold the interval at zero elapsed so closing the panel starts a fresh one.
    lastPageTurnTime = millis();
    if (mappedInput.homeButtonAction() == HomeButtonAction::BookOrPage) {
      closeOverlayToPage();  // back to the book; the next press turns the page
      return;
    }
    handleOverlayInput();
    return;
  }

  int selectionX = 0;
  int selectionY = 0;
  if (!atEndOfBook && SETTINGS.touchReaderControls && mappedInput.wasScreenLongPress(selectionX, selectionY)) {
    automaticPageTurnActive = false;
    pendingManualTurn = 0;
    startClipSelection(selectionX, selectionY);
    return;
  }

  switch (mappedInput.homeButtonAction()) {
    case HomeButtonAction::FileBrowser:
    case HomeButtonAction::ReaderMenu:
    case HomeButtonAction::Bookmark:
    case HomeButtonAction::Sync:
    case HomeButtonAction::Dictionary:
    case HomeButtonAction::Footnotes:
    case HomeButtonAction::CreateClipping:
      automaticPageTurnActive = false;
      break;
    default:
      break;
  }

  if (automaticPageTurnActive) {
    const bool touchStopsAutoTurn = ReaderUtils::isTouchMenuGesture(renderer, mappedInput);
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) ||
        mappedInput.wasReleased(MappedInputManager::Button::Back) || touchStopsAutoTurn) {
      automaticPageTurnActive = false;
      if (touchStopsAutoTurn) haptic_feedback::touchAction();
      requestUpdate();
      return;
    }

    if (!section) {
      requestUpdate();
      return;
    }

    if (RenderLock::peek()) {
      lastPageTurnTime = millis();
      return;
    }

    if ((millis() - lastPageTurnTime) >= pageTurnDuration) {
      const bool succeeded = pageTurn(true);
      notePageTurn(true, succeeded);
      requestUpdate();
      return;
    }
  }

  if (showClippingMessage && (millis() - clippingMessageTime) >= ReaderUtils::BOOKMARK_MESSAGE_DURATION_MS) {
    showClippingMessage = false;  // the note leaves with the next page turn, no refresh of its own
  }

  // While the end-of-book suggestion menu is up it owns Confirm/Back/navigation, so it
  // gets this tick's input first and the long-press shortcuts below stay inert behind it
  // -- a hold there must not drop a bookmark onto the suggestion screen or paint the
  // dictionary word picker over it. Anything the menu does not handle (long-press Back to
  // the file browser, say) still falls through to the regular handlers.
  if (handleEndOfBookMenu()) {
    return;
  }
  const bool endOfBookMenuOpen = endOfBookMenuActive();

  const unsigned long confirmHoldMs = confirmLongPressThreshold();
  // wasLongPressed() suppresses the release that follows it, so leave it unpolled while
  // the end-of-book menu owns Confirm -- otherwise the menu never sees that release.
  const bool confirmLongPressed = !endOfBookMenuOpen && confirmHoldMs != 0 &&
                                  mappedInput.wasLongPressed(MappedInputManager::Button::Confirm, confirmHoldMs);
  const bool confirmReleased = mappedInput.wasReleased(MappedInputManager::Button::Confirm);
  if (confirmLongPressed) {
    switch (SETTINGS.longPressMenuFunction) {
      case CrossPointSettings::LP_MENU_BOOKMARK:
        addBookmark();
        showBookmarkMessage = true;
        bookmarkMessageTime = millis();
        requestUpdate();
        break;
      case CrossPointSettings::LP_MENU_KOSYNC:
        if (launchKOReaderSync()) {
          return;
        }
        break;
      case CrossPointSettings::LP_MENU_DICTIONARY:
        openDictionaryWordSelect();
        return;
      case CrossPointSettings::LP_MENU_CREATE_CLIPPING:
        startClipSelection();
        return;
      case CrossPointSettings::LP_MENU_FOOTNOTES:
        if (footnoteDepth > 0) {
          restoreSavedPosition();
        } else {
          openFootnoteSelect(false);
        }
        return;
      case CrossPointSettings::LP_MENU_READER_MENU:
      case CrossPointSettings::LP_MENU_DISABLED:
      default:
        break;
    }
  }

  if (!endOfBookMenuOpen) {
    switch (mappedInput.homeButtonAction()) {
      case HomeButtonAction::Bookmark:
        if (!showBookmarkMessage) {
          addBookmark();
          showBookmarkMessage = true;
          bookmarkMessageTime = millis();
          requestUpdate();
        }
        return;
      case HomeButtonAction::Sync:
        launchKOReaderSync();
        return;
      case HomeButtonAction::Dictionary:
        if (!showDictionaryMessage) openDictionaryWordSelect();
        return;
      case HomeButtonAction::CreateClipping:
        startClipSelection();
        return;
      case HomeButtonAction::ReaderMenu:
        if (section)
          openOverlay(Overlay::Toolbar);
        else
          openReaderMenu();
        return;
      default:
        break;
    }
  }

  // Two-finger pinch steps the font size: spread apart = larger, pinch in = smaller.
  // Metalio E-Ink4-Plus only until the other multi-touch boards are tested.
  float pinchScale = 1.0f;
  if (!atEndOfBook && SETTINGS.touchReaderControls && BoardConfig::isMetalioEInk4Plus() &&
      mappedInput.wasPinch(pinchScale)) {
    stepFontSize(pinchScale > 1.0f ? 1 : -1);
    return;
  }

  // Link taps take priority over the reader-menu and page-turn zones.
  if (!atEndOfBook && !currentPageLinks.empty() && SETTINGS.touchReaderControls && mappedInput.hasTouch()) {
    int touchX = 0;
    int touchY = 0;
    if (mappedInput.wasScreenTapped(touchX, touchY)) {
      const auto* link = EpubReaderUtils::linkAtPoint(currentPageLinks, touchX, touchY, currentPageLinkMarginLeft,
                                                      currentPageLinkMarginTop);
      if (link) {
        navigateToHref(link->href, true);
        haptic_feedback::touchAction();
        return;
      }
    }
  }

  const bool touchMenu = ReaderUtils::isTouchMenuGesture(renderer, mappedInput);
  if (confirmReleased || touchMenu) {
    if (touchMenu) haptic_feedback::touchAction();
    // Toolbar style: the page is on screen and in the framebuffer, so paint the
    // toolbar over it (one refresh) instead of pushing a full-screen menu.
    if (section) {
      pendingManualTurn = 0;
      openOverlay(Overlay::Toolbar);
    } else {
      openReaderMenu();
    }
    return;  // no build step before the menu shows
  }

  if (footnoteDepth > 0 && mappedInput.wasReleased(MappedInputManager::Button::Back) &&
      mappedInput.getHeldTime() < ReaderUtils::GO_BACK_OR_HOME_MS) {
    restoreSavedPosition();
    return;
  }

  if (handleBackNavigation()) {
    return;
  }

  if (SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::CREATE_CLIPPING && mappedInput.wasPowerSingleClick() &&
      !mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    startClipSelection();
    return;
  }

  if ((!endOfBookMenuOpen && mappedInput.homeButtonAction() == HomeButtonAction::Footnotes) ||
      (SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::FOOTNOTES && mappedInput.wasPowerSingleClick() &&
       !mappedInput.wasReleased(MappedInputManager::Button::Down))) {
    if (footnoteDepth > 0) {
      restoreSavedPosition();
    } else {
      openFootnoteSelect(false);
    }
    return;
  }

  constexpr unsigned long kMinManualTurnGapMs = 200;
  bool turnGuardActive = RenderLock::peek() || (millis() - lastPageTurnTime) < kMinManualTurnGapMs;
  bool queuedTurnTouch = false;
  // Taps queued while the panel was busy collapse into one refresh that
  // lands on the final page. A run pauses at a chapter edge: the next
  // section has to load before it can be paged through.
  const auto applyQueuedTurns = [this, &queuedTurnTouch](const int8_t pending) -> int8_t {
    const bool forward = pending > 0;
    int queued = forward ? pending : -pending;
    int held = 0;
    if (forward) {
      const auto turns =
          splitQueuedForwardTurns(queued, section->isBuilding(), section->currentPage, section->pageCount);
      queued = turns.now;
      held = turns.held;
    }
    bool succeeded = false;
    while (queued > 0 && section && !isAtEndOfBook()) {
      if (!pageTurnLocked(forward)) break;
      succeeded = true;
      --queued;
    }
    readerSession.noteTurn(forward, succeeded);
    queuedTurnTouch = succeeded && pendingManualTurnTouch;
    pendingManualTurnTouch = false;
    requestUpdate();
    // Held turns follow the render that finds where the chapter ends; a run
    // that crossed into another chapter resumes once that chapter has loaded.
    const int carried = isAtEndOfBook() ? 0 : queuedTurnsToCarry(queued, held, !section);
    return static_cast<int8_t>(forward ? carried : -carried);
  };
  if (pendingManualTurn != 0 && !turnGuardActive) {
    RenderLock lock(RenderLock::Mode::Try);
    turnGuardActive = !lock.ownsLock();
    if (!turnGuardActive && drainQueuedTurns(pendingManualTurn, section != nullptr, millis() - lastPageTurnTime,
                                             applyQueuedTurns) == QueuedTurnsPass::Done) {
      lock.unlock();
      if (queuedTurnTouch) haptic_feedback::touchAction();
      return;
    }
  }

  auto [prevTriggered, nextTriggered, fromTilt] = ReaderUtils::detectPageTurn(mappedInput);
  prevTriggered = prevTriggered || touch.prev;
  nextTriggered = nextTriggered || touch.next;
  if (!prevTriggered && !nextTriggered) {
    // Nothing to act on in this frame: build more of the chapter or prewarm ahead.
    if (!backgroundBuildTick()) {
      idlePrewarmTick();
    }
    return;
  }

  if (handleEndOfBookPageTurn(prevTriggered, nextTriggered)) {
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Power) &&
      mappedInput.wasReleased(MappedInputManager::Button::Down)) {
    return;
  }

  const unsigned long heldMs = (touch.prev || touch.next) ? touch.heldMs : mappedInput.getHeldTime();
  const bool longPress = !fromTilt && heldMs >= ReaderUtils::SKIP_HOLD_MS;
  if (longPress && SETTINGS.longPressButtonBehavior == SETTINGS.CHAPTER_SKIP) {
    const bool succeeded = skipPages(nextTriggered ? 1 : -1);
    notePageTurn(false, succeeded);
    if (succeeded && touch.tapped()) haptic_feedback::touchAction(true);
    requestUpdate();
    return;
  }

  if (longPress && SETTINGS.longPressButtonBehavior == SETTINGS.ORIENTATION_CHANGE) {
    const uint8_t newOrientation =
        nextTriggered ? (SETTINGS.orientation - 1 + SETTINGS.ORIENTATION_COUNT) % SETTINGS.ORIENTATION_COUNT
                      : (SETTINGS.orientation + 1) % SETTINGS.ORIENTATION_COUNT;
    applyOrientation(newOrientation);
    if (touch.tapped()) haptic_feedback::touchAction(true);
    requestUpdate();
    return;
  }

  const bool sectionLoaded = section != nullptr;
  // While a chapter loads, presses can adjust turns carried over from the previous chapter.
  if (sectionLoaded ? turnGuardActive : pendingManualTurn != 0) {
    pendingManualTurn = queueTurn(pendingManualTurn, !prevTriggered);
    pendingManualTurnTouch = touch.prev || touch.next;
    return;
  }
  if (!sectionLoaded) {
    requestUpdate();
    return;
  }

  const bool succeeded = pageTurn(!prevTriggered);
  notePageTurn(!prevTriggered, succeeded);
  if (succeeded && touch.tapped()) haptic_feedback::touchAction();
  requestUpdate();
}

void EpubReaderActivity::jumpToPercent(int percent) {
  if (!epub) return;
  const size_t bookSize = epub->getBookSize();
  if (bookSize == 0) return;

  percent = clampPercent(percent);

  size_t targetSize =
      (bookSize / 100) * static_cast<size_t>(percent) + (bookSize % 100) * static_cast<size_t>(percent) / 100;
  if (percent >= 100) targetSize = bookSize - 1;

  const int spineCount = epub->getSpineItemsCount();
  if (spineCount == 0) return;

  int targetSpineIndex = spineCount - 1;
  size_t prevCumulative = 0;

  const int found = epub->getSpineIndexForSize(targetSize);
  if (found >= 0) {
    targetSpineIndex = found;
    prevCumulative = (found > 0) ? epub->getCumulativeSpineItemSize(found - 1) : 0;
  }

  const size_t cumulative = epub->getCumulativeSpineItemSize(targetSpineIndex);
  const size_t spineSize = (cumulative > prevCumulative) ? (cumulative - prevCumulative) : 0;
  pendingSpineProgress =
      (spineSize == 0) ? 0.0f : static_cast<float>(targetSize - prevCumulative) / static_cast<float>(spineSize);
  pendingSpineProgress = std::clamp(pendingSpineProgress, 0.0f, 1.0f);

  {
    RenderLock lock;
    clearDeferredReposition();
    currentSpineIndex = targetSpineIndex;
    nextPageNumber = 0;
    pendingPercentJump = true;
    section.reset();
  }
  requestUpdate();
}

void EpubReaderActivity::applyProgressChange(const ProgressChangeResult& sync) {
  if (sync.hasVisibleTextOffset && sync.spineIndex >= 0 && sync.spineIndex < epub->getSpineItemsCount()) {
    RenderLock lock;
    clearDeferredReposition();
    const auto page = section && currentSpineIndex == sync.spineIndex
                          ? section->getPageForVisibleTextOffset(sync.visibleTextOffset)
                          : std::nullopt;
    if (page) {
      section->currentPage = *page;
    } else {
      currentSpineIndex = sync.spineIndex;
      pendingOffsetJump = sync.visibleTextOffset;
      nextPageNumber = std::max(0, sync.page);
      section.reset();
    }
    requestUpdate();
    return;
  }

  int targetSpineIndex = sync.spineIndex;
  int targetPage = sync.page;
  const int activeTotalPages = section ? section->estimatedTotalPages() : 0;
  const bool cachedPageMatchesActiveSection = section && sync.totalPages > 0 && currentSpineIndex == sync.spineIndex &&
                                              sync.page >= 0 && sync.page < sync.totalPages &&
                                              activeTotalPages == sync.totalPages;

  if (!cachedPageMatchesActiveSection && sync.hasSavedProgress) {
    const int totalPages = section ? section->estimatedTotalPages() : cachedChapterTotalPageCount;
    CrossPointPosition fallback =
        ProgressMapper::toCrossPoint(epub, {sync.xpath, sync.percentage}, renderer, currentSpineIndex, totalPages);
    targetSpineIndex = fallback.spineIndex;
    targetPage = fallback.pageNumber;
  }

  RenderLock lock;
  clearDeferredReposition();

  if (currentSpineIndex != targetSpineIndex) {
    currentSpineIndex = targetSpineIndex;
    nextPageNumber = targetPage;
    section.reset();
  } else if (section && section->currentPage != targetPage) {
    const int clampedTargetPage = std::max(0, targetPage);
    section->currentPage = clampedTargetPage;
  } else if (!section) {
    nextPageNumber = targetPage;
  }
  requestUpdate();
}

int EpubReaderActivity::currentTocIndex() const {
  if (!epub) return 0;
  if (section) return std::max(0, section->getTocIndexForPage(section->currentPage));
  // Child screens may have released the section; its saved anchor map remains readable.
  Section cachedSection(epub, currentSpineIndex, renderer);
  return std::max(0, cachedSection.getTocIndexForPage(nextPageNumber));
}

void EpubReaderActivity::onReaderMenuConfirm(EpubReaderMenuActivity::MenuAction action) {
  auto progressChangeResultHandler = [this](const ActivityResult& result) {
    loadCachedBookmarks();
    if (result.isCancelled) {
      openReaderMenu();
    } else {
      const auto& sync = std::get<ProgressChangeResult>(result.data);

      applyProgressChange(sync);
    }
  };

  // The openers called below that need more than this note it themselves.
  noteStep({screenstate::Step::Kind::Action, static_cast<int32_t>(action), {}});
  switch (action) {
    case EpubReaderMenuActivity::MenuAction::SELECT_CHAPTER: {
      int tocIndex;
      // Release the section while the chapter list is up: picking a chapter resets it anyway, and its
      // tens-of-KB footprint is the difference between the chapter list
      // holding its CJK glyph arena (RAM-only repaints) and re-reading
      // glyphs from SD on every row step. Cancel restores via the cached-position rebuild.
      {
        RenderLock lock;
        tocIndex = currentTocIndex();
        if (section) {
          rememberCurrentContentOffset();
          cachedSpineIndex = currentSpineIndex;
          cachedChapterTotalPageCount = section->pageCount;
          nextPageNumber = section->currentPage;
        }
        section.reset();
      }
      startActivityForResult(
          std::make_unique<EpubReaderChapterSelectionActivity>(renderer, mappedInput, epub, tocIndex),
          [this](const ActivityResult& result) {
            if (result.isCancelled) {
              openReaderMenu();
              return;
            }
            if (!std::holds_alternative<ChapterResult>(result.data)) {
              // Close (X): back to the book, no jump.
              requestUpdate();
              return;
            }
            const auto& chapterResult = std::get<ChapterResult>(result.data);
            RenderLock lock;
            clearDeferredReposition();
            currentSpineIndex = chapterResult.spineIndex;
            pendingAnchor = chapterResult.anchor;
            nextPageNumber = 0;
            section.reset();
            requestUpdate();
          });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::FOOTNOTES: {
      openFootnoteSelect(true);
      break;
    }
    case EpubReaderMenuActivity::MenuAction::BLUETOOTH:
    case EpubReaderMenuActivity::MenuAction::NIGHT_MODE:
      // Handled in-place by EpubReaderMenuActivity so its On/Off value updates
      // without closing the menu.
      break;
    case EpubReaderMenuActivity::MenuAction::FRONTLIGHT:
      // Handled in-place by EpubReaderMenuActivity using the live frontlight HAL.
      break;
    case EpubReaderMenuActivity::MenuAction::GO_TO_PERCENT: {
      const int initialPercent = bookPercentFor(chapterPosition());
      startActivityForResult(
          std::make_unique<EpubReaderPercentSelectionActivity>(renderer, mappedInput, initialPercent),
          [this](const ActivityResult& result) {
            if (result.isCancelled) {
              openReaderMenu();
            } else {
              jumpToPercent(std::get<PercentResult>(result.data).percent);
            }
          });
      break;
    }
    case EpubReaderMenuActivity::MenuAction::DICTIONARY: {
      openDictionaryWordSelect();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::DISPLAY_QR: {
      if (section && section->currentPage >= 0 && section->currentPage < section->pageCount) {
        std::string fullText = section->getTextFromSectionFile();
        if (!fullText.empty()) {
          startActivityForResult(std::make_unique<QrDisplayActivity>(renderer, mappedInput, fullText),
                                 [this](const ActivityResult&) { openReaderMenu(); });
          break;
        }
      }
      requestUpdate();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::GO_HOME: {
      activityManager.goToLibrary();
      return;
    }
    case EpubReaderMenuActivity::MenuAction::DELETE_CACHE: {
      {
        RenderLock lock;
        if (epub && section) {
          uint16_t backupSpine = currentSpineIndex;
          uint16_t backupPage = section->currentPage;
          uint16_t backupPageCount = section->pageCount;
          if (onLastPageOfBook()) backupSpine = epub->getSpineItemsCount();
          section.reset();
          epub->clearCache();
          epub->setupCacheDir();
          if (!saveProgress(backupSpine, backupPage, backupPageCount)) {
            LOG_ERR("ERS", "Failed to save progress before cache clear");
          }
        }
      }
      activityManager.goToLibrary();
      return;
    }
    case EpubReaderMenuActivity::MenuAction::SCREENSHOT: {
      {
        RenderLock lock;
        pendingScreenshot = true;
      }
      requestUpdate();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::SYNC: {
      launchKOReaderSync(syncStartedFromMenu);
      syncStartedFromMenu = false;
      break;
    }
    case EpubReaderMenuActivity::MenuAction::BOOKMARKS: {
      startActivityForResult(
          std::make_unique<EpubReaderBookmarksActivity>(renderer, mappedInput, epub, epub->getPath()),
          progressChangeResultHandler);
      break;
    }
    case EpubReaderMenuActivity::MenuAction::SAVE_CLIPPING: {
      startClipSelection();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::VIEW_CLIPPINGS: {
      openClippings();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::TOGGLE_BOOKMARK: {
      addBookmark();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::XRAY: {
      openXRay();
      break;
    }
    case EpubReaderMenuActivity::MenuAction::TAP_TARGETS: {
      startActivityForResult(std::make_unique<TapTargetsActivity>(renderer, mappedInput),
                             [this](const ActivityResult&) { requestUpdate(); });
      break;
    }
  }
}

unsigned long EpubReaderActivity::confirmLongPressThreshold() const {
  // The setting is hidden on these boards, so a stale stored value must not act.
  if (BoardConfig::hasTouch()) return 0;
  switch (SETTINGS.longPressMenuFunction) {
    case CrossPointSettings::LP_MENU_BOOKMARK:
    case CrossPointSettings::LP_MENU_DICTIONARY:
    case CrossPointSettings::LP_MENU_CREATE_CLIPPING:
    case CrossPointSettings::LP_MENU_FOOTNOTES:
      return ReaderUtils::BOOKMARK_HOLD_MS;
    case CrossPointSettings::LP_MENU_KOSYNC:
      return KOREADER_STORE.hasCredentials() ? ReaderUtils::GO_HOME_MS : 0;
    case CrossPointSettings::LP_MENU_READER_MENU:
    case CrossPointSettings::LP_MENU_DISABLED:
    default:
      return 0;
  }
}

bool EpubReaderActivity::launchKOReaderSync(const bool fromMenu) {
  flushReaderSession();
  {
    // The sync lends the framebuffer away; its status lines need this screen back (StatusLine.h).
    RenderLock lock;
    statusline::keepScreen(renderer);
  }

  // Without a KOReader server the sync activity only brings the device online
  // and drains that outbox; a failed join exits back to the reader with the
  // events still queued.
  if (!KOREADER_STORE.hasCredentials()) {
    auto sync = std::make_unique<KOReaderSyncActivity>(renderer, mappedInput, epub->getPath(), getCurrentPosition(),
                                                       SavedProgressPosition{}, "", /*pluginEventsOnly=*/true);
    if (fromMenu) sync->statusInHeaderRow();
    activityManager.replaceActivity(std::move(sync));
    return true;
  }

  RenderLock renderLock;

  const int currentPage = section ? section->currentPage : nextPageNumber;
  const int totalPages = section ? section->estimatedTotalPages() : cachedChapterTotalPageCount;

  CrossPointPosition localPos = getCurrentPosition();
  SavedProgressPosition localKoPos;
  const int tocIdx = epub->getTocIndexForSpineIndex(currentSpineIndex);
  std::string localChapterName = (tocIdx >= 0) ? epub->getTocItem(tocIdx).title : "";
  const std::string savedEpubPath = epub->getPath();

  if (!saveProgress(currentSpineIndex, currentPage, totalPages)) {
    LOG_ERR("KOSync", "Aborting sync because current progress could not be saved");
    pendingSyncSaveError = true;
    requestUpdate();
    return true;
  }

  LOG_DBG("KOSync", "Releasing epub for sync (heap before: %u)", (unsigned)ESP.getFreeHeap());
  {
    if (section) {
      nextPageNumber = section->currentPage;
    }
    discardOverlayPage();
    ImageBlock::releaseRenderCache();
    ImageBlock::setExtractor(nullptr, nullptr);
    section.reset();
    if (auto* fcm = renderer.getFontCacheManager()) {
      fcm->releaseSdFontCaches();
    }
    // No rendering may run while the chapter mapper borrows the framebuffer.
    {
      GfxRenderer::FrameBufferLoan loan(renderer);
      localKoPos = ProgressMapper::toSavedProgress(epub, localPos);
    }
    // The destructor can no longer save the back-stack once epub is gone.
    if (footnoteDepth > 0) saveLinkStack();
    rememberBookOnceRendered();
#if CROSSPOINT_VECTOR_FONTS
    bookFontSystem.close();
#endif
    epub.reset();
  }
  LOG_DBG("KOSync", "Epub released (heap after: %u)", (unsigned)ESP.getFreeHeap());

  auto sync = std::make_unique<KOReaderSyncActivity>(renderer, mappedInput, savedEpubPath, localPos,
                                                     std::move(localKoPos), std::move(localChapterName));
  if (fromMenu) sync->statusInHeaderRow();
  activityManager.replaceActivity(std::move(sync));
  return true;
}

void EpubReaderActivity::applyInitialOrientation() {
  ReaderActivity::applyInitialOrientation();
  appliedOrientation = SETTINGS.orientation;
}

void EpubReaderActivity::applyOrientation(const uint8_t orientation) {
  // Also runs when SETTINGS already holds the new value but this layout was
  // built for the old one — that is what an external change looks like here.
  if (SETTINGS.orientation == orientation && appliedOrientation == orientation) {
    return;
  }

  RenderLock lock(*this);
  if (section) {
    rememberCurrentContentOffset();
    cachedSpineIndex = currentSpineIndex;
    cachedChapterTotalPageCount = section->pageCount;
    nextPageNumber = section->currentPage;
  }

  if (SETTINGS.orientation != orientation) {
    SETTINGS.orientation = orientation;
    SETTINGS.saveToFile();
  }
  ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);
  appliedOrientation = orientation;
  section.reset();
}

void EpubReaderActivity::toggleAutoPageTurn(const uint8_t selectedPageTurnOption) {
  if (selectedPageTurnOption == 0 || selectedPageTurnOption >= std::size(PAGE_TURN_RATES)) {
    automaticPageTurnActive = false;
    return;
  }

  lastPageTurnTime = millis();
  pageTurnDuration = (1UL * 60 * 1000) / PAGE_TURN_RATES[selectedPageTurnOption];
  automaticPageTurnActive = true;

  // Room for the note about it, which Crossguide shows in the menu only.
  const uint8_t statusBarHeight = UITheme::getInstance().getStatusBarHeight();
  if (!UITheme::getInstance().isKaft() &&
      (statusBarHeight == 0 || statusBarHeight == UITheme::getInstance().getProgressBarHeight())) {
    RenderLock lock;
    if (section) {
      rememberCurrentContentOffset();
      cachedSpineIndex = currentSpineIndex;
      cachedChapterTotalPageCount = section->pageCount;
      nextPageNumber = section->currentPage;
    }
    section.reset();
  }
}

bool EpubReaderActivity::pageTurn(bool isForwardTurn) {
  RenderLock lock;
  return pageTurnLocked(isForwardTurn);
}

bool EpubReaderActivity::pageTurnLocked(bool isForwardTurn) {
  if (!section) return false;
  // A "Bluetooth failed" note has been read: the page this turn paints shows the title again.
  bleturner::acknowledgeLinkNote();
  clearDeferredReposition();
  if (isForwardTurn) {
    if (section->currentPage < section->pageCount - 1 || section->isBuilding()) {
      section->currentPage++;
      lastPageTurnTime = millis();
      return true;
    } else if (currentSpineIndex + 1 < epub->getSpineItemsCount()) {
      nextPageNumber = 0;
      currentSpineIndex++;
      section.reset();
      lastPageTurnTime = millis();
      return true;
    } else {
      currentSpineIndex = epub->getSpineItemsCount();
      lastPageTurnTime = millis();
      return true;
    }
  } else {
    if (section->currentPage > 0) {
      section->currentPage--;
      lastPageTurnTime = millis();
      return true;
    } else if (currentSpineIndex > 0) {
      nextPageNumber = 0;
      pendingPageJump = std::numeric_limits<uint16_t>::max();
      currentSpineIndex--;
      section.reset();
      lastPageTurnTime = millis();
      return true;
    }
  }
  return false;
}

bool EpubReaderActivity::skipPages(int amount) {
  if (!section) return false;
  bleturner::acknowledgeLinkNote();
  if (amount > 0) {
    RenderLock lock;
    nextPageNumber = 0;
    currentSpineIndex++;
    section.reset();
    return true;
  } else {
    if (section->currentPage > 0) {
      section->currentPage = 0;
      return true;
    } else if (currentSpineIndex > 0) {
      RenderLock lock;
      nextPageNumber = 0;
      currentSpineIndex--;
      section.reset();
      return true;
    }
  }
  return false;
}

// Failed protected open: show the standard option dialog (wrapped message)
// instead of silently falling back to the previous screen. Exact error
// strings are set by openProtectedBook (ContentProtection.cpp).
bool EpubReaderActivity::handleLoadFailure() {
  if (loadProtectionError.empty()) return false;
  const std::string& perr = loadProtectionError;
  StrId msg = StrId::STR_DRM_PROTECTED_FILE;
  bool offerSync = false;
  if (perr == "access expired") {
    msg = StrId::STR_LOAN_EXPIRED;
  } else if (perr == "loan date unverified") {
    msg = StrId::STR_LOAN_TIME_UNVERIFIED;
    offerSync = true;
  }
  const char* options[2] = {I18N.get(offerSync ? StrId::STR_CLOCK_SYNC_NOW : StrId::STR_OK_BUTTON),
                            I18N.get(StrId::STR_OK_BUTTON)};
  loadFailurePopup.showMessage("", I18N.get(msg), options, offerSync ? 2 : 1, -1, [this, offerSync](const int index) {
    if (offerSync && index == 0) {
      beginLoanTimeSync();
      return;
    }
    finish();
  });
  requestUpdate();
  return true;  // stay alive; the popup's Back dismiss lands in loop()'s !epub finish
}

void EpubReaderActivity::beginLoanTimeSync() {
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    LOG_ERR("ERS", "OOM: Wi-Fi selection for loan time sync");
    finish();
    return;
  }
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) {
    if (result.isCancelled || WiFi.status() != WL_CONNECTED) {
      finish();
      return;
    }
    statusline::show(renderer, tr(STR_STATUS_SETTING_CLOCK), statusline::Tone::Working, statusline::Where::Reader);
    const bool synced = trustedtime::syncNow(5000);
    statusline::clear();
    WiFi.disconnect(false);
    delay(30);
    if (!synced) {
      // Reopening would hit the same unverified-time refusal: offer a retry.
      const char* options[2] = {I18N.get(StrId::STR_RETRY), I18N.get(StrId::STR_OK_BUTTON)};
      loadFailurePopup.showMessage("", I18N.get(StrId::STR_CLOCK_SYNC_FAIL), options, 2, 0, [this](const int index) {
        if (index == 0) {
          beginLoanTimeSync();
          return;
        }
        finish();
      });
      requestUpdate();
      return;
    }
    APP_STATE.openEpubPath = bookPath;
    APP_STATE.saveToFile();
    // Reboot straight back into this book with a clean heap (no-op on touch
    // boards, which fall through to the in-place relaunch below).
    silentRestartToReader();
    activityManager.goToReader(bookPath);
  });
}

void EpubReaderActivity::render(RenderLock&& lock) {
  if (loadFailurePopup.isActive()) {
    renderer.clearScreen();
    loadFailurePopup.processRender(renderer, mappedInput);
    return;
  }
  ReaderActivity::render(std::move(lock));
}

bool EpubReaderActivity::remoteShortcut(const bool readerMenu) {
  if (!section) return false;
  automaticPageTurnActive = false;
  if (!readerMenu) {
    startClipSelection();
  } else {
    openOverlay(Overlay::Toolbar);
  }
  return true;
}

bool EpubReaderActivity::isAtEndOfBook() const { return epub && currentSpineIndex >= epub->getSpineItemsCount(); }

void EpubReaderActivity::onReturnFromEndOfBook() {
  if (epub && epub->getSpineItemsCount() > 0) {
    currentSpineIndex = epub->getSpineItemsCount() - 1;
    nextPageNumber = 0;
    pendingPageJump = std::numeric_limits<uint16_t>::max();
  }
}

// A started build runs to the end of the chapter, one bounded step per idle loop frame, so the
// parser and its page LUT are freed soon (and a radio stopped for the build comes back with no
// parser alive). Not while the radio holds the heap, and not in a spine whose background build
// failed.
bool EpubReaderActivity::backgroundBuildWanted() const {
  return section && section->isBuilding() && !bleturner::holdsHeap() && currentSpineIndex != backgroundBuildFailedSpine;
}

bool EpubReaderActivity::skipLoopDelay() {
  // The main loop holds the render lock while querying this hint. It keeps yielding while a button
  // is down: a press that starts inside a long build step gets its second debounce sample ~5 ms
  // after the step instead of after a 10 ms sleep.
  return overlay == Overlay::None && !buildHeapPaused && backgroundBuildWanted();
}

void EpubReaderActivity::renderBook() {
  currentPageLinks.clear();
  if (!epub) return;
  // One snapshot per render: the loop task may change `overlay` mid-render, and
  // the page frame and the sheet push must agree on whether a sheet is open.
  const bool sheetOpen = overlay != Overlay::None;
  // A radio start in flight takes ~50 KB while the stack comes up: the page waits for it rather than
  // take the heap beside it (X3: abort() in a page restore at free 22,676 B). About 20 ms, once a visit.
  bleturner::settleStart();
  // Runs under the render task's RenderLock; catches every requestUpdate()
  // exit from the overlay while its deferred chrome refresh is still pending.
  settleOverlayRefresh();

  // The old page snapshot must not compete with chapter builds for heap.
  // An open overlay gets a fresh snapshot after the new page is rendered.
  discardOverlayPage();

  // "Couldn't save your place" goes in this page's status line slot.
  if (pendingSyncSaveError) {
    pendingSyncSaveError = false;
    syncSaveErrorTime = std::max(1UL, millis());
  }

  const auto showBuildError = [this](const char* message = nullptr) {
    renderer.clearScreen();
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    clearBuildMessage();
    dropBuildPageSnapshot();
    if (UITheme::getInstance().isKaft()) {
      // Figma 484:32202: no header; "Failed to index" with "Invalid book" under it (a custom message is the title).
      drawMessageScreen(renderer, MessageIcon::Error, message ? message : tr(STR_FAILED_TO_INDEX),
                        message ? nullptr : tr(STR_INVALID_BOOK));
      renderer.displayBuffer();
    } else {
      GUI.drawPopup(renderer, message ? message : tr(STR_INDEX_FAILED));
    }
    automaticPageTurnActive = false;
  };

  if (currentSpineIndex < 0) currentSpineIndex = 0;
  if (currentSpineIndex > epub->getSpineItemsCount()) currentSpineIndex = epub->getSpineItemsCount();

  if (currentSpineIndex == epub->getSpineItemsCount()) {
    return;
  }

  int orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft;
  renderer.getOrientedViewableTRBL(&orientedMarginTop, &orientedMarginRight, &orientedMarginBottom,
                                   &orientedMarginLeft);
  orientedMarginTop += SETTINGS.screenMargin;
  orientedMarginLeft += SETTINGS.screenMargin;
  orientedMarginRight += SETTINGS.screenMargin;

  // Crossguide's page is text only: its status bar is in the menu (renderMenuStatusBar).
  const bool textOnly = UITheme::getInstance().isKaft();
  const uint8_t statusBarHeight = textOnly ? 0 : UITheme::getReaderStatusBarHeight();

  if (automaticPageTurnActive && !textOnly &&
      (statusBarHeight == 0 || statusBarHeight == UITheme::getInstance().getProgressBarHeight())) {
    orientedMarginBottom +=
        SETTINGS.screenMargin + statusBarHeight + UITheme::getInstance().getMetrics().statusBarVerticalMargin;
  } else if (statusBarHeight > 0) {
    // The status bar is measured from the glass edge (KaftStatusBar), not from the
    // bezel inset, so the inset isn't counted again; the text stops the design's
    // 12 px above the bar's own padding. statusBarOffsetY lowers the status line
    // toward the edge; the text follows it down.
    const int statusLane = SETTINGS.statusBarSpec().textLaneVisible(true)
                               ? std::max(0, statusBarHeight - std::min(UITheme::getStatusBarOffsetY(renderer), 11))
                               : statusBarHeight;
    orientedMarginBottom = statusLane + designToLogical(renderer, 12);
  } else {
    orientedMarginBottom += SETTINGS.screenMargin;  // no status bar: the same margin as the top
  }

  const uint16_t viewportWidth = renderer.getScreenWidth() - orientedMarginLeft - orientedMarginRight;
  const uint16_t viewportHeight = renderer.getScreenHeight() - orientedMarginTop - orientedMarginBottom;
  updateStatusLineSlot(orientedMarginTop, orientedMarginLeft, orientedMarginRight);
  buildViewportWidth = viewportWidth;
  buildViewportHeight = viewportHeight;

  const ReaderRenderSpec renderSpec = SETTINGS.readerRenderSpec(viewportWidth, viewportHeight);

  if (!section) {
    idlePrewarmOffset = 0;
    const auto filepath = epub->getSpineItem(currentSpineIndex).href;
    LOG_DBG("ERS", "Loading file: %s, index: %d", filepath.c_str(), currentSpineIndex);
    section = std::unique_ptr<Section>(new Section(epub, currentSpineIndex, renderer));
    partialRebuildStartFailed = false;

    const bool cacheLoaded = section->loadSectionFile(renderSpec);
    if (cacheLoaded) {
      cachedChapterTotalPageCount = 0;
      cachedVisibleTextOffset.reset();
    }
    const bool cacheComplete = cacheLoaded && !section->isPartial();
    const bool explicitOffsetJump = pendingOffsetJump.has_value();
    const std::optional<uint32_t> offsetJump =
        explicitOffsetJump ? pendingOffsetJump
        : (pendingPageJump.has_value() || !pendingAnchor.empty() || currentSpineIndex != cachedSpineIndex)
            ? std::nullopt
            : cachedVisibleTextOffset;
    if (!cacheComplete) {
      if (section->isPartial()) {
        LOG_DBG("ERS", "Partial cache found (%d pages), resuming build...", section->pageCount);
      } else {
        LOG_DBG("ERS", "Cache not found, building...");
      }

      const bool needsFullBuild = pendingPercentJump;
      if (needsFullBuild) {
        statusline::show(renderer, tr(STR_STATUS_PREPARING_CHAPTER), statusline::Tone::Working,
                         statusline::Where::Reader);
        if (!UITheme::getInstance().isKaft()) pagesUntilFullRefresh = 1;
        // Nothing to repaint mid-build: the framebuffer comes back white from each loan.
        const auto popupFn = []() {};
        if (!makeRoomForChapterBuild()) {
          section.reset();
          showBuildError(tr(STR_BT_BUILD_REFUSED));
          return;
        }
        GfxRenderer::FrameBufferLoan loan(renderer);
        if (!section->createSectionFile(renderSpec, popupFn)) {
          LOG_ERR("ERS", "Failed to persist page data to SD");
          section.reset();
          loan.end();
          showBuildError();
          return;
        }
        loan.end();
      } else {
        const int target = pendingPageJump.has_value() ? *pendingPageJump : (nextPageNumber < 0 ? 0 : nextPageNumber);
        const bool anchorJump = !pendingAnchor.empty();

        if (section->isPartial() &&
            (anchorJump ? section->getPageForAnchor(pendingAnchor).has_value()
                        : target + PARTIAL_REBUILD_START_MARGIN < static_cast<int>(section->pageCount))) {
          LOG_DBG("ERS", "Partial covers target %d of %d; deferring extension build", target, section->pageCount);
        } else {
          const size_t spineBytes =
              epub->getCumulativeSpineItemSize(currentSpineIndex) -
              (currentSpineIndex > 0 ? epub->getCumulativeSpineItemSize(currentSpineIndex - 1) : 0);
          const bool willInflate = !section->hasHtmlCache();
          bool showPopup;
          if (anchorJump) {
            showPopup = !section->findAnchor(pendingAnchor).has_value() && spineBytes > BUILD_POPUP_BYTE_THRESHOLD;
          } else {
            const bool targetAvailable = target < static_cast<int>(section->pageCount);
            showPopup = !targetAvailable && ((spineBytes > BUILD_POPUP_BYTE_THRESHOLD && willInflate) ||
                                             target > BUILD_POPUP_PAGE_THRESHOLD);
          }
          if (showPopup) {
            statusline::show(renderer, tr(STR_STATUS_PREPARING_CHAPTER), statusline::Tone::Working,
                             statusline::Where::Reader);
            if (!UITheme::getInstance().isKaft()) pagesUntilFullRefresh = 1;
          }
          buildPopupPending = !showPopup;
          if (buildPopupPending) takeBuildPageSnapshot();
          // Section (re)builds are the heap-hungriest path (per-word
          // allocations for the whole section). Under TTF heap pressure, shed
          // every rebuildable font cache first — dropped glyphs re-fault on
          // demand after the build. Skipped for cpfont/builtin reading: the
          // release drops the persistent advance table and mini tables, which
          // would force SD metric re-reads on every fresh chapter for no gain.
          if (renderer.getTtfFonts().count(renderSpec.fontId) != 0) {
            if (auto* fcm = renderer.getFontCacheManager()) {
              fcm->releaseSdFontCaches();
            }
          }
          if (!makeRoomForChapterBuild()) {
            section.reset();
            buildPopupPending = false;
            showBuildError(tr(STR_BT_BUILD_REFUSED));
            return;
          }
          LOG_DBG("ERS", "Heap before section build: %u (max block %u)", (unsigned)ESP.getFreeHeap(),
                  (unsigned)ESP.getMaxAllocHeap());
          const unsigned long buildStartMs = millis();
          bool started;
          {
            GfxRenderer::FrameBufferLoan loan(renderer);
            started = section->startBuild(renderSpec, [this] { showBuildPopup(); });
          }
          if (!started) {
            LOG_ERR("ERS", "Failed to start section build");
            section.reset();
            buildPopupPending = false;
            showBuildError();
            return;
          }
          while (!section->isBuildComplete() &&
                 (anchorJump               ? !section->findAnchorDuringBuild(pendingAnchor)
                  : offsetJump.has_value() ? !section->buildReachedVisibleTextOffset(*offsetJump)
                                           : static_cast<int>(section->pageCount) <= target)) {
            if (buildPopupPending && millis() - buildStartMs >= BUILD_POPUP_DEADLINE_MS) {
              showBuildPopup();
            }
            // The render lock is held for the whole build, so the main loop
            // cannot power the EEGO A4 panel down; left powered it fuzzes.
            if (BoardConfig::isEegoA4()) display.controllerIdle();
            if (!section->buildSomeMore(BUILD_PAGES_PER_CHUNK)) {
              LOG_ERR("ERS", "Failed during incremental section build");
              section.reset();
              buildPopupPending = false;
              showBuildError();
              return;
            }
          }
          buildPopupPending = false;
          dropBuildPageSnapshot();
        }
      }
    } else {
      LOG_DBG("ERS", "Cache found, skipping build...");
    }

    if (pendingPageJump.has_value()) {
      section->currentPage = *pendingPageJump;
      pendingPageJump.reset();
    } else {
      section->currentPage = nextPageNumber;
      if (section->currentPage < 0) section->currentPage = 0;
    }

    if (offsetJump.has_value()) {
      if (const auto offsetPage = section->getPageForVisibleTextOffset(*offsetJump)) {
        section->currentPage = *offsetPage;
        clearDeferredReposition();
      }
    }
    if (explicitOffsetJump) {
      clearDeferredReposition();
    }
    pendingOffsetJump.reset();

    if (!pendingAnchor.empty()) {
      const auto page = section->findAnchor(pendingAnchor);
      if (page) {
        section->currentPage = *page;
        LOG_DBG("ERS", "Resolved anchor '%s' to page %d", pendingAnchor.c_str(), *page);
      }
      pendingAnchor.clear();
    }

    if (pendingPercentJump && section->pageCount > 0) {
      int newPage = static_cast<int>(pendingSpineProgress * static_cast<float>(section->pageCount));
      if (newPage >= section->pageCount) newPage = section->pageCount - 1;
      section->currentPage = newPage;
      pendingPercentJump = false;
    }
  }

  // The two loops below build on until the page to show exists.
  if ((section->isPartial() || section->isBuilding()) && section->currentPage >= static_cast<int>(section->pageCount) &&
      !makeRoomForChapterBuild()) {
    section.reset();
    showBuildError(tr(STR_BT_BUILD_REFUSED));
    return;
  }
  if (section->isPartial() && section->currentPage >= static_cast<int>(section->pageCount)) {
    statusline::show(renderer, tr(STR_STATUS_PREPARING_CHAPTER), statusline::Tone::Working, statusline::Where::Reader);
    if (!UITheme::getInstance().isKaft()) pagesUntilFullRefresh = 1;
  }
  while (section->isPartial() && section->currentPage >= static_cast<int>(section->pageCount)) {
    if (!section->isBuilding() && !section->startBuild(renderSpec)) {
      LOG_ERR("ERS", "Failed to start partial extension build");
      section.reset();
      showBuildError();
      return;
    }
    while (!section->isBuildComplete() && section->currentPage >= static_cast<int>(section->pageCount)) {
      if (!section->buildSomeMore(BUILD_PAGES_PER_CHUNK)) {
        LOG_ERR("ERS", "Failed during incremental section build");
        section.reset();
        showBuildError();
        return;
      }
    }
  }
  if (section->isBuilding()) {
    while (!section->isBuildComplete() && section->currentPage >= static_cast<int>(section->pageCount)) {
      if (!section->buildSomeMore(BUILD_PAGES_PER_CHUNK)) {
        LOG_ERR("ERS", "Failed during incremental section build");
        section.reset();
        showBuildError();
        return;
      }
    }
  }
  clearBuildMessage();  // the page it waited for replaces it in this frame

  if (!section->isBuilding() && section->pageCount > 0 &&
      section->currentPage >= static_cast<int>(section->pageCount)) {
    section->currentPage = section->pageCount - 1;
  }

  applyDeferredReposition();

  renderer.clearScreen();

  if (section->pageCount == 0) {
    LOG_DBG("ERS", "No pages to render");
    renderer.drawCenteredText(UI_12_FONT_ID, 300, tr(STR_EMPTY_CHAPTER), true, EpdFontFamily::BOLD);
    renderStatusBar();
    renderer.displayBuffer();
    pageBufferStale = false;
    automaticPageTurnActive = false;
    return;
  }

  if (section->currentPage < 0 || section->currentPage >= section->pageCount) {
    LOG_DBG("ERS", "Page out of bounds: %d (max %d)", section->currentPage, section->pageCount);
    renderer.drawCenteredText(UI_12_FONT_ID, 300, tr(STR_OUT_OF_BOUNDS), true, EpdFontFamily::BOLD);
    renderStatusBar();
    renderer.displayBuffer();
    automaticPageTurnActive = false;
    return;
  }

  updateBookmarkFlag();

  {
    auto p = section->loadPage(section->currentPage);
    if (!p) {
      LOG_ERR("ERS", "Failed to load page from SD - clearing section cache");
      automaticPageTurnActive = false;
      const bool giveUp = ++pageLoadRetryCount > MAX_PAGE_LOAD_RETRIES;
      section->abandonBuild();
      section->clearCache();
      section.reset();
      if (giveUp) {
        LOG_ERR("ERS", "Page load retry limit reached, aborting");
        pageLoadRetryCount = 0;
        renderer.clearScreen();
        renderer.drawCenteredText(UI_12_FONT_ID, 300, tr(STR_PAGE_LOAD_ERROR), true, EpdFontFamily::BOLD);
        renderer.displayBuffer();
        return;
      }
      requestUpdate();
      return;
    }
    pageLoadRetryCount = 0;

    currentPageVisibleOffset = p->visibleTextOffset;
    currentPageFootnotes = std::move(p->footnotes);
    currentPageLinks = std::move(p->links);
    currentPageLinkMarginLeft = orientedMarginLeft;
    currentPageLinkMarginTop = orientedMarginTop;

    const auto start = millis();
    renderContents(std::move(p), orientedMarginTop, orientedMarginRight, orientedMarginBottom, orientedMarginLeft,
                   sheetOpen);
    LOG_DBG("ERS", "Rendered page in %dms", millis() - start);
    lastRenderCompleteMs = millis();
    markPageRendered();
  }

  const int estimatedTotalPages = section->estimatedTotalPages();
  if (currentSpineIndex != lastSavedSpineIndex || section->currentPage != lastSavedPage ||
      estimatedTotalPages != lastSavedPageCount || onLastPageOfBook() != lastSavedAtEnd) {
    if (saveProgress(currentSpineIndex, section->currentPage, estimatedTotalPages)) {
      lastSavedSpineIndex = currentSpineIndex;
      lastSavedPage = section->currentPage;
      lastSavedPageCount = estimatedTotalPages;
    }
  }

  if (pendingScreenshot) {
    pendingScreenshot = false;
    ScreenshotUtil::takeScreenshot(renderer);
  }

  // Glyphs of a damaged .cpfont draw as blanks; say why, once per loaded font. Found while this
  // page drew, so the note shows from the next page on.
  if (SdCardFont::takeCorruptGlyphNotice()) {
    showFontDamagedMessage = true;
    fontDamagedMessageTime = millis();
  }

  pageBufferStale = false;  // the page is back in the framebuffer

  // Toolbar menu: overlay the toolbar / panel on top of the freshly rendered page.
  if (sheetOpen) {
    // The page just re-rendered under the overlay: refresh the snapshot that
    // backs panel->toolbar restores (any previous copy is stale).
    overlayPageStored = renderer.storeBwBuffer();
    ++overlayPaintsAfterRender;
    renderOverlay();
    // FAST, same as openOverlay: HALF's inverting pass flashes the sheet
    // (white, in night mode) on every repaint under an open panel. Any AA
    // residue a FAST differential leaves under the chrome has not shown in
    // practice; restore a HALF cleanup here if text ever visibly ghosts
    // through the sheet (see #2190 for the mechanism).
    pushOverlayRefresh();
  }
}

void EpubReaderActivity::onEndOfBookRendered() {
  automaticPageTurnActive = false;
  // Home reads this position as a finished book (100%).
  if (epub && !lastSavedAtEnd && !saveProgress(currentSpineIndex, 0, 0)) {
    LOG_ERR("ERS", "Failed to save end-of-book progress");
  }
  if (pendingSyncSaveError) {
    pendingSyncSaveError = false;
    statusline::show(renderer, tr(STR_STATUS_PLACE_NOT_SAVED), statusline::Tone::Note, statusline::Where::Reader);
    statusline::set(tr(STR_STATUS_PLACE_NOT_SAVED), statusline::Tone::Note, statusline::NOTE_MS);  // then let it go
  }
}

bool EpubReaderActivity::applyDeferredReposition() {
  if ((!cachedVisibleTextOffset.has_value() && cachedChapterTotalPageCount == 0) || !section || section->isBuilding()) {
    return false;
  }
  bool changed = false;
  if (currentSpineIndex == cachedSpineIndex) {
    int newPage = section->currentPage;
    bool mappedOffset = false;
    if (cachedVisibleTextOffset.has_value()) {
      if (const auto offsetPage = section->getPageForVisibleTextOffset(*cachedVisibleTextOffset)) {
        newPage = *offsetPage;
        mappedOffset = true;
      }
    }
    if (!mappedOffset && cachedChapterTotalPageCount > 0 && section->pageCount != cachedChapterTotalPageCount) {
      const float progress = static_cast<float>(section->currentPage) / static_cast<float>(cachedChapterTotalPageCount);
      newPage = static_cast<int>(progress * static_cast<float>(section->pageCount));
    }
    if (newPage < 0) newPage = 0;
    if (section->pageCount > 0 && newPage >= static_cast<int>(section->pageCount)) {
      newPage = section->pageCount - 1;
    }
    if (newPage != section->currentPage) {
      section->currentPage = newPage;
      changed = true;
    }
  }
  clearDeferredReposition();
  return changed;
}

void EpubReaderActivity::clearDeferredReposition() {
  cachedChapterTotalPageCount = 0;
  cachedVisibleTextOffset.reset();
}

bool EpubReaderActivity::saveProgress(int spineIndex, int currentPage, int pageCount) {
  // The book's confirmed last page saves the end-of-book position, which Home shows as 100%.
  const bool atEnd =
      spineIndex >= epub->getSpineItemsCount() ||
      (spineIndex == currentSpineIndex && section && currentPage == section->currentPage && onLastPageOfBook());
  if (atEnd) {
    const bool saved = EpubReaderUtils::saveProgress(*epub, epub->getSpineItemsCount(), 0, 0, std::nullopt);
    if (saved) lastSavedAtEnd = true;
    return saved;
  }
  std::optional<uint32_t> offset;
  if (section && spineIndex == currentSpineIndex && currentPage >= 0 && currentPage < section->pageCount) {
    offset = (currentPage == section->currentPage && currentPageVisibleOffset.has_value())
                 ? currentPageVisibleOffset
                 : section->getVisibleTextOffsetForPage(static_cast<uint16_t>(currentPage));
  }
  const bool saved = EpubReaderUtils::saveProgress(*epub, spineIndex, currentPage, pageCount, offset);
  if (saved) lastSavedAtEnd = false;
  return saved;
}

// The Library's "Page X of Y": the status bar's estimate, written when the
// book is left or the device sleeps (not per page turn), and dropped while the
// current layout has no estimate yet.
void EpubReaderActivity::cacheLibraryState() {
  if (!epub || !section || section->currentPage < 0 || section->pageCount == 0) return;
  const auto [bookPage, bookPages] = estimatedBookPage(section->currentPage + 1, section->pageCount);
  if (bookPage == cachedBookPage && bookPages == cachedBookPages) return;
  if (bookPages > 0) {
    BookPagesFile::writeAtomic(epub->getCachePath(), bookPage, bookPages);
  } else {
    BookPagesFile::remove(epub->getCachePath());
  }
  cachedBookPage = bookPage;
  cachedBookPages = bookPages;
}

void EpubReaderActivity::rememberCurrentContentOffset() {
  cachedVisibleTextOffset.reset();
  if (section && section->currentPage >= 0 && section->currentPage < section->pageCount) {
    cachedVisibleTextOffset = section->getVisibleTextOffsetForPage(static_cast<uint16_t>(section->currentPage));
  }
}

void EpubReaderActivity::renderContents(std::unique_ptr<Page> page, const int orientedMarginTop,
                                        const int orientedMarginRight, const int orientedMarginBottom,
                                        const int orientedMarginLeft, const bool sheetOpen) {
  const ReaderUtils::ReaderRefreshScope readerRefresh;
  const auto t0 = millis();
  const int fontId = SETTINGS.getReaderFontId();
  ImageBlock::clearRenderFailures();

  struct PxcSlotGuard {
    ~PxcSlotGuard() { ImageBlock::releaseRenderCache(); }
  } pxcSlotGuard;

  auto* fcm = renderer.getFontCacheManager();
  auto scope = fcm->createPrewarmScope();
  page->render(renderer, fontId, orientedMarginLeft, orientedMarginTop);
  // Scan the status bar too: a CJK book/chapter title redirected to the SD
  // fallback font joins the page's single batch prewarm instead of triggering
  // its own SD pass after the scope ends.
  renderStatusBar();
  scope.endScanAndPrewarm();
  const auto tPrewarm = millis();

  // Black & White images: the page turns as plain B/W, images dither in the
  // B/W pass and text keeps its usual anti-aliasing.
  const bool imageGrayscale = SETTINGS.imageRendering != CrossPointSettings::IMAGES_DISPLAY_BW;
  struct DitherScope {
    GfxRenderer& renderer;
    ~DitherScope() { renderer.setDitherImagesInBw(false); }
  } ditherScope{renderer};
  renderer.setDitherImagesInBw(!imageGrayscale);
  const bool pageHasImages = imageGrayscale && page->hasImages();
  // Images keep every gray level on panels that otherwise render the text
  // overlay with fewer.
  struct FullToneScope {
    ~FullToneScope() { display.setOverlayFullTone(false); }
  } fullToneScope;
  display.setOverlayFullTone(pageHasImages);
  const bool pageHasImagesNeedingDecode = pageHasImages && page->hasImagesNeedingDecode();
  const bool manualRefreshPending = forcedRefreshPending;
  forcedRefreshPending = false;
  const bool cleanImageBasePending = manualRefreshPending || pagesUntilFullRefresh <= 1;
  const bool needsTextGrayscale = SETTINGS.textAntiAliasing;
  const bool needsAnyGrayscale = needsTextGrayscale || pageHasImages;
  const bool absoluteImageGrayscale =
      pageHasImages && !gpio.deviceIsX3() &&
      (display.getController() == HalDisplay::Controller::UC8279 || BoardConfig::isPicco()) &&
      renderer.grayscaleCapabilities(HalDisplay::GrayscaleMode::Absolute).supported();
  const auto grayscale = renderer.grayscaleCapabilities(absoluteImageGrayscale ? HalDisplay::GrayscaleMode::Absolute
                                                                               : HalDisplay::GrayscaleMode::Overlay);
  pageShownWithGrays = needsAnyGrayscale && grayscale.supported();
  const bool tiledGrayscale = needsAnyGrayscale && grayscale.stripUploads;
  // Paper Mono only (no other panel combines): defer the B/W base activation so
  // the gray planes join it in a single waveform. Displaying the base
  // separately makes the gray pass re-drive the whole text body — a visible
  // flash on every AA page. The EEGO A4 combines image pages too: its driver
  // then shows base and grays itself instead of repainting a displayed base.
  const bool combinedGrayscaleBase = tiledGrayscale && (!pageHasImages || BoardConfig::isEegoA4()) &&
                                     grayscale.base == HalDisplay::GrayscaleBase::Combined;
  const bool overlapRefresh = tiledGrayscale && grayscale.asyncBase && !pageHasImages;
  auto renderGrayscalePass = [&]() {
    // A4 gray planes replace the full page, including its clipping highlights.
    if (BoardConfig::isEegoA4()) drawClippingHighlights(*page, fontId, orientedMarginTop, orientedMarginLeft);
    if (absoluteImageGrayscale || needsTextGrayscale) {
      page->render(renderer, fontId, orientedMarginLeft, orientedMarginTop);
    } else {
      page->renderImages(renderer, fontId, orientedMarginLeft, orientedMarginTop);
    }
    // A4 replaces the whole frame with its gray planes, including the status bar.
    if (absoluteImageGrayscale || BoardConfig::isEegoA4()) renderStatusBar();
  };

#if CROSSPOINT_GRAY_UI
  // A page goes out as one gray frame, as the menus do, so its edges and the
  // status bar get the UI's gray levels instead of the B/W base plus overlay
  // below. Images add their two grayscale planes to the same frame. In night
  // mode pages with images keep the overlay path.
  // Four-tone panels (X4 Pro) keep their own faster text path below and use a
  // gray frame only under an open sheet: the sheet's gray frame then shows page
  // and sheet together, and the bare page never flashes up.
  const size_t imagePlaneBytes =
      static_cast<size_t>(renderer.getDisplayWidthBytes()) * static_cast<size_t>(renderer.getDisplayHeight());
  bool grayPage = renderer.hasGray16Panel() ? needsTextGrayscale && (!page->hasImages() || !display.isInverted())
                                            : sheetOpen && !page->hasImages();
  if (grayPage && pageHasImages) {
#ifdef BOARD_HAS_PSRAM
    if (!grayPlanes || grayPlaneCapacity < imagePlaneBytes) {
      grayPlanes.reset();
      grayPlaneCapacity = 0;
      grayPlanes = HalMemory::allocatePsram(2 * imagePlaneBytes);
      if (grayPlanes) grayPlaneCapacity = imagePlaneBytes;
    }
    grayPage = static_cast<bool>(grayPlanes);
#else
    grayPage = false;
#endif
  }
  if (grayPage && renderer.beginGrayFrame()) {
    pageShownWithGrays = true;
    if (pageHasImagesNeedingDecode && !sheetOpen) {
      page->renderWithImagePlaceholders(renderer, fontId, orientedMarginLeft, orientedMarginTop);
      renderStatusBar();
      renderer.displayBuffer(HalDisplay::FAST_REFRESH);
      renderer.clearScreen();
    }
    drawClippingHighlights(*page, fontId, orientedMarginTop, orientedMarginLeft);
    page->render(renderer, fontId, orientedMarginLeft, orientedMarginTop);
    renderStatusBar();
#ifdef BOARD_HAS_PSRAM
    if (pageHasImages) {
      uint8_t* const lsb = grayPlanes.get();
      uint8_t* const msb = lsb + imagePlaneBytes;
      for (const bool lsbPlane : {true, false}) {
        renderer.setRenderMode(lsbPlane ? GfxRenderer::GRAYSCALE_LSB : GfxRenderer::GRAYSCALE_MSB);
        renderer.beginStripTarget(lsbPlane ? lsb : msb, 0, renderer.getDisplayHeight());
        renderer.clearScreen(0x00);
        page->renderImages(renderer, fontId, orientedMarginLeft, orientedMarginTop);
        renderer.endStripTarget();
      }
      renderer.setRenderMode(GfxRenderer::BW);
      renderer.recordGrayPlanes(lsb, msb);
    }
#endif
    // A menu sheet is open: renderBook() paints it over this page and pushes
    // the one frame, so the bare page is never shown. endGrayFrame keeps the
    // recorded levels for the sheet's own gray frame to build on.
    if (!sheetOpen) {
      ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh);
    }
    renderer.endGrayFrame();
    LOG_DBG("ERS", "Page render (gray frame): images=%d total=%lums", pageHasImages ? 1 : 0, millis() - t0);
    return;
  }
#endif

  if (pageHasImagesNeedingDecode) {
    page->renderWithImagePlaceholders(renderer, fontId, orientedMarginLeft, orientedMarginTop);
    renderStatusBar();
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
    renderer.clearScreen();
  }

  [[maybe_unused]] const bool drewClippingHighlights =
      drawClippingHighlights(*page, fontId, orientedMarginTop, orientedMarginLeft);
  page->render(renderer, fontId, orientedMarginLeft, orientedMarginTop);
  renderStatusBar();
  const auto tBwRender = millis();

  if (absoluteImageGrayscale) {
    const auto baseMode = cleanImageBasePending ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH;
    if (!renderer.displayGrayscaleBase(HalDisplay::GrayscaleMode::Absolute, baseMode)) {
      LOG_ERR("ERS", "Could not start absolute image page; displaying B/W");
      ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh);
      return;
    }
    LOG_DBG("ERS", "Image page: absolute grayscale waveform");
    pagesUntilFullRefresh = 1;
  } else if (pageHasImages && !combinedGrayscaleBase) {
    // Image pages use one base refresh before the grayscale pass. FAST leaves
    // the panel receptive to the gray waveform; pending cleanup still honors
    // the scheduled/manual HALF refresh.
    renderer.displayBuffer(cleanImageBasePending ? HalDisplay::HALF_REFRESH : HalDisplay::FAST_REFRESH);
    pagesUntilFullRefresh = 1;
  } else if (combinedGrayscaleBase) {
    // Stash the base without activating; displayGrayBuffer() below commits
    // base + grays as one waveform.
    ReaderUtils::displayBaseWithRefreshCycle(renderer, pagesUntilFullRefresh);
  } else if (needsAnyGrayscale) {
    if (pagesUntilFullRefresh <= 1) {
      // A cleanup refresh settles X3 correctly only when its grayscale
      // preconditioning waveform runs before the gray planes are written.
      renderer.displayBuffer(HalDisplay::HALF_REFRESH);
      renderer.preconditionGrayscale();
      pagesUntilFullRefresh = SETTINGS.getRefreshFrequency();
    } else if (overlapRefresh) {
      ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh, /*async=*/true);
    } else {
      renderer.displayGrayscaleBase(HalDisplay::FAST_REFRESH);
      pagesUntilFullRefresh--;
    }
  } else {
    ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh);
  }
  const auto tDisplay = millis();

  if (tiledGrayscale) {
    constexpr int STRIP_ROWS = 80;
    const int gh = renderer.getDisplayHeight();
    const int gwBytes = renderer.getDisplayWidthBytes();
    const size_t planeBytes = static_cast<size_t>(gwBytes) * gh;

#ifdef BOARD_HAS_PSRAM
    if (!grayPlanes || grayPlaneCapacity < planeBytes) {
      grayPlanes.reset();
      grayPlaneCapacity = 0;
      grayPlanes = HalMemory::allocatePsram(2 * planeBytes);
      if (grayPlanes) grayPlaneCapacity = planeBytes;
    }
#endif
    const int stripRows =
#ifdef BOARD_HAS_PSRAM
        grayPlanes ? gh :
#endif
                   STRIP_ROWS;

    auto renderPlaneToBuffer = [&](const bool lsbPlane, uint8_t* buf) {
      renderer.setRenderMode(lsbPlane ? GfxRenderer::GRAYSCALE_LSB : GfxRenderer::GRAYSCALE_MSB);
      for (int y = 0; y < gh; y += stripRows) {
        const int rows = (gh - y < stripRows) ? (gh - y) : stripRows;
        renderer.beginStripTarget(buf + static_cast<size_t>(y) * gwBytes, y, rows);
        renderer.clearScreen(absoluteImageGrayscale ? 0xFF : 0x00);
        renderGrayscalePass();
        renderer.endStripTarget();
      }
    };

    constexpr size_t PLANE_BUF_HEADROOM = 60000;
    constexpr size_t PLANE_BUF_MAX_ALLOC_RESERVE = 16 * 1024;
    const auto planeBufFits = [planeBytes] {
      return ESP.getFreeHeap() >= planeBytes + PLANE_BUF_HEADROOM &&
             ESP.getMaxAllocHeap() >= planeBytes + PLANE_BUF_MAX_ALLOC_RESERVE;
    };
    uint8_t* lsbPlaneBuf = nullptr;
    uint8_t* msbPlaneBuf = nullptr;
#ifdef BOARD_HAS_PSRAM
    if (grayPlanes) {
      lsbPlaneBuf = grayPlanes.get();
      msbPlaneBuf = grayPlanes.get() + planeBytes;
    }
#endif
    auto internalLsb =
        (!lsbPlaneBuf && overlapRefresh && planeBufFits()) ? makeUniqueNoThrow<uint8_t[]>(planeBytes) : nullptr;
    auto internalMsb = (internalLsb && planeBufFits()) ? makeUniqueNoThrow<uint8_t[]>(planeBytes) : nullptr;
    if (internalLsb) {
      lsbPlaneBuf = internalLsb.get();
      msbPlaneBuf = internalMsb.get();
    }

    if (lsbPlaneBuf) {
#ifdef BOARD_HAS_PSRAM
      // Images and EEGO A4 clipping highlights need separate plane passes.
      if (grayPlanes && !page->hasImages() && (!drewClippingHighlights || !BoardConfig::isEegoA4())) {
        renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
        renderer.beginGrayPairTarget(lsbPlaneBuf, msbPlaneBuf, gh);
        renderer.clearScreen(absoluteImageGrayscale ? 0xFF : 0x00);
        renderGrayscalePass();
        renderer.endStripTarget();
      } else
#endif
      {
        renderPlaneToBuffer(true, lsbPlaneBuf);
        if (msbPlaneBuf) renderPlaneToBuffer(false, msbPlaneBuf);
      }
      const auto tGrayRender = millis();

      renderer.waitRefreshComplete();
      const auto tWait = millis();

      renderer.writeGrayscalePlaneStrip(true, lsbPlaneBuf, 0, gh);
      if (msbPlaneBuf) {
        renderer.writeGrayscalePlaneStrip(false, msbPlaneBuf, 0, gh);
      } else {
        renderPlaneToBuffer(false, lsbPlaneBuf);
        renderer.writeGrayscalePlaneStrip(false, lsbPlaneBuf, 0, gh);
      }
      const auto tGrayWrite = millis();

      renderer.displayGrayBuffer();
      renderer.setRenderMode(GfxRenderer::BW);
      const auto tGrayDisplay = millis();

      renderer.cleanupGrayscaleWithFrameBuffer();
      const auto tEnd = millis();

      LOG_DBG("ERS",
              "Page render (tiled async): prewarm=%lums bw_render=%lums display=%lums gray_render=%lums "
              "wait=%lums gray_write=%lums gray_display=%lums cleanup=%lums total=%lums (planes buffered: %d)",
              tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, tGrayRender - tDisplay, tWait - tGrayRender,
              tGrayWrite - tWait, tGrayDisplay - tGrayWrite, tEnd - tGrayDisplay, tEnd - t0, msbPlaneBuf ? 2 : 1);
    } else {
      auto scratch = makeUniqueNoThrow<uint8_t[]>(static_cast<size_t>(gwBytes) * STRIP_ROWS);
      renderer.waitRefreshComplete();
      if (!scratch) {
        LOG_ERR("ERS", "OOM: grayscale strip scratch (%d bytes); skipping AA this page", gwBytes * STRIP_ROWS);
        if (overlapRefresh || combinedGrayscaleBase) {
          // The BW refresh ran the shadow-free async path, so controller RAM's
          // differential baseline was never rebuilt. Even with AA skipped it must
          // be re-synced from the intact BW framebuffer, or the next differential
          // update diffs against stale contents. On the combined-base path the
          // base activation is still deferred; this cleanup commits it so the
          // page reaches the panel even without its grays.
          renderer.cleanupGrayscaleWithFrameBuffer();
        }
        if (absoluteImageGrayscale) {
          // The absolute base may not have shown the page; cancel it and show B/W.
          renderer.setRenderMode(GfxRenderer::BW);
          ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh);
        }
      } else {
        renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
        for (int y = 0; y < gh; y += STRIP_ROWS) {
          const int rows = (gh - y < STRIP_ROWS) ? (gh - y) : STRIP_ROWS;
          renderer.beginStripTarget(scratch.get(), y, rows);
          renderer.clearScreen(absoluteImageGrayscale ? 0xFF : 0x00);
          renderGrayscalePass();
          renderer.endStripTarget();
          renderer.writeGrayscalePlaneStrip(true, scratch.get(), y, rows);
        }
        const auto tGrayLsb = millis();

        renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
        for (int y = 0; y < gh; y += STRIP_ROWS) {
          const int rows = (gh - y < STRIP_ROWS) ? (gh - y) : STRIP_ROWS;
          renderer.beginStripTarget(scratch.get(), y, rows);
          renderer.clearScreen(absoluteImageGrayscale ? 0xFF : 0x00);
          renderGrayscalePass();
          renderer.endStripTarget();
          renderer.writeGrayscalePlaneStrip(false, scratch.get(), y, rows);
        }
        const auto tGrayMsb = millis();

        renderer.displayGrayBuffer();
        renderer.setRenderMode(GfxRenderer::BW);
        const auto tGrayDisplay = millis();

        renderer.cleanupGrayscaleWithFrameBuffer();
        const auto tCleanup = millis();

        const auto tEnd = millis();
        LOG_DBG("ERS",
                "Page render (tiled): prewarm=%lums bw_render=%lums display=%lums gray_lsb=%lums "
                "gray_msb=%lums gray_display=%lums cleanup=%lums total=%lums",
                tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, tGrayLsb - tDisplay, tGrayMsb - tGrayLsb,
                tGrayDisplay - tGrayMsb, tCleanup - tGrayDisplay, tEnd - t0);
      }
    }
  } else {
    if (needsAnyGrayscale) {
      if (!renderer.storeBwBuffer()) {
        LOG_ERR("ERS", "Failed to store BW buffer for grayscale render; skipping grayscale this page");
        if (absoluteImageGrayscale) {
          renderer.setRenderMode(GfxRenderer::BW);
          ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh);
        }
        return;
      }
      const auto tBwStore = millis();

      renderer.clearScreen(absoluteImageGrayscale ? 0xFF : 0x00);
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_LSB);
      renderGrayscalePass();
      renderer.copyGrayscaleLsbBuffers();
      const auto tGrayLsb = millis();

      renderer.clearScreen(absoluteImageGrayscale ? 0xFF : 0x00);
      renderer.setRenderMode(GfxRenderer::GRAYSCALE_MSB);
      renderGrayscalePass();
      renderer.copyGrayscaleMsbBuffers();
      const auto tGrayMsb = millis();

      renderer.displayGrayBuffer();
      const auto tGrayDisplay = millis();
      renderer.setRenderMode(GfxRenderer::BW);
      renderer.restoreBwBuffer();
      const auto tBwRestore = millis();

      const auto tEnd = millis();
      LOG_DBG("ERS",
              "Page render: prewarm=%lums bw_render=%lums display=%lums bw_store=%lums "
              "gray_lsb=%lums gray_msb=%lums gray_display=%lums bw_restore=%lums total=%lums",
              tPrewarm - t0, tBwRender - tPrewarm, tDisplay - tBwRender, tBwStore - tDisplay, tGrayLsb - tBwStore,
              tGrayMsb - tGrayLsb, tGrayDisplay - tGrayMsb, tBwRestore - tGrayDisplay, tEnd - t0);
    } else {
      const auto tEnd = millis();
      LOG_DBG("ERS", "Page render: prewarm=%lums bw_render=%lums display=%lums total=%lums", tPrewarm - t0,
              tBwRender - tPrewarm, tDisplay - tBwRender, tEnd - t0);
    }
  }
}

int EpubReaderActivity::clippingAtPoint(const Page& page, const int x, const int y) const {
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int fontId = SETTINGS.getReaderFontId();
  const uint32_t signature =
      readerRenderSpecSignature(SETTINGS.readerRenderSpec(buildViewportWidth, buildViewportHeight));
  uint16_t wordIndex = 0;
  for (const auto& element : page.elements) {
    if (element->getTag() != TAG_PageLine) continue;
    const auto& line = static_cast<const PageLine&>(*element);
    const auto& block = line.getBlock();
    if (!block || !block->valid()) continue;
    for (uint16_t i = 0; i < block->wordCount(); ++i) {
      const char* text = block->wordText(i);
      if (!clippingText::hasVisibleText(text)) continue;
      const auto style = static_cast<EpdFontFamily::Style>(block->wordStyle(i) & ~EpdFontFamily::UNDERLINE);
      const int width = renderer.getTextAdvanceX(clippingWordFont(renderer, fontId, *block, i), block->laidOutWord(i),
                                                 style, block->getBlockStyle().characterSpacing);
      if (width <= 0) continue;
      const uint16_t index = wordIndex++;
      const Rect rect =
          clippingWordRect(renderer, fontId, line, i, top + SETTINGS.screenMargin, left + SETTINGS.screenMargin, width);
      if (x < rect.x || x >= rect.x + rect.width || y < rect.y || y >= rect.y + rect.height) continue;
      const auto range = block->wordSourceRange(i);
      for (size_t j = 0; j < CLIPPINGS.clippingCount(); ++j) {
        if (clippingContainsWord(*CLIPPINGS.clippingAt(j), currentSpineIndex, section->currentPage, section->pageCount,
                                 signature, index, range.start, range.end))
          return static_cast<int>(j);
      }
    }
  }
  return -1;
}

bool EpubReaderActivity::drawClippingHighlights(const Page& page, const int fontId, const int orientedMarginTop,
                                                const int orientedMarginLeft) const {
  if (!section || !CLIPPINGS.hasClippings() || section->currentPage < 0 || section->currentPage >= section->pageCount) {
    return false;
  }

  size_t chapterClippings = 0;
  for (size_t i = 0; i < CLIPPINGS.clippingCount(); ++i) {
    if (CLIPPINGS.clippingAt(i)->spineIndex == currentSpineIndex) ++chapterClippings;
  }
  if (!chapterClippings) return false;

  const auto started = millis();
  size_t highlightedWords = 0;
  const uint16_t currentPage = static_cast<uint16_t>(section->currentPage);
  const uint32_t layoutSignature =
      readerRenderSpecSignature(SETTINGS.readerRenderSpec(buildViewportWidth, buildViewportHeight));
  const auto isHighlighted = [&](const uint16_t wordIndex, const TextBlock::SourceRange range) {
    // ponytail: scan at most 256 C3 / 1024 S3 clippings per word; index by chapter if this becomes slow.
    for (size_t index = 0; index < CLIPPINGS.clippingCount(); ++index) {
      const Clipping& clipping = *CLIPPINGS.clippingAt(index);
      if (clippingContainsWord(clipping, static_cast<uint16_t>(currentSpineIndex), currentPage, section->pageCount,
                               layoutSignature, wordIndex, range.start, range.end))
        return true;
    }
    return false;
  };

  const auto fillHighlight = [&](const int x, const int y, const int width, const int height) {
    if (BoardConfig::isEegoA4() && renderer.getRenderMode() != GfxRenderer::BW) {
      // Gray planes start at zero and use set bits for ink, opposite to B/W.
      // MSB plane only: light gray.
      if (renderer.getRenderMode() != GfxRenderer::GRAYSCALE_MSB) return;
      for (int py = y + (y & 1); py < y + height; py += 2) {
        for (int px = x + (x & 1); px < x + width; px += 2) renderer.drawPixel(px, py, false);
      }
    } else {
      renderer.fillRectDither(x, y, width, height, Color::LightGray);
    }
  };

  uint16_t pageWordIndex = 0;
  for (const auto& element : page.elements) {
    if (element->getTag() != TAG_PageLine) continue;
    const auto& line = static_cast<const PageLine&>(*element);
    const auto& block = line.getBlock();
    if (!block || !block->valid()) continue;
    bool hasPreviousHighlight = false;
    int previousHighlightX = 0;
    int previousHighlightWidth = 0;
    for (uint16_t i = 0; i < block->wordCount(); ++i) {
      const char* text = block->wordText(i);
      if (!clippingText::hasVisibleText(text)) continue;
      const auto style = static_cast<EpdFontFamily::Style>(block->wordStyle(i) & ~EpdFontFamily::UNDERLINE);
      int width = renderer.getTextAdvanceX(clippingWordFont(renderer, fontId, *block, i), block->laidOutWord(i), style,
                                           block->getBlockStyle().characterSpacing);
      if (width <= 0) continue;
      const uint16_t wordIndex = pageWordIndex++;
      if (!isHighlighted(wordIndex, block->wordSourceRange(i))) {
        hasPreviousHighlight = false;
        continue;
      }

      const Rect rect = clippingWordRect(renderer, fontId, line, i, orientedMarginTop, orientedMarginLeft, width);
      const int x = rect.x;
      const int y = rect.y;
      width = rect.width;
      if (width > 0) {
        const int highlightRight = x + width;
        const int previousHighlightRight = previousHighlightX + previousHighlightWidth;
        if (hasPreviousHighlight && previousHighlightRight < x) {
          fillHighlight(previousHighlightRight, y, x - previousHighlightRight, renderer.getLineHeight(fontId));
        } else if (hasPreviousHighlight && highlightRight < previousHighlightX) {
          fillHighlight(highlightRight, y, previousHighlightX - highlightRight, renderer.getLineHeight(fontId));
        }
        fillHighlight(x, y, width, renderer.getLineHeight(fontId));
        previousHighlightX = x;
        previousHighlightWidth = width;
        hasPreviousHighlight = true;
        ++highlightedWords;
      } else {
        hasPreviousHighlight = false;
      }
    }
  }
  LOG_DBG("CLIP", "Highlight pass: chapter_clips=%u highlighted_words=%u time=%lums",
          static_cast<unsigned>(chapterClippings), static_cast<unsigned>(highlightedWords), millis() - started);
  return highlightedWords != 0;
}

void EpubReaderActivity::renderStatusBar() const {
  // The status line message: build, note, Bluetooth link.
  statusline::Tone noteTone;
  const char* note = readerNote(linkNoteTitle.draw(true, bleturner::linkNote()), noteTone);
  if (!UITheme::getInstance().isKaft()) {
    drawStatusBar(note);  // other themes: the note stands in for the title, as the Bluetooth note did
    return;
  }
  if (currentPageBookmarked) kaftBookmarkCorner(renderer);
  if (!note) return;
  const statusline::Slot& slot = statusline::readerSlot();  // set by updateStatusLineSlot
  renderer.fillRect(slot.rect.x, slot.rect.y, slot.rect.width, slot.rect.height, false);
  statusline::drawText(renderer, slot.rect, slot.fontId, note, noteTone);
  statusline::markDrawn();
}

// Without the battery, which the menu has in its top row.
int EpubReaderActivity::menuStatusBarHeight() {
  auto sb = SETTINGS.statusBarSpec();
  sb.showBattery = false;
  const bool lane = sb.textLaneVisible(halClock.isAvailable());
  const int height = GUI.statusBarReserve(lane, sb.progressBarHeightPx);
  // The text sits lower by the board's offset, clamped as KaftStatusBar clamps it (to its 11 px padding);
  // what is above it keeps a little clearance.
  constexpr int LANE_CLEARANCE = 4;
  const int offset = std::min<int>(BoardConfig::ACTIVE.statusBarOffsetY, 11);
  return lane ? std::max(height, height + LANE_CLEARANCE - offset) : height;
}

void EpubReaderActivity::drawStatusBar(const char* note) const {
  const int currentPage = section ? section->currentPage + 1 : 1;
  const float pageCount = section ? section->estimatedTotalPages() : 1;
  const float sectionChapterProg = (pageCount > 0) ? (static_cast<float>(currentPage) / pageCount) : 0;
  const float bookProgress = !epub     ? 0
                             : section ? static_cast<float>(pageEndPercent())
                                       : epub->calculateProgress(currentSpineIndex, sectionChapterProg) * 100;

  std::string title;
  int textYOffset = 0;
  const auto sb = SETTINGS.statusBarSpec();
  const bool kaft = UITheme::getInstance().isKaft();
  if (note) {
    title = note;
  } else if (automaticPageTurnActive) {
    title = tr(STR_AUTO_TURN_ENABLED) + std::to_string(60 * 1000 / pageTurnDuration);
    const uint8_t statusBarHeight = UITheme::getInstance().getStatusBarHeight();
    if (statusBarHeight == 0 || statusBarHeight == UITheme::getInstance().getProgressBarHeight()) {
      textYOffset += UITheme::getInstance().getMetrics().statusBarVerticalMargin;
    }
  } else if (sb.titleMode == CrossPointSettings::STATUS_BAR_TITLE::CHAPTER_TITLE) {
    // The lookup reads book.bin; a page render draws the bar several times.
    if (statusTitleSpine != currentSpineIndex && epub) {
      const int tocIndex = epub->getTocIndexForSpineIndex(currentSpineIndex);
      statusTitle = tocIndex != -1 ? epub->getTocItem(tocIndex).title : tr(STR_UNNAMED);
      statusTitleSpine = currentSpineIndex;
    }
    title = epub ? statusTitle : tr(STR_UNNAMED);
  } else if (sb.titleMode == CrossPointSettings::STATUS_BAR_TITLE::BOOK_TITLE) {
    title = epub ? epub->getTitle() : "";
  }

  BaseTheme::StatusBarExtras extras;
  extras.battery = !kaft;
  if (sb.progressBarMode == CrossPointSettings::STATUS_BAR_PROGRESS_BAR::BOOK_PROGRESS) {
    if (SETTINGS.statusBarChapterMarks != 0) {
      if (!chapterMarksLoaded) loadChapterMarks();
      extras.chapterMarks = &chapterMarks;
    }
  }
  if (sb.bookPageNumbers) {
    const auto [bookPage, bookPages] = estimatedBookPage(currentPage, static_cast<int>(pageCount));
    extras.bookPage = bookPage;
    extras.bookPageCount = bookPages;
  }
  GUI.drawStatusBar(renderer, bookProgress, currentPage, pageCount, title, 0, textYOffset, true,
                    !kaft && currentPageBookmarked, section ? section->isBuilding() : false, &extras);
}

bool EpubReaderActivity::loadSpineEnds() const {
  if (spineEndsLoaded) return true;
  const int spines = epub ? epub->getSpineItemsCount() : 0;
  if (spines <= 0 || !epub || epub->getBookSize() == 0) return false;
  spineEnds.resize(spines);
  uint32_t previous = 0;
  for (int i = 0; i < spines; ++i) {
    // A failed metadata read can return a smaller total; keep the sizes rising.
    previous = std::max(previous, static_cast<uint32_t>(epub->getCumulativeSpineItemSize(i)));
    spineEnds[i] = previous;
  }
  spinePages.assign(spines, 0);
  spineEndsLoaded = true;
  return true;
}

void EpubReaderActivity::loadChapterMarks() const {
  chapterMarks.clear();
  if (!loadSpineEnds()) return;
  chapterMarksLoaded = true;
  const int spines = static_cast<int>(spineEnds.size());
  const uint32_t bookSize = spineEnds.back();
  // Each contents entry is a read from book.bin, under the render lock.
  constexpr int kMaxTocEntries = 1000;
  const int tocCount = epub->getTocItemsCount();
  if (bookSize == 0 || tocCount <= 0 || tocCount > kMaxTocEntries) return;

  // Chapters start at their spine item (a chapter that starts mid-file has no
  // position before that file is laid out). Books split into parts would show
  // only the parts at the top level, so the deepest contents level that still
  // gives at most kMaxMarks segments is used.
  constexpr size_t kMaxMarks = 40;
  std::vector<std::pair<uint8_t, uint16_t>> entries;  // level, mark
  entries.reserve(tocCount);
  for (int i = 0; i < tocCount; ++i) {
    const auto entry = epub->getTocItem(i);
    if (entry.spineIndex <= 0 || entry.spineIndex >= spines) continue;
    const auto mark = static_cast<uint16_t>(static_cast<uint64_t>(spineEnds[entry.spineIndex - 1]) * 1000 / bookSize);
    if (mark > 0 && mark < 1000) entries.emplace_back(entry.level, mark);
  }
  std::vector<uint8_t> levels;
  for (const auto& entry : entries) levels.push_back(entry.first);
  std::sort(levels.begin(), levels.end());
  levels.erase(std::unique(levels.begin(), levels.end()), levels.end());
  std::vector<uint16_t> marks;
  for (const uint8_t maxLevel : levels) {
    marks.clear();
    for (const auto& [level, mark] : entries) {
      if (level <= maxLevel) marks.push_back(mark);
    }
    std::sort(marks.begin(), marks.end());
    marks.erase(std::unique(marks.begin(), marks.end()), marks.end());
    if (marks.size() > kMaxMarks) {
      // Still show a long top level, down to segments of about 7 px.
      if (chapterMarks.empty() && marks.size() <= 100) chapterMarks = marks;
      break;
    }
    chapterMarks = marks;
  }
}

std::pair<int, int> EpubReaderActivity::estimatedBookPage(const int currentPage, const int chapterPages) const {
  if (!loadSpineEnds()) return {0, 0};
  const int spines = static_cast<int>(spineEnds.size());
  if (spines == 0 || currentSpineIndex < 0 || currentSpineIndex >= spines || chapterPages <= 0) return {0, 0};
  // Page counts are only valid for the layout settings they were made with.
  const uint32_t spec = readerRenderSpecSignature(SETTINGS.readerRenderSpec(buildViewportWidth, buildViewportHeight));
  if (spec != spinePagesSpec) {
    std::fill(spinePages.begin(), spinePages.end(), 0);
    spinePagesSpec = spec;
  }
  // A partial section's pageCount is only how far it has been laid out.
  if (section && !section->isBuilding() && !section->isPartial()) {
    spinePages[currentSpineIndex] = static_cast<uint16_t>(std::min<int>(section->pageCount, UINT16_MAX));
  }
  const auto spineBytes = [this](const int i) { return spineEnds[i] - (i > 0 ? spineEnds[i - 1] : 0); };

  // Bytes per page from the chapters laid out so far, else from this one.
  uint64_t knownBytes = 0;
  uint64_t knownPages = 0;
  for (int i = 0; i < spines; ++i) {
    if (spinePages[i] == 0) continue;
    knownBytes += spineBytes(i);
    knownPages += spinePages[i];
  }
  if (spinePages[currentSpineIndex] == 0) {
    knownBytes += spineBytes(currentSpineIndex);
    knownPages += chapterPages;
  }
  // A cover or title page alone gives a wild ratio: wait for real text.
  constexpr uint64_t kMinSampleBytes = 8 * 1024;
  if (knownBytes < kMinSampleBytes || knownPages == 0) return {0, 0};
  const float bytesPerPage = static_cast<float>(knownBytes) / static_cast<float>(knownPages);
  const auto pagesOf = [&](const int i) {
    if (spinePages[i] != 0) return static_cast<float>(spinePages[i]);
    const uint32_t bytes = spineBytes(i);
    return bytes == 0 ? 0.0f : std::max(1.0f, static_cast<float>(bytes) / bytesPerPage);
  };
  float before = 0.0f;
  float after = 0.0f;
  for (int i = 0; i < currentSpineIndex; ++i) before += pagesOf(i);
  for (int i = currentSpineIndex + 1; i < spines; ++i) after += pagesOf(i);
  const int page = static_cast<int>(before + 0.5f) + currentPage;
  const int total = std::max(page, static_cast<int>(before + 0.5f) + chapterPages + static_cast<int>(after + 0.5f));
  return {page, total};
}

// ---------------------------------------------------------------------------
// Toolbar reader menu
// ---------------------------------------------------------------------------

namespace {
// Reader menu ids: a touch target or the button cursor routes one of these back.
// Positive; ReaderToolbarUi::kDismiss is -1. ID_PAGE_TURN_OPTION + k opens the
// PageTurning option sheet k (kPageTurnOptions), ID_STATUS_BAR_OPTION + k the
// Status bar option sheet k (kStatusBarOptions), ID_AUTO_OPTION + n is the auto
// page turn segment for PAGE_TURN_RATES index n, ID_FONT_OPTION + n the font
// picker row for font n (0 = built-in) and ID_VALUE_OPTION + n option n of the
// current option sheet, so those four must stay last.
enum MenuId : int {
  ID_PLACE = 1,  // the icon strip: + navstrip::Place
  ID_NAVIGATION = ID_PLACE + navstrip::COUNT,
  ID_TYPOGRAPHY,
  ID_SPACING,
  ID_ADVANCED,
  ID_ADD_BOOKMARK,
  ID_MORE,
  ID_BACK,
  ID_CHAPTERS,
  ID_GO_TO_PERCENT,
  ID_PERCENT_KEY_0,  // ten consecutive ids: the keypad routes ID_PERCENT_KEY_0 + digit
  ID_PERCENT_KEY_1,
  ID_PERCENT_KEY_2,
  ID_PERCENT_KEY_3,
  ID_PERCENT_KEY_4,
  ID_PERCENT_KEY_5,
  ID_PERCENT_KEY_6,
  ID_PERCENT_KEY_7,
  ID_PERCENT_KEY_8,
  ID_PERCENT_KEY_9,
  ID_PERCENT_DELETE,
  ID_PERCENT_CLEAR,
  ID_PERCENT_CONFIRM,
  ID_BOOKMARKS,
  ID_CLIPPINGS,
  ID_XRAY,
  ID_SYNC,
  ID_FONT,
  ID_SIZE,
  ID_WEIGHT,
  ID_FOCUS,
  ID_ORIENTATION,
  ID_LINE_SPACING,
  ID_WORD_SPACING,
  ID_CHAR_SPACING,
  ID_PARA_SPACING,
  ID_PAGE_PREV,
  ID_PAGE_NEXT,
  ID_INDENT,
  ID_ALIGN,
  ID_MARGIN,
  ID_HYPHENATION,
  ID_EMBEDDED,
  ID_PUBLISHER,
  ID_TEXT_AA,
  ID_SCREENSHOT,
  ID_PAGE_QR,
  ID_DELETE_CACHE,
  ID_AUTO_TURN,
  ID_TAP_TARGETS,
  ID_SIZE_MINUS,
  ID_SIZE_PLUS,
  ID_SIZE_TRACK,
  ID_MARGIN_MINUS,
  ID_MARGIN_PLUS,
  ID_MARGIN_TRACK,
  ID_DICTIONARY,
  ID_VOCAB_HISTORY,
  ID_IMAGE_DISPLAY,
  ID_PAGE_TURNING,
  ID_STATUS_BAR,
  ID_STATUS_BOOK_PERCENT,
  ID_STATUS_CHAPTER_MARKS,
  ID_STATUS_THICKNESS,  // + 0..2: the thickness segments of the Progress bar screen
  ID_STATUS_THICKNESS_1,
  ID_STATUS_THICKNESS_2,
  ID_PAGE_TURN_OPTION,
  ID_STATUS_BAR_OPTION = ID_PAGE_TURN_OPTION + 16,
  ID_AUTO_OPTION = ID_STATUS_BAR_OPTION + 16,
  ID_FONT_OPTION = ID_AUTO_OPTION + 16,
  ID_VALUE_OPTION = ID_FONT_OPTION + 256,
};
static_assert(static_cast<int>(std::size(PAGE_TURN_RATES)) < ID_FONT_OPTION - ID_AUTO_OPTION,
              "auto turn ids run into font ids");
static_assert(SdCardFontRegistry::MAX_SD_FAMILIES + 1 < ID_VALUE_OPTION - ID_FONT_OPTION,
              "font ids run into value ids");

constexpr StrId kOrientIds[] = {StrId::STR_PORTRAIT, StrId::STR_LANDSCAPE_CW, StrId::STR_ORIENTATION_INVERTED,
                                StrId::STR_LANDSCAPE_CCW};
constexpr StrId kAlignIds[] = {StrId::STR_JUSTIFY, StrId::STR_ALIGN_LEFT, StrId::STR_CENTER, StrId::STR_ALIGN_RIGHT,
                               StrId::STR_BOOK_S_STYLE};
constexpr StrId kCharIds[] = {StrId::STR_SPACING_MINUS_2, StrId::STR_SPACING_MINUS_1, StrId::STR_SPACING_ZERO,
                              StrId::STR_SPACING_PLUS_1, StrId::STR_SPACING_PLUS_2};
constexpr StrId kTapTargetIds[] = {StrId::STR_TAP_TARGETS_COLUMNS, StrId::STR_TAP_TARGETS_ROWS,
                                   StrId::STR_TAP_TARGETS_MENU_TOP, StrId::STR_TAP_TARGETS_MENU_MIDDLE};
constexpr StrId kImageIds[] = {StrId::STR_IMAGES_DISPLAY, StrId::STR_IMAGES_PLACEHOLDER, StrId::STR_IMAGES_SUPPRESS,
                               StrId::STR_IMAGES_DISPLAY_BW};
static_assert(std::size(kImageIds) == CrossPointSettings::IMAGE_RENDERING_COUNT, "image labels");
constexpr StrId kGestureIds[] = {StrId::STR_TAP_AND_SWIPE, StrId::STR_TAP_ONLY, StrId::STR_SWIPE_ONLY,
                                 StrId::STR_INVERTED_TAP, StrId::STR_DISABLED};
static_assert(std::size(kGestureIds) == CrossPointSettings::PAGE_TURN_GESTURE_COUNT, "page turn gesture labels");
constexpr StrId kLongPressIds[] = {StrId::STR_LONG_PRESS_BEHAVIOR_OFF, StrId::STR_LONG_PRESS_BEHAVIOR_SKIP,
                                   StrId::STR_LONG_PRESS_BEHAVIOR_ORIENTATION};

// One option sheet under More options > Page turning or Advanced > Status bar: a
// radio list (or a segmented control) that writes one settings byte. The
// PageTurning and Status bar rows and their option sheets read these tables by index.
struct OptionSheet {
  StrId title;
  uint8_t CrossPointSettings::* field;
  const StrId* labels;
  uint8_t count;
  bool segmented;
  // Setting value of option i when it differs from i (display order is not enum order); null = i.
  const uint8_t* values = nullptr;
};
uint8_t optionValueOf(const OptionSheet& opt, const int i) {
  return opt.values ? opt.values[i] : static_cast<uint8_t>(i);
}
// Index of the saved choice among the options.
int optionIndexOf(const OptionSheet& opt) {
  const uint8_t value = SETTINGS.*opt.field;
  for (int i = 0; i < opt.count; ++i) {
    if (optionValueOf(opt, i) == value) return i;
  }
  return 0;
}
// Indices: 0 next page, 1 previous page, 2 side buttons, 3-5 shortcut button
// tap, double tap, long press, 6 page turn long press, 7 haptic feedback,
// 8 haptic intensity.
constexpr OptionSheet kPageTurnOptions[] = {
    {StrId::STR_NEXT_PAGE_GESTURE, &CrossPointSettings::pageTurnGesture, kGestureIds,
     static_cast<uint8_t>(std::size(kGestureIds)), false},
    {StrId::STR_PREV_PAGE_GESTURE, &CrossPointSettings::previousPageGesture, kGestureIds,
     static_cast<uint8_t>(std::size(kGestureIds)), false},
    {StrId::STR_PAGE_TURN_LONG_PRESS, &CrossPointSettings::longPressButtonBehavior, kLongPressIds,
     static_cast<uint8_t>(std::size(kLongPressIds)), false},
};

static_assert(std::size(kPageTurnOptions) < ID_STATUS_BAR_OPTION - ID_PAGE_TURN_OPTION,
              "page turn option ids run over");

constexpr StrId kPageNumberIds[] = {StrId::STR_HIDE, StrId::STR_CHAPTERS, StrId::STR_BOOK};
// Display order of the radio rows; the saved values follow in the matching *Values tables.
constexpr StrId kStatusProgressIds[] = {StrId::STR_HIDE, StrId::STR_CHAPTER, StrId::STR_BOOK};
constexpr uint8_t kStatusProgressValues[] = {CrossPointSettings::HIDE_PROGRESS, CrossPointSettings::CHAPTER_PROGRESS,
                                             CrossPointSettings::BOOK_PROGRESS};
constexpr StrId kThicknessIds[] = {StrId::STR_PROGRESS_BAR_THIN, StrId::STR_PROGRESS_BAR_MEDIUM,
                                   StrId::STR_PROGRESS_BAR_THICK};
constexpr StrId kStatusTitleIds[] = {StrId::STR_BOOK, StrId::STR_CHAPTERS, StrId::STR_HIDE};
constexpr StrId kClockIds[] = {StrId::STR_DIR_LEFT, StrId::STR_DIR_RIGHT, StrId::STR_HIDE};
constexpr uint8_t kClockValues[] = {CrossPointSettings::STATUS_BAR_CLOCK_LEFT,
                                    CrossPointSettings::STATUS_BAR_CLOCK_RIGHT,
                                    CrossPointSettings::STATUS_BAR_CLOCK_HIDE};
static_assert(std::size(kClockIds) == CrossPointSettings::STATUS_BAR_CLOCK_MODE_COUNT, "clock labels");
static_assert(std::size(kThicknessIds) == CrossPointSettings::STATUS_BAR_PROGRESS_BAR_THICKNESS_COUNT,
              "thickness labels");

// Status bar option screens, indexed by statusBarOption; the Status bar rows that
// open them are ID_STATUS_BAR_OPTION + index. Index 0 page numbers, 1 progress
// bar (its thickness segments and chapter markers are drawn by buildMenuSheet),
// 2 title, 3 clock. Values are applied with a re-layout.
constexpr OptionSheet kStatusBarOptions[] = {
    {StrId::STR_PAGE_NUMBERS, &CrossPointSettings::statusBarChapterPageCount, kPageNumberIds,
     static_cast<uint8_t>(std::size(kPageNumberIds)), false},
    {StrId::STR_PROGRESS_BAR, &CrossPointSettings::statusBarProgressBar, kStatusProgressIds,
     static_cast<uint8_t>(std::size(kStatusProgressIds)), false, kStatusProgressValues},
    {StrId::STR_TITLE, &CrossPointSettings::statusBarTitle, kStatusTitleIds,
     static_cast<uint8_t>(std::size(kStatusTitleIds)), false},
    {StrId::STR_CLOCK, &CrossPointSettings::statusBarClock, kClockIds, static_cast<uint8_t>(std::size(kClockIds)),
     false, kClockValues},
};
static_assert(std::size(kStatusBarOptions) < ID_AUTO_OPTION - ID_STATUS_BAR_OPTION, "status bar option ids run over");

#if CROSSPOINT_VECTOR_FONTS
constexpr StrId kWeightIds[] = {StrId::STR_WEIGHT_NORMAL, StrId::STR_WEIGHT_1, StrId::STR_WEIGHT_2,
                                StrId::STR_WEIGHT_3};
constexpr StrId kPublisherIds[] = {StrId::STR_STATE_OFF, StrId::STR_PUBLISHER_FONTS_ACCENTS,
                                   StrId::STR_PUBLISHER_FONTS_ALL};
#endif
static_assert(std::size(kAlignIds) == CrossPointSettings::PARAGRAPH_ALIGNMENT_COUNT, "alignment labels");
constexpr const char* kLineHeightLabels[] = {"0", "10", "20", "30", "45", "60", "75"};
static_assert(std::size(kLineHeightLabels) == CrossPointSettings::LINE_COMPRESSION_COUNT, "line height labels");
constexpr const char* kLetterLabels[] = {"-2", "-1", "0", "+1", "+2"};
static_assert(std::size(kLetterLabels) == std::size(kCharIds), "letter spacing labels");
constexpr int kIndentMax = 5;
constexpr int kMarginMin = CrossPointSettings::SCREEN_MARGIN_MIN;
constexpr int kMarginMax = CrossPointSettings::SCREEN_MARGIN_MAX;
constexpr int kMarginStep = CrossPointSettings::SCREEN_MARGIN_STEP;
constexpr int kMarginSteps = (kMarginMax - kMarginMin) / kMarginStep;
// Screen margin as a step index, 0 = SCREEN_MARGIN_MIN.
int screenMarginIndexOf(const uint8_t margin) {
  return (std::clamp(static_cast<int>(margin), kMarginMin, kMarginMax) - kMarginMin) / kMarginStep;
}

// The sync row shows when the KOReader account or a plugin subscriber exists
// (the same test the List menu uses).
bool syncAvailable() {
  bool canSync = KOREADER_STORE.hasCredentials();
  for (size_t event = 0; !canSync && event < static_cast<size_t>(pluginevents::Event::COUNT); ++event) {
    canSync = pluginevents::anySubscriber(static_cast<pluginevents::Event>(event));
  }
  return canSync;
}

// The Bluetooth row shows once a page turner is paired and the radio is built in.
}  // namespace

// Kaft rule: a sheet whose changes you need to see on the page shows the live,
// undimmed book (no header); every other sheet gets the header band and the dim.
// So the pickers that change how the page looks are live, and so are the Font,
// Spacing & layout and Advanced sheets (their toggles change the page).
bool EpubReaderActivity::isTextSheet(const Overlay o) {
  switch (o) {
    case Overlay::Typography:
    case Overlay::Font:
    case Overlay::FontSize:
    case Overlay::FontWeight:
    case Overlay::Spacing:
    case Overlay::Advanced:
    case Overlay::Orientation:
    case Overlay::LineHeight:
    case Overlay::WordSpacing:
    case Overlay::LetterSpacing:
    case Overlay::Indent:
    case Overlay::Alignment:
    case Overlay::Margin:
    case Overlay::Publisher:
    case Overlay::ImageDisplay:
    case Overlay::StatusBar:
    case Overlay::StatusBarOption:
      return true;
    default:
      return false;
  }
}

EpubReaderActivity::Overlay EpubReaderActivity::parentOf(const Overlay o) {
  switch (o) {
    case Overlay::Toolbar:
      return Overlay::None;
    case Overlay::GoToPercent:
      return Overlay::Navigation;
    case Overlay::Font:
    case Overlay::FontSize:
    case Overlay::FontWeight:
      return Overlay::Typography;
    case Overlay::Publisher:
    case Overlay::ImageDisplay:
    case Overlay::Dictionary:
      return Overlay::Advanced;
    case Overlay::PageTurnOption:
      return Overlay::PageTurning;
    case Overlay::StatusBar:
      return Overlay::Advanced;
    case Overlay::StatusBarOption:
      return Overlay::StatusBar;
    case Overlay::Orientation:
    case Overlay::LineHeight:
    case Overlay::WordSpacing:
    case Overlay::LetterSpacing:
    case Overlay::Indent:
    case Overlay::Alignment:
    case Overlay::Margin:
      return Overlay::Spacing;
    case Overlay::AutoTurn:
      return Overlay::PageTurning;
    case Overlay::PageTurning:
      return Overlay::Advanced;
    default:
      return Overlay::Toolbar;
  }
}

std::string EpubReaderActivity::currentChapterTitle() const {
  if (!epub) return "";
  const int tocIndex = epub->getTocIndexForSpineIndex(currentSpineIndex);
  if (tocIndex != -1) {
    return epub->getTocItem(tocIndex).title;
  }
  return tr(STR_UNNAMED);
}

std::string EpubReaderActivity::fontFamilyLabel() const {
  static constexpr StrId kFamily[] = {CrossPointSettings::BUILTIN_FONT_NAME};
  if (SETTINGS.sdFontFamilyName[0] != '\0') return SETTINGS.sdFontFamilyName;
  return I18N.get(kFamily[SETTINGS.fontFamily % CrossPointSettings::FONT_FAMILY_COUNT]);
}
// Live apply: persist, re-paginate, and let renderBook() redraw the page with
// the open panel back on top -- the book itself is the preview.
void EpubReaderActivity::applyTextSettingLive() {
  applyReaderTextSettings();
  discardOverlayPage();  // the stored page is laid out with the old settings
  requestUpdate();
}

// One step through the point sizes the active family ships, clamped at both ends.
void EpubReaderActivity::stepFontSize(const int direction) {
  const auto sizes = readerSizeSteps(readerFontPointSizes(&sdFontSystem.registry(), SETTINGS.sdFontFamilyName));
  if (sizes.empty()) return;
  const int idx = readerSizeStepIndex(sizes, SETTINGS.fontPointSize);
  const int next = std::clamp(idx + direction, 0, static_cast<int>(sizes.size()) - 1);
  if (next == idx && sizes[next] == SETTINGS.fontPointSize) return;
  SETTINGS.fontPointSize = sizes[next];
  haptic_feedback::touchAction();
  applyTextSettingLive();
}

// A radio or segment option of the current sheet (id ID_VALUE_OPTION + option):
// the setting is written and applied live, and the sheet stays open.
void EpubReaderActivity::selectSheetOption(const int option) {
  const auto set = [this](uint8_t& field, const int value) {
    if (field == value) return;
    field = static_cast<uint8_t>(value);
    applyTextSettingLive();
  };
  const Overlay current = overlay;
  switch (current) {
    case Overlay::Orientation:
      if (option == SETTINGS.orientation) return;
      applyOrientation(static_cast<uint8_t>(option));
      // The stored page is laid out for the old orientation.
      discardOverlayPage();
      requestUpdate();
      return;
    case Overlay::LineHeight:
      set(SETTINGS.lineSpacing, option);
      return;
    case Overlay::WordSpacing:
      set(SETTINGS.wordSpacing, CrossPointSettings::WORD_SPACING_MIN + option * CrossPointSettings::WORD_SPACING_STEP);
      return;
    case Overlay::LetterSpacing:
      set(SETTINGS.characterSpacing, option);
      return;
    case Overlay::Indent:
      set(SETTINGS.paragraphIndentSpaces, option);
      return;
    case Overlay::Alignment:
      set(SETTINGS.paragraphAlignment, option);
      return;
    case Overlay::ImageDisplay:
      set(SETTINGS.imageRendering, option);
      return;
    case Overlay::Dictionary: {
      // Row 0 is None; row n is the dictionary n - 1 of the scan.
      if (option < 0 || option > static_cast<int>(dictionaries.size())) return;
      const std::string name = option == 0 ? std::string() : dictionaries[option - 1].name;
      if (name == SETTINGS.dictionaryName) return;
      strncpy(SETTINGS.dictionaryName, name.c_str(), sizeof(SETTINGS.dictionaryName) - 1);
      SETTINGS.dictionaryName[sizeof(SETTINGS.dictionaryName) - 1] = '\0';
      SETTINGS.saveToFile();
      repaintOverlay();  // no re-layout: the dictionary is looked up on tap
      return;
    }
    case Overlay::PageTurnOption: {
      const OptionSheet& opt = kPageTurnOptions[pageTurnOption];
      if (option < 0 || option >= opt.count || (SETTINGS.*opt.field) == option) return;
      SETTINGS.*opt.field = static_cast<uint8_t>(option);
      SETTINGS.saveToFile();
      repaintOverlay();  // the book is not re-laid out
      return;
    }
    case Overlay::StatusBarOption: {
      const OptionSheet& opt = kStatusBarOptions[statusBarOption];
      if (option < 0 || option >= opt.count || (SETTINGS.*opt.field) == optionValueOf(opt, option)) return;
      SETTINGS.*opt.field = static_cast<uint8_t>(optionValueOf(opt, option));
      SETTINGS.saveToFile();
      repaintOverlay();  // the bar is in the menu only
      return;
    }
#if CROSSPOINT_VECTOR_FONTS
    case Overlay::FontWeight:
      set(SETTINGS.readerTextWeight, option);
      return;
    case Overlay::Publisher:
      set(SETTINGS.publisherFonts, option);
      return;
#endif
    default:
      return;
  }
}

// Screen margin by step index, clamped to the range. Applies live when the value changes.
bool EpubReaderActivity::setScreenMarginIndex(const int index) {
  const int value = kMarginMin + std::clamp(index, 0, kMarginSteps) * kMarginStep;
  if (value == SETTINGS.screenMargin) return false;
  SETTINGS.screenMargin = static_cast<uint8_t>(value);
  applyTextSettingLive();
  return true;
}

// Lift of a slider drag: applies the held position when it changed the setting,
// otherwise repaints the sheet.
void EpubReaderActivity::commitSliderDraft() {
  sliderDirty = false;
  const Overlay current = overlay;
  if (current == Overlay::FontSize) {
    const auto sizes = readerSizeSteps(readerFontPointSizes(&sdFontSystem.registry(), SETTINGS.sdFontFamilyName));
    if (!sizes.empty()) {
      const int last = static_cast<int>(sizes.size()) - 1;
      const int idx = std::clamp((sliderDraft * last + 500) / 1000, 0, last);
      if (sizes[idx] != SETTINGS.fontPointSize) {
        SETTINGS.fontPointSize = sizes[idx];
        applyTextSettingLive();
        return;
      }
    }
  } else if (current == Overlay::Margin) {
    if (setScreenMarginIndex((sliderDraft * kMarginSteps + 500) / 1000)) return;
  }
  repaintOverlay();
}

void EpubReaderActivity::discardOverlayPage() {
  if (!overlayPageStored) return;
  renderer.discardStoredBwBuffer();
  overlayPageStored = false;
}

// Push freshly painted overlay chrome. Where the panel supports it the refresh
// is fired deferred: the loop keeps polling input while the waveform runs, so
// the chrome answers taps and buttons the moment it is visible instead of only
// after a blocking displayBuffer() returns. Caller must hold the RenderLock.
void EpubReaderActivity::pushOverlayRefresh() {
  if (overlayGrayFrame) {
    // A gray frame is shown in one blocking call; nothing is left pending.
    renderer.displayMenu();
    endOverlayGrayFrame();
    return;
  }
  if (renderer.supportsAsyncRefresh()) {
    renderer.displayBufferAsync(HalDisplay::FAST_REFRESH);
    overlayRefreshPending = true;
  } else {
    renderer.displayBuffer(HalDisplay::FAST_REFRESH);
  }
}

void EpubReaderActivity::endOverlayGrayFrame() {
#if CROSSPOINT_GRAY_UI
  if (overlayGrayFrame) renderer.endGrayFrame();
#endif
  overlayGrayFrame = false;
}

// Wait out a pending deferred overlay refresh and reseed the panel's
// differential baseline from the framebuffer: the shadow-free async path skips
// the post-refresh resync, so without this the next FAST diff would run
// against the frame from before the chrome and leave stale pixels on the
// glass. Caller must hold the RenderLock.
void EpubReaderActivity::settleOverlayRefresh() {
  if (!overlayRefreshPending) return;
  overlayRefreshPending = false;
  renderer.cleanupGrayscaleWithFrameBuffer();  // waits, then reseeds the baseline
}

void EpubReaderActivity::scanDictionaries() { DictionaryRegistry::discover(dictionaries); }

void EpubReaderActivity::releaseDictionaries() { std::vector<DictionaryEntry>().swap(dictionaries); }

void EpubReaderActivity::openOverlay(Overlay target) {
  mappedInput.resetHomeButtonInput();
  const Overlay previous = overlay;
  const uint32_t paintsBefore = overlayPaintsAfterRender.load();
  if (!toolbarUi) toolbarUi = std::make_unique<ReaderToolbarUi>(renderer);
  if (previous == Overlay::None) toolbarUi->begin();
  // Button boards show the cursor frame from the start; the item cursor (-1)
  // stays unset until a button moves it. Touch boards show neither until then.
  panelCursorShown = !mappedInput.hasTouch();
  toolbarUi->sheet().cursor = -1;
  sliderDirty = false;  // a drag never carries into another sheet
  // Option sheets under Spacing return to it on the same page.
  if (target == Overlay::Spacing && previous != Overlay::Spacing && parentOf(previous) != Overlay::Spacing) {
    spacingPage = 0;
  }
  if ((target == Overlay::Typography || target == Overlay::Advanced) && previous != target &&
      parentOf(previous) != target) {
    settingsPage = 0;
  }
  if (target == Overlay::PageTurning && previous != target && parentOf(previous) != target) {
    pageTurningPage = 0;
  }
  if (target == Overlay::StatusBar && previous != target && parentOf(previous) != target) {
    statusBarPage = 0;
  }
  // Pickers open on the page that holds the current choice.
  if ((target == Overlay::Font || target == Overlay::Alignment || target == Overlay::Publisher ||
       target == Overlay::ImageDisplay || target == Overlay::Dictionary || target == Overlay::PageTurnOption ||
       target == Overlay::StatusBarOption) &&
      previous != target) {
    pickerPage = -1;
  }
  // The Dictionary sheet lists the folders found when it opens and frees them
  // when it is left. The render task reads the list only while that sheet is
  // published (below), so the SD scan runs without blocking it; freeing takes the lock.
  if (target == Overlay::Dictionary && previous != target) {
    scanDictionaries();
  } else if (previous == Overlay::Dictionary && target != Overlay::Dictionary) {
    RenderLock lock;
    releaseDictionaries();
  }
  // Publish the overlay only now that its state is set up: the render task
  // paints it as soon as it sees it open, and the early return below trusts
  // that paint.
  overlay = target;

  // The page is already on screen and still in the framebuffer, so paint the
  // chrome straight onto it and push one refresh. requestUpdate() would
  // re-render the whole page first: slow, and visibly wrong, since that repaint
  // lands before the overlay does.
  //
  // Refresh mode: FAST for every overlay paint, first open included. The AA
  // pass only grays glyph edges, and residue a FAST differential leaves under
  // the sheet has not shown in practice; it also self-heals on the
  // Xteink-class panels, whose close path re-renders the page. If text or
  // images ever visibly ghost through the chrome, restore a HALF cleanup on
  // the first open (see #2190 for the mechanism).
  if (section && !pageBufferStale) {
    // Serialize against the render task: renderBook may be mid-page (status
    // bar included) in the shared framebuffer, and painting the chrome from
    // the loop task at the same time interleaves the two frames.
    RenderLock lock;
    settleOverlayRefresh();
    if (previous == Overlay::None && overlayPaintsAfterRender.load() != paintsBefore) {
      // A page render was in flight: renderBook() finished it while this waited
      // for the lock, saw the overlay open, snapshotted the clean page and
      // painted the chrome. Doing it again here would snapshot the page with
      // the chrome on it and push a second refresh.
      return;
    }
    if (previous == Overlay::None) {
      // Snapshot the clean page so stepping back from a panel to the toolbar
      // (and closing, where supported) can restore it without a re-render.
      overlayPageStored = renderer.storeBwBuffer();
    } else if (overlayPageStored) {
      // Overlay -> overlay: wipe the previous chrome (toolbar header, sheet,
      // progress row) back to the clean page so none of it shows around or
      // through the new sheet; re-store for the next transition. No baseline
      // resync: the glass still shows the old chrome, and the differential
      // must keep diffing against it to erase it.
      renderer.restoreBwBuffer(/*resyncPanelBaseline=*/false);
      overlayPageStored = renderer.storeBwBuffer();
    } else {
      // No clean page to wipe the old chrome with: sheets over the visible
      // page would leave the previous header and dim around them. Re-render.
      requestUpdate();
      return;
    }
    renderOverlay();
    pushOverlayRefresh();
  } else {
    requestUpdate();  // no page in the framebuffer: renderBook() draws the overlay once it is
  }
}

// Xteink-class panels, and any page whose grays are not in the snapshot, re-render
// to restore them; otherwise the snapshot is restored.
void EpubReaderActivity::closeOverlayToPage() {
  StripTapTarget::clear();  // the page has no icon strip
  mappedInput.resetHomeButtonInput();
  overlay = Overlay::None;
  sliderDirty = false;
  if (dictionaries.capacity() != 0) {
    RenderLock lock;  // the render task reads the list while a sheet is up
    releaseDictionaries();
  }
  toolbarUi.reset();  // ~1 KB of interaction table + props, only needed while open
  if (BoardConfig::isEegoA4()) pagesUntilFullRefresh = 1;
  // A page whose grays are not in the snapshot (images drawn over the B/W page) is
  // re-rendered to get them back.
  const bool grays = renderer.storedGrays();
  if (!xteinkClassPanel() && overlayPageStored && !pageBufferStale && (!pageShownWithGrays || grays)) {
    RenderLock lock;  // the render task shares the framebuffer
    settleOverlayRefresh();
    inputfeedback::settle();
    inputfeedback::restorePage(renderer);
    // No baseline resync: the glass shows the chrome, and erasing it needs
    // the differential to keep diffing against the last pushed frame.
    renderer.restoreBwBuffer(/*resyncPanelBaseline=*/false);
    overlayPageStored = false;
    const bool grayFrame = grays && renderer.beginGrayFrame();
    renderer.displayMenu();
    if (grayFrame) renderer.endGrayFrame();
    return;
  }
  discardOverlayPage();
  requestUpdate();  // redraw the clean page
}

void EpubReaderActivity::buildMenuSheet(ReaderToolbarUi::Sheet& sheet, const int bookPercent) {
  using Kind = ReaderToolbarUi::Kind;
  const auto tile = [&sheet](const int id, const StrId label, const MaskArt* icon, const bool on = false) {
    auto& t = sheet.add(Kind::Tile, id);
    t.label = I18N.get(label);
    t.on = on;
    t.icon = icon;
  };
  // Visible rows of the Advanced settings and Page turning sheets, in order; Page turning's
  // are also counted for the "N options" value of its row.
  const auto advancedRows = [](int (&rows)[6]) {
    int n = 0;
    rows[n++] = ID_STATUS_BAR;
    rows[n++] = ID_PAGE_TURNING;
    rows[n++] = ID_EMBEDDED;
#if CROSSPOINT_VECTOR_FONTS
    // Publisher fonts only apply with the book's styles on; the saved value is kept while hidden.
    if (SETTINGS.embeddedStyle != 0) rows[n++] = ID_PUBLISHER;
#endif
    rows[n++] = ID_IMAGE_DISPLAY;
    rows[n++] = ID_DICTIONARY;
    return n;
  };
  const auto pageTurningRows = [](int (&rows)[5]) {
    int n = 0;
    if (BoardConfig::hasTouch()) {  // the touch rows are left off other boards
      rows[n++] = ID_TAP_TARGETS;
      rows[n++] = ID_PAGE_TURN_OPTION + 0;
      rows[n++] = ID_PAGE_TURN_OPTION + 1;
    }
    // Page turn long press stays here: it acts on held page buttons and held taps alike.
    rows[n++] = ID_PAGE_TURN_OPTION + 2;
    rows[n++] = ID_AUTO_TURN;
    return n;
  };
  constexpr int kSpacingRows = 9;
  // Value of a row that opens a sheet and has no value of its own (not main menu tiles).
  const auto optionCount = [](const int n) {
    if (n == 1) return std::string(I18N.get(StrId::STR_ONE_OPTION));
    char text[32];
    snprintf(text, sizeof(text), I18N.get(StrId::STR_N_OPTIONS), n);
    return std::string(text);
  };
  const auto row = [&sheet](const Kind kind, const int id, const StrId label, std::string value = {},
                            const bool on = false) -> ReaderToolbarUi::Item& {
    auto& r = sheet.add(kind, id);
    r.label = I18N.get(label);
    r.value = std::move(value);
    r.on = on;
    return r;
  };
  const auto back = [&sheet](const StrId title) {
    sheet.sub = true;
    sheet.backId = ID_BACK;
    sheet.title = I18N.get(title);
    sheet.add(Kind::Back, ID_BACK);
  };
  // Rows of a sub-sheet, split into pages so the sheet stays within its height cap:
  // when they don't all fit, a pager joins and the rows spread evenly over the
  // fewest pages. fill(item, i) sets row i (kind, id, texts); rows are measured through a scratch item, since
  // a sheet holds only the rows it shows. focus = row whose page opens when page < 0.
  // Radio rows (pickers) all have the row height, so they skip the measuring.
  int fullReserve = -1;  // >= 0: a full-screen panel with this much of the bottom left to the status bar
  // Every sub-sheet is capped at 60% of the screen (80% in landscape); a sheet under the
  // menu's header band (main menu style, e.g. Page turning) also stays below the band.
  const auto budgetOf = [&](const bool withPager) {
    if (fullReserve >= 0) return ReaderToolbarUi::fullScreenRowBudget(renderer, fullReserve, withPager);
    return sheet.overPage ? ReaderToolbarUi::rowBudget(renderer, withPager)
                          : ReaderToolbarUi::bandRowBudget(renderer, withPager);
  };
  const auto pagedRows = [&](const int count, const int page, const int focus, const auto& fill,
                             const bool uniform = false) {
    ReaderToolbarUi::Item scratch;
    const int uniformHeight = ReaderToolbarUi::rowHeight(renderer, ReaderToolbarUi::Item{});
    const auto heightOf = [&](const int i) {
      if (uniform) return uniformHeight;
      scratch = ReaderToolbarUi::Item{};
      fill(scratch, i);
      return ReaderToolbarUi::rowHeight(renderer, scratch);
    };
    int total = 0;
    for (int i = 0; i < count; ++i) total += heightOf(i);
    // Splits the rows into pages no taller than `limit`, in order, and calls onPage(page, start, end)
    // for each; returns the page count. A page holds at least one row and stops at the sheet's
    // item capacity (back item and pager need two).
    const auto paginate = [&](const int limit, const auto& onPage) {
      int pages = 0, pageStart = 0, used = 0;
      for (int i = 0; i <= count; ++i) {
        const int h = i < count ? heightOf(i) : 0;
        const bool full = i - pageStart >= ReaderToolbarUi::kMaxItems - 2;
        if (i == count || (i > pageStart && (used + h > limit || full))) {
          onPage(pages, pageStart, i);
          ++pages;
          pageStart = i;
          used = 0;
        }
        used += h;
      }
      return pages;
    };
    int start = 0, end = count, pages = 1, shown = 0;
    if (total > budgetOf(false)) {
      const auto ignore = [](int, int, int) {};
      const int budget = budgetOf(true);
      const int fewest = paginate(budget, ignore);
      // Even pages: the lowest page height that still needs no more than the fewest pages.
      int lo = 1;
      for (int i = 0; i < count; ++i) lo = std::max(lo, heightOf(i));
      int hi = std::max(lo, budget);
      while (lo < hi) {
        const int mid = (lo + hi) / 2;
        if (paginate(mid, ignore) <= fewest) {
          hi = mid;
        } else {
          lo = mid + 1;
        }
      }
      bool found = false;
      int lastStart = 0;
      pages = paginate(lo, [&](const int p, const int s, const int e) {
        const bool wanted = page >= 0 ? p == page : (focus >= s && focus < e);
        if (wanted && !found) {
          start = s;
          end = e;
          shown = p;
          found = true;
        }
        lastStart = s;
      });
      if (!found) {  // asked past the end: the last page
        start = lastStart;
        end = count;
        shown = pages - 1;
      }
    }
    for (int i = start; i < end; ++i) fill(sheet.add(Kind::Row, 0), i);
    shownPage = shown;
    sheetPages = pages;
    pagedOverlay = overlay.load();
    if (pages > 1) {
      auto& p = sheet.add(Kind::Pager, ID_PAGE_PREV);
      p.id2 = ID_PAGE_NEXT;
      char text[32];
      snprintf(text, sizeof(text), I18N.get(StrId::STR_PAGE_OF), shown + 1, pages);
      p.label = text;
      p.enabled = shown > 0;
      p.enabled2 = shown < pages - 1;
    }
  };
  // Sets a list row on an item (pagedRows fill helpers).
  const auto setRow = [](ReaderToolbarUi::Item& it, const Kind kind, const int id, const StrId label,
                         std::string value = {}, const bool on = false, const char* detail = nullptr) {
    it.kind = kind;
    it.id = id;
    it.label = I18N.get(label);
    it.value = std::move(value);
    it.on = on;
    it.detail = detail;
  };

  // The current choice of a PageTurning option sheet, as its row shows it.
  const auto optionValue = [](const OptionSheet& opt) -> std::string {
    return I18N.get(opt.labels[optionIndexOf(opt)]);
  };

  const Overlay current = overlay;
  // Text settings sheets keep the whole page visible: no header band, no dim.
  const bool fullScreen = current == Overlay::StatusBar || current == Overlay::StatusBarOption;
  sheet.overPage = isTextSheet(current) && !fullScreen;
  if (fullScreen) {
    // The panel stops above the menu's status bar, which is its live preview. No status bar at
    // all: the panel takes the screen.
    fullReserve = menuStatusBarHeight();
    sheet.fullScreen = true;
    sheet.bottomReserve = fullReserve;
  } else if (!sheet.overPage) {
    sheet.addStrip(navstrip::Place::Books, ID_PLACE);
  }

  switch (current) {
    case Overlay::Toolbar:
      sheet.bottomReserve = menuStatusBarHeight();
      tile(ID_NAVIGATION, StrId::STR_NAVIGATION, &icon_k_list);
      tile(ID_TYPOGRAPHY, StrId::STR_FONT, &icon_k_type);
      tile(ID_SPACING, StrId::STR_SPACING_AND_LAYOUT, &icon_k_device);
      tile(ID_ADVANCED, StrId::STR_ADVANCED_SETTINGS, &icon_k_advanced);
      // A switch: on a bookmarked page it removes the bookmark.
      tile(ID_ADD_BOOKMARK, StrId::STR_BOOKMARK_OPTION, &icon_k_bookmarks, currentPageBookmarked);
      tile(ID_MORE, StrId::STR_MORE_ACTIONS, &icon_k_more);
      break;

    case Overlay::Navigation: {
      back(StrId::STR_NAVIGATION);
      // The TOC entry holding the current page, the one the Chapters list highlights; shown by
      // its title (a TOC position counts front matter and nested entries, so it misleads).
      const int toc = epub->getTocItemsCount() > 0 ? currentTocIndex() : -1;
      row(Kind::Row, ID_CHAPTERS, StrId::STR_CHAPTERS, toc >= 0 ? epub->getTocItem(toc).title : std::string());
      row(Kind::Row, ID_GO_TO_PERCENT, StrId::STR_GO_TO_PERCENT, std::to_string(bookPercent) + "%");
      if (!cachedBookmarks.empty())
        row(Kind::Row, ID_BOOKMARKS, StrId::STR_BOOKMARKS, std::to_string(cachedBookmarks.size()));
      if (CLIPPINGS.hasClippings())
        row(Kind::Row, ID_CLIPPINGS, StrId::STR_CLIPPINGS, std::to_string(CLIPPINGS.clippingCount()));
      if (!xrayPath.empty()) row(Kind::Row, ID_XRAY, StrId::STR_XRAY);
      if (syncAvailable()) {
        auto& b = sheet.add(Kind::Button, ID_SYNC);
        b.label = I18N.get(syncStartedFromMenu ? StrId::STR_SYNCING_PROGRESS : StrId::STR_SYNC_PROGRESS);
        b.icon = &icon_k_refresh;
      }
      break;
    }

    case Overlay::GoToPercent: {
      back(StrId::STR_GO_TO_PERCENT);
      sheet.titleValue = std::to_string(bookPercent) + "%";  // where the reader is now
      const bool typed = goToPercentDraft >= 0;
      auto& field = sheet.add(Kind::NumberField, ID_PERCENT_CLEAR);
      if (typed) field.label = std::to_string(goToPercentDraft);
      field.on = typed;
      auto& keypad = sheet.add(Kind::Keypad, ID_PERCENT_KEY_0);
      keypad.id2 = ID_PERCENT_DELETE;
      keypad.id3 = ID_PERCENT_CONFIRM;
      keypad.on = typed;
      keypad.label = I18N.get(StrId::STR_CONFIRM);
      keypad.pressed = goToPercentFlash;
      break;
    }

    case Overlay::Typography: {
      back(StrId::STR_FONT);
      // Rows in order; Font weight only with vector fonts.
      static constexpr int kIds[] = {ID_FONT, ID_SIZE,
#if CROSSPOINT_VECTOR_FONTS
                                     ID_WEIGHT,
#endif
                                     ID_TEXT_AA, ID_FOCUS};
      pagedRows(static_cast<int>(std::size(kIds)), settingsPage, 0, [&](ReaderToolbarUi::Item& it, const int i) {
        switch (kIds[i]) {
          case ID_FONT:
            setRow(it, Kind::Row, ID_FONT, StrId::STR_READER_FONT_FAMILY, fontFamilyLabel());
            break;
          case ID_SIZE:
            // The same label as the size sheet (real points on Kaft).
            setRow(it, Kind::Row, ID_SIZE, StrId::STR_READER_MENU_FONT_SIZE,
                   std::to_string(readerSizeLabel(SETTINGS.fontPointSize)) + (readerSizesInRealPoints() ? "pt" : ""));
            break;
#if CROSSPOINT_VECTOR_FONTS
          case ID_WEIGHT:
            setRow(it, Kind::Row, ID_WEIGHT, StrId::STR_READER_MENU_FONT_WEIGHT,
                   I18N.get(kWeightIds[SETTINGS.readerTextWeight % std::size(kWeightIds)]));
            break;
#endif
          case ID_TEXT_AA:
            setRow(it, Kind::Toggle, ID_TEXT_AA, StrId::STR_TEXT_AA, {}, SETTINGS.textAntiAliasing,
                   I18N.get(StrId::STR_TEXT_AA_DETAIL));
            break;
          default:
            setRow(it, Kind::Toggle, ID_FOCUS, StrId::STR_FOCUS_READING, {}, SETTINGS.focusReadingEnabled,
                   I18N.get(StrId::STR_FOCUS_READING_DETAIL));
            break;
        }
      });
      break;
    }

    case Overlay::Spacing:
      back(StrId::STR_SPACING_AND_LAYOUT);
      pagedRows(kSpacingRows, spacingPage, 0, [&](ReaderToolbarUi::Item& it, const int i) {
        switch (i) {
          case 0:
            setRow(it, Kind::Row, ID_ORIENTATION, StrId::STR_ORIENTATION,
                   I18N.get(kOrientIds[SETTINGS.orientation % CrossPointSettings::ORIENTATION_COUNT]));
            break;
          case 1:
            setRow(it, Kind::Row, ID_LINE_SPACING, StrId::STR_LINE_SPACING,
                   I18N.get(LINE_SPACING_IDS[SETTINGS.lineSpacing % CrossPointSettings::LINE_COMPRESSION_COUNT]));
            break;
          case 2:
            setRow(it, Kind::Row, ID_WORD_SPACING, StrId::STR_WORD_SPACING, std::to_string(SETTINGS.wordSpacing) + "%");
            break;
          case 3:
            setRow(it, Kind::Row, ID_CHAR_SPACING, StrId::STR_CHARACTER_SPACING,
                   I18N.get(kCharIds[SETTINGS.characterSpacing % std::size(kCharIds)]));
            break;
          case 4:
            setRow(it, Kind::Toggle, ID_PARA_SPACING, StrId::STR_EXTRA_SPACING, {}, SETTINGS.extraParagraphSpacing);
            break;
          case 5:
            setRow(it, Kind::Row, ID_INDENT, StrId::STR_PARAGRAPH_INDENTATION,
                   SETTINGS.paragraphIndentSpaces == 0 ? std::string(I18N.get(StrId::STR_STATE_OFF))
                                                       : std::to_string(SETTINGS.paragraphIndentSpaces));
            break;
          case 6:
            setRow(it, Kind::Row, ID_ALIGN, StrId::STR_ALIGNMENT,
                   I18N.get(kAlignIds[SETTINGS.paragraphAlignment % CrossPointSettings::PARAGRAPH_ALIGNMENT_COUNT]));
            break;
          case 7:
            setRow(it, Kind::Row, ID_MARGIN, StrId::STR_SCREEN_MARGIN, std::to_string(SETTINGS.screenMargin));
            break;
          default:
            setRow(it, Kind::Toggle, ID_HYPHENATION, StrId::STR_HYPHENATION, {}, SETTINGS.hyphenationEnabled);
            break;
        }
      });
      break;

    case Overlay::Advanced: {
      back(StrId::STR_ADVANCED_SETTINGS);
      int rows[6];
      const int n = advancedRows(rows);
      pagedRows(n, settingsPage, 0, [&](ReaderToolbarUi::Item& it, const int i) {
        switch (rows[i]) {
          case ID_EMBEDDED:
            setRow(it, Kind::Toggle, ID_EMBEDDED, StrId::STR_EMBEDDED_STYLE, {}, SETTINGS.embeddedStyle,
                   I18N.get(StrId::STR_EMBEDDED_STYLE_DETAIL));
            break;
#if CROSSPOINT_VECTOR_FONTS
          case ID_PUBLISHER:
            setRow(it, Kind::Row, ID_PUBLISHER, StrId::STR_PUBLISHER_FONTS,
                   I18N.get(kPublisherIds[SETTINGS.publisherFonts % std::size(kPublisherIds)]), false,
                   I18N.get(StrId::STR_PUBLISHER_FONTS_DETAIL));
            it.child = true;  // a property of Embedded style
            break;
#endif
          case ID_IMAGE_DISPLAY:
            setRow(it, Kind::Row, ID_IMAGE_DISPLAY, StrId::STR_IMAGE_DISPLAY,
                   I18N.get(kImageIds[SETTINGS.imageRendering % CrossPointSettings::IMAGE_RENDERING_COUNT]));
            break;
          case ID_STATUS_BAR:
            setRow(it, Kind::Row, ID_STATUS_BAR, StrId::STR_STATUS_BAR, I18N.get(StrId::STR_CUSTOMIZE));
            break;
          case ID_PAGE_TURNING: {
            int turning[5];
            setRow(it, Kind::Row, ID_PAGE_TURNING, StrId::STR_PAGE_TURNING, optionCount(pageTurningRows(turning)));
          } break;
          default:
            setRow(it, Kind::Row, ID_DICTIONARY, StrId::STR_DICTIONARY,
                   SETTINGS.dictionaryName[0] == '\0' ? std::string(I18N.get(StrId::STR_NONE_OPT))
                                                      : std::string(SETTINGS.dictionaryName));
            break;
        }
      });
      break;
    }

    case Overlay::More: {
      back(StrId::STR_MORE_ACTIONS);
      tile(ID_SCREENSHOT, StrId::STR_SCREENSHOT_BUTTON, &icon_k_screenshot);
      tile(ID_PAGE_QR, StrId::STR_PAGE_AS_QR, &icon_k_qr);
      tile(ID_DELETE_CACHE, StrId::STR_DELETE_CACHE, &icon_k_clearCache);
      break;
    }

    case Overlay::PageTurning: {
      back(StrId::STR_PAGE_TURNING);
      int rows[5];
      const int n = pageTurningRows(rows);
      pagedRows(n, pageTurningPage, 0, [&](ReaderToolbarUi::Item& it, const int i) {
        if (rows[i] == ID_AUTO_TURN) {
          const int autoRate = (autoTurnOption == 0 || autoTurnOption >= static_cast<int>(std::size(PAGE_TURN_RATES)))
                                   ? 0
                                   : PAGE_TURN_RATES[autoTurnOption];
          setRow(it, Kind::Row, ID_AUTO_TURN, StrId::STR_AUTO_PAGE_TURN,
                 autoRate == 0 ? std::string(I18N.get(StrId::STR_STATE_OFF)) : std::to_string(autoRate));
          return;
        }
        if (rows[i] == ID_TAP_TARGETS) {
          setRow(it, Kind::Row, ID_TAP_TARGETS, StrId::STR_TAP_TARGETS,
                 I18N.get(kTapTargetIds[SETTINGS.tapTargets % std::size(kTapTargetIds)]));
          return;
        }
        const OptionSheet& opt = kPageTurnOptions[rows[i] - ID_PAGE_TURN_OPTION];
        setRow(it, Kind::Row, rows[i], opt.title, optionValue(opt));
      });
      break;
    }

    case Overlay::StatusBar: {
      back(StrId::STR_STATUS_BAR);
      // Rows in order; the clock needs an RTC. Hidden rows keep their saved values.
      int rows[5];
      int n = 0;
      rows[n++] = ID_STATUS_BAR_OPTION + 0;
      rows[n++] = ID_STATUS_BOOK_PERCENT;
      rows[n++] = ID_STATUS_BAR_OPTION + 1;
      rows[n++] = ID_STATUS_BAR_OPTION + 2;
      if (halClock.isAvailable()) rows[n++] = ID_STATUS_BAR_OPTION + 3;
      pagedRows(n, statusBarPage, 0, [&](ReaderToolbarUi::Item& it, const int i) {
        const int rowId = rows[i];
        if (rowId == ID_STATUS_BOOK_PERCENT) {
          setRow(it, Kind::Toggle, rowId, StrId::STR_BOOK_PROGRESS_PERCENTAGE, {},
                 SETTINGS.statusBarBookProgressPercentage != 0);
        } else if (rowId == ID_STATUS_BAR_OPTION + 1) {
          // "Book, chapter markers, thin": the bar, its marks (book bar only) and thickness.
          std::string summary;
          if (SETTINGS.statusBarProgressBar == CrossPointSettings::HIDE_PROGRESS) {
            summary = I18N.get(StrId::STR_HIDE);
          } else {
            summary = optionValue(kStatusBarOptions[1]);
            if (SETTINGS.statusBarProgressBar == CrossPointSettings::BOOK_PROGRESS && SETTINGS.statusBarChapterMarks) {
              std::string marks = I18N.get(StrId::STR_CHAPTER_MARKS);
              for (char& c : marks) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
              summary += ", " + marks;
            }
            std::string thickness =
                I18N.get(kThicknessIds[SETTINGS.statusBarProgressBarThickness % std::size(kThicknessIds)]);
            for (char& c : thickness) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
            summary += ", " + thickness;
          }
          setRow(it, Kind::Row, rowId, StrId::STR_PROGRESS_BAR, std::move(summary));
        } else {
          const OptionSheet& opt = kStatusBarOptions[rowId - ID_STATUS_BAR_OPTION];
          setRow(it, Kind::Row, rowId, opt.title, optionValue(opt));
        }
      });
      break;
    }

    case Overlay::StatusBarOption: {
      const OptionSheet& opt = kStatusBarOptions[statusBarOption];
      back(opt.title);
      const int cur = optionIndexOf(opt);
      if (statusBarOption == 1) {
        // Progress bar: Hide / Chapter / Book, a Chapter markers child under Book when it is
        // chosen, and the thickness segments while the bar shows. Entries are paged by height
        // like other sheets (landscape needs it); the segment block counts as one entry.
        enum Entry : uint8_t { RADIO0, RADIO1, RADIO2, MARKS, THICKNESS };
        Entry entries[5];
        int count = 0;
        int focus = 0;
        for (int i = 0; i < opt.count; ++i) {
          entries[count++] = static_cast<Entry>(RADIO0 + i);
          if (i == cur) focus = count - 1;
          if (optionValueOf(opt, i) == CrossPointSettings::BOOK_PROGRESS && i == cur) entries[count++] = MARKS;
        }
        if (SETTINGS.statusBarProgressBar != CrossPointSettings::HIDE_PROGRESS) entries[count++] = THICKNESS;
        const int rowH = ReaderToolbarUi::rowHeight(renderer, ReaderToolbarUi::Item{});
        const auto heightOf = [&](const Entry e) {
          return e == THICKNESS ? ReaderToolbarUi::segmentBlockHeight(renderer, true) : rowH;
        };
        int total = 0;
        for (int k = 0; k < count; ++k) total += heightOf(entries[k]);
        int start = 0, end = count, pages = 1, shown = 0;
        if (total > budgetOf(false)) {
          const int budget = budgetOf(true);
          const int want = pickerPage;  // -1: the page holding the current choice
          pages = 0;
          int pageStart = 0, used = 0, lastStart = 0;
          bool found = false;
          for (int k = 0; k <= count; ++k) {
            const int h = k < count ? heightOf(entries[k]) : 0;
            if (k == count || (k > pageStart && used + h > budget)) {
              const bool wanted = want >= 0 ? pages == want : (focus >= pageStart && focus < k);
              if (wanted && !found) {
                start = pageStart;
                end = k;
                shown = pages;
                found = true;
              }
              lastStart = pageStart;
              ++pages;
              pageStart = k;
              used = 0;
            }
            used += h;
          }
          if (!found) {
            start = lastStart;
            end = count;
            shown = pages - 1;
          }
        }
        for (int k = start; k < end; ++k) {
          const Entry e = entries[k];
          if (e == MARKS) {
            auto& marks = sheet.add(Kind::Toggle, ID_STATUS_CHAPTER_MARKS);
            marks.label = I18N.get(StrId::STR_CHAPTER_MARKS);
            marks.on = SETTINGS.statusBarChapterMarks != 0;
            marks.child = true;
          } else if (e == THICKNESS) {
            for (int i = 0; i < static_cast<int>(std::size(kThicknessIds)); ++i) {
              auto& seg = sheet.add(Kind::Segment, ID_STATUS_THICKNESS + i);
              seg.label = I18N.get(kThicknessIds[i]);
              seg.on = i == SETTINGS.statusBarProgressBarThickness;
            }
          } else {
            const int i = e - RADIO0;
            auto& radio = sheet.add(Kind::Radio, ID_VALUE_OPTION + i);
            radio.label = I18N.get(opt.labels[i]);
            radio.on = i == cur;
          }
        }
        shownPage = shown;
        sheetPages = pages;
        pagedOverlay = current;
        if (pages > 1) {
          auto& p = sheet.add(Kind::Pager, ID_PAGE_PREV);
          p.id2 = ID_PAGE_NEXT;
          char text[32];
          snprintf(text, sizeof(text), I18N.get(StrId::STR_PAGE_OF), shown + 1, pages);
          p.label = text;
          p.enabled = shown > 0;
          p.enabled2 = shown < pages - 1;
        }
        break;
      }
      pagedRows(
          opt.count, pickerPage, cur,
          [&](ReaderToolbarUi::Item& it, const int i) {
            setRow(it, Kind::Radio, ID_VALUE_OPTION + i, opt.labels[i], {}, i == cur,
                   // Book page numbers are an estimate.
                   statusBarOption == 0 && i == 2 ? I18N.get(StrId::STR_PAGE_NUMBERS_ESTIMATED) : nullptr);
          },
          statusBarOption != 0);
      break;
    }

    case Overlay::PageTurnOption: {
      const OptionSheet& opt = kPageTurnOptions[pageTurnOption];
      back(opt.title);
      const int count = opt.count;
      const int cur = optionIndexOf(opt);
      if (opt.segmented) {
        for (int i = 0; i < count; ++i) {
          auto& seg = sheet.add(Kind::Segment, ID_VALUE_OPTION + i);
          seg.label = I18N.get(opt.labels[i]);
          seg.on = i == cur;
        }
        break;
      }
      pagedRows(
          count, pickerPage, cur,
          [&](ReaderToolbarUi::Item& it, const int i) {
            setRow(it, Kind::Radio, ID_VALUE_OPTION + i, opt.labels[i], {}, i == cur);
          },
          true);
      break;
    }

    case Overlay::ImageDisplay: {
      back(StrId::STR_IMAGE_DISPLAY);
      const int cur = SETTINGS.imageRendering % CrossPointSettings::IMAGE_RENDERING_COUNT;
      pagedRows(
          static_cast<int>(std::size(kImageIds)), pickerPage, cur,
          [&](ReaderToolbarUi::Item& it, const int i) {
            setRow(it, Kind::Radio, ID_VALUE_OPTION + i, kImageIds[i], {}, i == cur);
          },
          true);
      break;
    }

    case Overlay::Dictionary: {
      back(StrId::STR_DICTIONARY);
      // Row 0 is None, row n the dictionary n - 1 of the scan, then the vocabulary toggle.
      const int count = static_cast<int>(dictionaries.size());
      int cur = 0;
      for (int i = 0; i < count; ++i) {
        // The same folder name can sit in both dictionary roots: the first one is the one used.
        if (dictionaries[i].name == SETTINGS.dictionaryName) {
          cur = i + 1;
          break;
        }
      }
      pagedRows(count + 2, pickerPage, cur, [&](ReaderToolbarUi::Item& it, const int i) {
        if (i == count + 1) {
          setRow(it, Kind::Toggle, ID_VOCAB_HISTORY, StrId::STR_SAVE_VOCABULARY_LOOKUPS, {},
                 SETTINGS.vocabularyHistoryEnabled);
          return;
        }
        it.kind = Kind::Radio;
        it.id = ID_VALUE_OPTION + i;
        it.on = i == cur;
        it.label = i == 0 ? std::string(I18N.get(StrId::STR_NONE_OPT)) : dictionaries[i - 1].name;
      });
      break;
    }

    case Overlay::AutoTurn:
      back(StrId::STR_AUTO_PAGE_TURN);
      for (int i = 0; i < static_cast<int>(std::size(PAGE_TURN_RATES)); ++i) {
        auto& seg = sheet.add(Kind::Segment, ID_AUTO_OPTION + i);
        seg.label = i == 0 ? std::string(I18N.get(StrId::STR_STATE_OFF)) : std::to_string(PAGE_TURN_RATES[i]);
        seg.on = autoTurnOption == i;
      }
      sheet.add(Kind::Caption, 0).label = I18N.get(StrId::STR_PAGES_PER_MINUTE);
      break;

    case Overlay::Font: {
      back(StrId::STR_READER_FONT_FAMILY);
      const int currentFont = currentFontIndex();
      const auto& families = sdFontSystem.registry().getFamilies();
      pagedRows(
          fontCount(), pickerPage, currentFont,
          [&](ReaderToolbarUi::Item& r, const int i) {
            r.kind = Kind::Radio;
            r.id = ID_FONT_OPTION + i;
            r.on = i == currentFont;
            if (i == 0) {
              r.label = I18N.get(CrossPointSettings::BUILTIN_FONT_NAME);
              r.value = I18N.get(StrId::STR_VARIABLE_FONT);
            } else {
              const auto& family = families[i - 1];
              r.label = family.name;
              if (family.variable) r.value = I18N.get(StrId::STR_VARIABLE_FONT);
            }
          },
          true);
      break;
    }

    case Overlay::FontSize: {
      back(StrId::STR_READER_MENU_FONT_SIZE);
      // Kaft labels real points; the stored size keeps its 150 DPI unit.
      const auto sizes = readerSizeSteps(readerFontPointSizes(&sdFontSystem.registry(), SETTINGS.sdFontFamilyName));
      if (sizes.empty()) break;
      const int last = static_cast<int>(sizes.size()) - 1;
      const int idx = readerSizeStepIndex(sizes, SETTINGS.fontPointSize);
      sheet.titleValue = std::to_string(readerSizeLabel(SETTINGS.fontPointSize)) + "pt";
      auto& slider = sheet.add(Kind::Slider, ID_SIZE_MINUS);
      slider.id2 = ID_SIZE_PLUS;
      slider.id3 = ID_SIZE_TRACK;
      slider.label = std::to_string(readerSizeLabel(sizes.front())) + "pt";
      slider.value = std::to_string(readerSizeLabel(sizes.back())) + "pt";
      slider.level = last > 0 ? idx * 1000 / last : 0;
      break;
    }

#if CROSSPOINT_VECTOR_FONTS
    case Overlay::FontWeight: {
      back(StrId::STR_READER_MENU_FONT_WEIGHT);
      const int cur = SETTINGS.readerTextWeight % static_cast<int>(std::size(kWeightIds));
      for (int i = 0; i < static_cast<int>(std::size(kWeightIds)); ++i) {
        auto& seg = sheet.add(Kind::Segment, ID_VALUE_OPTION + i);
        seg.label = i == 0 ? "0" : I18N.get(kWeightIds[i]);
        seg.on = i == cur;
      }
      break;
    }
    case Overlay::Publisher: {
      back(StrId::STR_PUBLISHER_FONTS);
      const int cur = SETTINGS.publisherFonts % static_cast<int>(std::size(kPublisherIds));
      pagedRows(
          static_cast<int>(std::size(kPublisherIds)), pickerPage, cur,
          [&](ReaderToolbarUi::Item& it, const int i) {
            setRow(it, Kind::Radio, ID_VALUE_OPTION + i, kPublisherIds[i], {}, i == cur);
          },
          true);
      break;
    }
#else
    case Overlay::FontWeight:
    case Overlay::Publisher:
      break;
#endif

    case Overlay::Orientation: {
      back(StrId::STR_ORIENTATION);
      const MaskArt* icons[] = {&icon_cc_portrait, &icon_cc_landscape, &icon_cc_portraitInverted,
                                &icon_cc_landscapeInverted};
      const int cur = SETTINGS.orientation % CrossPointSettings::ORIENTATION_COUNT;
      for (int i = 0; i < static_cast<int>(std::size(icons)); ++i) {
        auto& seg = sheet.add(Kind::Segment, ID_VALUE_OPTION + i);
        seg.icon = icons[i];
        seg.on = i == cur;
      }
      sheet.add(Kind::Caption, 0).label = I18N.get(kOrientIds[cur]);
      break;
    }

    case Overlay::LineHeight: {
      back(StrId::STR_LINE_SPACING);
      const int cur = SETTINGS.lineSpacing % CrossPointSettings::LINE_COMPRESSION_COUNT;
      sheet.titleValue = I18N.get(LINE_SPACING_IDS[cur]);
      for (int i = 0; i < CrossPointSettings::LINE_COMPRESSION_COUNT; ++i) {
        auto& seg = sheet.add(Kind::Segment, ID_VALUE_OPTION + i);
        seg.label = kLineHeightLabels[i];
        seg.on = i == cur;
      }
      break;
    }

    case Overlay::WordSpacing: {
      back(StrId::STR_WORD_SPACING);
      constexpr int kMin = CrossPointSettings::WORD_SPACING_MIN;
      constexpr int kMax = CrossPointSettings::WORD_SPACING_MAX;
      constexpr int kStep = CrossPointSettings::WORD_SPACING_STEP;
      sheet.titleValue = std::to_string(SETTINGS.wordSpacing) + "%";
      const int cur = (std::clamp(static_cast<int>(SETTINGS.wordSpacing), kMin, kMax) - kMin) / kStep;
      int option = 0;
      for (int v = kMin; v <= kMax; v += kStep, ++option) {
        auto& seg = sheet.add(Kind::Segment, ID_VALUE_OPTION + option);
        seg.label = std::to_string(v);
        seg.on = option == cur;
      }
      break;
    }

    case Overlay::LetterSpacing: {
      back(StrId::STR_CHARACTER_SPACING);
      const int cur = static_cast<int>(SETTINGS.characterSpacing % std::size(kCharIds));
      sheet.titleValue = I18N.get(kCharIds[cur]);
      for (int i = 0; i < static_cast<int>(std::size(kLetterLabels)); ++i) {
        auto& seg = sheet.add(Kind::Segment, ID_VALUE_OPTION + i);
        seg.label = kLetterLabels[i];
        seg.on = i == cur;
      }
      break;
    }

    case Overlay::Indent: {
      back(StrId::STR_PARAGRAPH_INDENTATION);
      const int cur = std::clamp(static_cast<int>(SETTINGS.paragraphIndentSpaces), 0, kIndentMax);
      for (int i = 0; i <= kIndentMax; ++i) {
        auto& seg = sheet.add(Kind::Segment, ID_VALUE_OPTION + i);
        seg.label = std::to_string(i);
        seg.on = i == cur;
      }
      break;
    }

    case Overlay::Alignment: {
      back(StrId::STR_TEXT_ALIGNMENT);
      const int cur = SETTINGS.paragraphAlignment % CrossPointSettings::PARAGRAPH_ALIGNMENT_COUNT;
      pagedRows(
          static_cast<int>(std::size(kAlignIds)), pickerPage, cur,
          [&](ReaderToolbarUi::Item& it, const int i) {
            setRow(it, Kind::Radio, ID_VALUE_OPTION + i, kAlignIds[i], {}, i == cur);
          },
          true);
      break;
    }

    case Overlay::Margin: {
      back(StrId::STR_SCREEN_MARGIN);
      sheet.titleValue = std::to_string(SETTINGS.screenMargin);
      auto& slider = sheet.add(Kind::Slider, ID_MARGIN_MINUS);
      slider.id2 = ID_MARGIN_PLUS;
      slider.id3 = ID_MARGIN_TRACK;
      slider.label = std::to_string(kMarginMin);
      slider.value = std::to_string(kMarginMax);
      const int v = std::clamp(static_cast<int>(SETTINGS.screenMargin), kMarginMin, kMarginMax);
      slider.level = (v - kMarginMin) * 1000 / (kMarginMax - kMarginMin);
      break;
    }

    case Overlay::None:
      break;
  }
}

int& EpubReaderActivity::pageOf(const Overlay o) {
  switch (o) {
    case Overlay::Spacing:
      return spacingPage;
    case Overlay::Typography:
    case Overlay::Advanced:
      return settingsPage;
    case Overlay::PageTurning:
      return pageTurningPage;
    case Overlay::StatusBar:
      return statusBarPage;
    case Overlay::Font:
    case Overlay::Alignment:
    case Overlay::Publisher:
    default:  // sheets without pages never read it
      return pickerPage;
  }
}

// Fonts the picker lists: the built-in font, then every SD family.
int EpubReaderActivity::fontCount() const { return 1 + static_cast<int>(sdFontSystem.registry().getFamilies().size()); }

// Picker index of the font in use: 0 = built-in, n = SD family n - 1.
int EpubReaderActivity::currentFontIndex() const {
  if (SETTINGS.sdFontFamilyName[0] == '\0') return 0;
  const auto& families = sdFontSystem.registry().getFamilies();
  for (int i = 0; i < static_cast<int>(families.size()); ++i) {
    if (families[i].name == SETTINGS.sdFontFamilyName) return i + 1;
  }
  return 0;
}

// Switch the reader font; the book re-lays out under the sheet.
void EpubReaderActivity::selectFont(const int index) {
  if (index < 0 || index >= fontCount()) return;
  // A saved SD family missing from the card also reads as index 0: picking the
  // built-in font then still clears the stale name.
  if (index == currentFontIndex() && (index != 0 || SETTINGS.sdFontFamilyName[0] == '\0')) return;
  {
    RenderLock lock;  // the render task reads the font settings
    if (index == 0) {
      SETTINGS.fontFamily = static_cast<uint8_t>(CrossPointSettings::NOTOSANS);
      SETTINGS.sdFontFamilyName[0] = '\0';
    } else {
      const auto& family = sdFontSystem.registry().getFamilies()[index - 1];
      strncpy(SETTINGS.sdFontFamilyName, family.name.c_str(), sizeof(SETTINGS.sdFontFamilyName) - 1);
      SETTINGS.sdFontFamilyName[sizeof(SETTINGS.sdFontFamilyName) - 1] = '\0';
    }
  }
  haptic_feedback::touchAction();
  applyTextSettingLive();  // saves, loads the font and re-paginates
}

void EpubReaderActivity::renderOverlay() {
  if (!epub || !section || !toolbarUi) return;
#if CROSSPOINT_GRAY_UI
  // The page under the sheet stays as the framebuffer has it; only what is
  // drawn from here on has its levels recorded.
  if (!overlayGrayFrame) {
    overlayGrayFrame = renderer.beginGrayFrame();
  }
#endif
  ReaderToolbarUi::Sheet& sheet = toolbarUi->sheet();
  sheet.clear();
  sheet.headerTitle = epub->getTitle();
  buildMenuSheet(sheet, bookPercentFor(chapterPosition()));
  // A sheet that got shorter (Spacing page flip) must not leave the cursor past its last item.
  if (sheet.cursor >= sheet.count) sheet.cursor = sheet.count - 1;
  toolbarUi->render();
  if (sheet.bottomReserve > 0) drawStatusBar(nullptr);
}

// Paints the sheet over the clean page: the page is restored first, so the dim
// and the sheet are never drawn twice over each other.
void EpubReaderActivity::repaintOverlay() {
  {
    RenderLock lock;  // the render task shares the framebuffer
    settleOverlayRefresh();
    if (overlayPageStored) {
      renderer.restoreBwBuffer(/*resyncPanelBaseline=*/false);
      overlayPageStored = renderer.storeBwBuffer();
      if (!overlayPageStored) {
        // No clean snapshot left: the next restore would be skipped, so a
        // sheet painted now would stay under the next one. Re-render instead.
        requestUpdate();
        return;
      }
    }
    inputfeedback::settle();
    inputfeedback::restorePage(renderer);  // the tapped control
    renderOverlay();
    pushOverlayRefresh();
  }
}

// Back: a sub-sheet returns to the main sheet (the auto page turn picker to More);
// the main sheet closes the menu.
void EpubReaderActivity::menuBack() {
  const Overlay parent = parentOf(overlay);
  if (parent == Overlay::None) {
    closeOverlayToPage();
    return;
  }
  openOverlay(parent);
}

// A leaf action leaves the menu: it opens its own screen or runs once.
void EpubReaderActivity::runMenuLeaf(EpubReaderMenuActivity::MenuAction action) {
  using MA = EpubReaderMenuActivity::MenuAction;
  overlay = Overlay::None;  // before the list goes, so no frame paints the sheet without it
  {
    RenderLock lock;  // several actions launch screens that paint the framebuffer
    settleOverlayRefresh();
    releaseDictionaries();
  }
  if (action == MA::GO_TO_PERCENT && overlayPageStored) {
    // The percent dialog is a popup over the current frame: wipe the sheet back
    // to the clean page first so the dialog draws over the page, not the sheet.
    RenderLock lock;
    settleOverlayRefresh();
    renderer.restoreBwBuffer(/*resyncPanelBaseline=*/false);
    overlayPageStored = false;
  } else {
    discardOverlayPage();
  }
  if (action == MA::TOGGLE_BOOKMARK) {
    // No child activity here to trigger the re-render the list menu relies on:
    // show the same confirmation popup the long-press path does.
    addBookmark();
    showBookmarkMessage = true;
    bookmarkMessageTime = millis();
    requestUpdate();
    return;
  }
  onReaderMenuConfirm(action);
  // Child screens re-render the reader on Pop; GO_HOME/DELETE_CACHE leave the
  // reader entirely. In-place actions would otherwise leave the closed sheet on screen.
  if (action != MA::GO_HOME && action != MA::DELETE_CACHE) requestUpdate();
}

void EpubReaderActivity::leaveFor(const navstrip::Place place) {
  overlay = Overlay::None;
  discardOverlayPage();
  {
    RenderLock lock;  // the next screen paints the framebuffer
    settleOverlayRefresh();
    releaseDictionaries();
  }
  Activity::leaveFor(place);
}

// Over the menu; closing it returns to the sheet it was opened from.
void EpubReaderActivity::openQuickSettingsScreen(const QuickSettings::Result which) {
  const Overlay from = overlay.load();
  overlay = Overlay::None;
  discardOverlayPage();
  {
    RenderLock lock;  // that screen paints the framebuffer
    settleOverlayRefresh();
  }
  QuickSettings::openScreen(*this, which, renderer, mappedInput, [this, from] { openReaderMenu(from); });
  noteStep({screenstate::Step::Kind::Quick, static_cast<int32_t>(which), std::to_string(static_cast<int>(from))});
}

bool EpubReaderActivity::handleLightPanelGesture() {
  if (!GUI.hasLibraryHeader() || isAtEndOfBook()) return false;
  return overlay != Overlay::None || handleHomeGesture();
}

bool EpubReaderActivity::handleHomeGesture() {
  if (!GUI.hasLibraryHeader()) return false;
  if (overlay != Overlay::None) {
    closeOverlayToPage();
  } else if (isAtEndOfBook()) {
    activityManager.goToLibrary();
  } else {
    automaticPageTurnActive = false;
    openOverlay(Overlay::Toolbar);
  }
  return true;
}

// One routed id: a leaf action, a sub-sheet, a toggle (applied live) or a picker.
void EpubReaderActivity::activateMenuId(const int id) {
  using MA = EpubReaderMenuActivity::MenuAction;
  if (id >= ID_PLACE && id < ID_PLACE + navstrip::COUNT) {
    leaveFor(static_cast<navstrip::Place>(id - ID_PLACE));
    return;
  }
  switch (id) {
    case ID_BACK:
      menuBack();
      return;
    case ID_NAVIGATION:
      openOverlay(Overlay::Navigation);
      return;
    case ID_TYPOGRAPHY:
      openOverlay(Overlay::Typography);
      return;
    case ID_SPACING:
      openOverlay(Overlay::Spacing);
      return;
    case ID_ADVANCED:
      openOverlay(Overlay::Advanced);
      return;
    case ID_MORE:
      openOverlay(Overlay::More);
      return;
    case ID_ADD_BOOKMARK:
      runMenuLeaf(MA::TOGGLE_BOOKMARK);
      return;
    case ID_CHAPTERS:
      runMenuLeaf(MA::SELECT_CHAPTER);
      return;
    case ID_GO_TO_PERCENT:
      if (!mappedInput.hasTouch() || renderer.getScreenWidth() > renderer.getScreenHeight()) {
        // The keypad needs touch and is too tall for landscape: use the slider screen.
        runMenuLeaf(EpubReaderMenuActivity::MenuAction::GO_TO_PERCENT);
        return;
      }
      goToPercentDraft = -1;  // opens empty; the header shows where the reader is now
      goToPercentFlash = -1;
      openOverlay(Overlay::GoToPercent);
      return;
    case ID_PERCENT_KEY_0:
    case ID_PERCENT_KEY_1:
    case ID_PERCENT_KEY_2:
    case ID_PERCENT_KEY_3:
    case ID_PERCENT_KEY_4:
    case ID_PERCENT_KEY_5:
    case ID_PERCENT_KEY_6:
    case ID_PERCENT_KEY_7:
    case ID_PERCENT_KEY_8:
    case ID_PERCENT_KEY_9:
      if (typeGoToPercentDigit(id - ID_PERCENT_KEY_0)) {
        flashGoToPercentKey(id == ID_PERCENT_KEY_0 ? 10 : id - ID_PERCENT_KEY_1);
      }
      return;
    case ID_PERCENT_DELETE:
      if (goToPercentDraft >= 0) {
        goToPercentDraft = goToPercentDraft < 10 ? -1 : goToPercentDraft / 10;
        flashGoToPercentKey(9);
      }
      return;
    case ID_PERCENT_CLEAR:
      if (goToPercentDraft >= 0) {
        goToPercentDraft = -1;
        repaintOverlay();
      }
      return;
    case ID_SIZE_TRACK:
    case ID_MARGIN_TRACK:
      return;  // drags come through handleOverlayInput with their position
    case ID_SIZE_MINUS:
      stepFontSize(-1);
      return;
    case ID_SIZE_PLUS:
      stepFontSize(1);
      return;
    case ID_MARGIN_MINUS:
      setScreenMarginIndex(screenMarginIndexOf(SETTINGS.screenMargin) - 1);
      return;
    case ID_MARGIN_PLUS:
      setScreenMarginIndex(screenMarginIndexOf(SETTINGS.screenMargin) + 1);
      return;
    case ID_PERCENT_CONFIRM:
      if (goToPercentDraft < 0) return;  // nothing typed yet
      // Close the menu first: jumpToPercent() re-renders the book.
      closeOverlayToPage();
      jumpToPercent(goToPercentDraft);
      return;
    case ID_BOOKMARKS:
      runMenuLeaf(MA::BOOKMARKS);
      return;
    case ID_CLIPPINGS:
      runMenuLeaf(MA::VIEW_CLIPPINGS);
      return;
    case ID_XRAY:
      runMenuLeaf(MA::XRAY);
      return;
    case ID_SYNC:
      // The button says "Syncing progress…" while the sync runs over the open menu.
      syncStartedFromMenu = true;
      repaintOverlay();
      runMenuLeaf(MA::SYNC);
      return;
    case ID_SCREENSHOT:
      runMenuLeaf(MA::SCREENSHOT);
      return;
    case ID_PAGE_QR:
      runMenuLeaf(MA::DISPLAY_QR);
      return;
    case ID_DELETE_CACHE:
      runMenuLeaf(MA::DELETE_CACHE);
      return;
    case ID_TAP_TARGETS:
      runMenuLeaf(MA::TAP_TARGETS);
      return;
    case ID_FONT:
      openOverlay(Overlay::Font);
      return;
    case ID_SIZE:
      openOverlay(Overlay::FontSize);
      return;
    case ID_ORIENTATION:
      openOverlay(Overlay::Orientation);
      return;
    case ID_LINE_SPACING:
      openOverlay(Overlay::LineHeight);
      return;
    case ID_WORD_SPACING:
      openOverlay(Overlay::WordSpacing);
      return;
    case ID_CHAR_SPACING:
      openOverlay(Overlay::LetterSpacing);
      return;
    case ID_INDENT:
      openOverlay(Overlay::Indent);
      return;
    case ID_ALIGN:
      openOverlay(Overlay::Alignment);
      return;
    case ID_MARGIN:
      openOverlay(Overlay::Margin);
      return;
#if CROSSPOINT_VECTOR_FONTS
    case ID_WEIGHT:
      openOverlay(Overlay::FontWeight);
      return;
    case ID_PUBLISHER:
      openOverlay(Overlay::Publisher);
      return;
#endif
    case ID_FOCUS:
      SETTINGS.focusReadingEnabled = SETTINGS.focusReadingEnabled ? 0 : 1;
      applyTextSettingLive();
      return;
    case ID_PARA_SPACING:
      SETTINGS.extraParagraphSpacing = SETTINGS.extraParagraphSpacing ? 0 : 1;
      applyTextSettingLive();
      return;
    case ID_HYPHENATION:
      SETTINGS.hyphenationEnabled = SETTINGS.hyphenationEnabled ? 0 : 1;
      applyTextSettingLive();
      return;
    case ID_EMBEDDED:
      SETTINGS.embeddedStyle = SETTINGS.embeddedStyle ? 0 : 1;
      applyTextSettingLive();
      return;
    case ID_TEXT_AA:
      SETTINGS.textAntiAliasing = SETTINGS.textAntiAliasing ? 0 : 1;
      applyTextSettingLive();
      return;
    case ID_PAGE_PREV:
    case ID_PAGE_NEXT: {
      // From the page the last build showed (a picker may have opened on its choice's page);
      // ignored until this sheet has been built once.
      if (pagedOverlay != overlay) return;
      const int shown = shownPage;
      const int next = std::clamp(shown + (id == ID_PAGE_NEXT ? 1 : -1), 0, std::max(0, sheetPages - 1));
      if (next == shown) return;
      pageOf(overlay) = next;
      // A new page shows other rows: the button cursor starts over.
      if (toolbarUi) toolbarUi->sheet().cursor = -1;
      repaintOverlay();
      return;
    }
    case ID_AUTO_TURN:
      openOverlay(Overlay::AutoTurn);
      return;
    case ID_PAGE_TURNING:
      openOverlay(Overlay::PageTurning);
      return;
    case ID_STATUS_BAR:
      openOverlay(Overlay::StatusBar);
      return;
    case ID_STATUS_BOOK_PERCENT:
      SETTINGS.statusBarBookProgressPercentage = SETTINGS.statusBarBookProgressPercentage ? 0 : 1;
      SETTINGS.saveToFile();
      repaintOverlay();
      return;
    case ID_STATUS_THICKNESS:
    case ID_STATUS_THICKNESS_1:
    case ID_STATUS_THICKNESS_2:
      if (SETTINGS.statusBarProgressBarThickness != id - ID_STATUS_THICKNESS) {
        SETTINGS.statusBarProgressBarThickness = static_cast<uint8_t>(id - ID_STATUS_THICKNESS);
        SETTINGS.saveToFile();
        repaintOverlay();
      }
      return;
    case ID_STATUS_CHAPTER_MARKS:
      SETTINGS.statusBarChapterMarks = SETTINGS.statusBarChapterMarks ? 0 : 1;
      SETTINGS.saveToFile();
      repaintOverlay();
      return;
    case ID_IMAGE_DISPLAY:
      openOverlay(Overlay::ImageDisplay);
      return;
    case ID_DICTIONARY:
      openOverlay(Overlay::Dictionary);
      return;
    case ID_VOCAB_HISTORY:
      SETTINGS.vocabularyHistoryEnabled = SETTINGS.vocabularyHistoryEnabled ? 0 : 1;
      SETTINGS.saveToFile();
      repaintOverlay();
      return;
    default:
      break;
  }
  if (id >= ID_PAGE_TURN_OPTION && id < ID_STATUS_BAR_OPTION) {
    pageTurnOption = id - ID_PAGE_TURN_OPTION;
    openOverlay(Overlay::PageTurnOption);
    return;
  }
  if (id >= ID_STATUS_BAR_OPTION && id < ID_AUTO_OPTION) {
    statusBarOption = id - ID_STATUS_BAR_OPTION;
    openOverlay(Overlay::StatusBarOption);
    return;
  }
  if (id >= ID_VALUE_OPTION) {
    selectSheetOption(id - ID_VALUE_OPTION);
    return;
  }
  if (id >= ID_FONT_OPTION) {
    selectFont(id - ID_FONT_OPTION);
    return;
  }
  if (id >= ID_AUTO_OPTION) {
    // Auto page turn: apply, then back to Page turning.
    const int option = id - ID_AUTO_OPTION;
    autoTurnOption = option;
    toggleAutoPageTurn(static_cast<uint8_t>(option));
    openOverlay(Overlay::PageTurning);
    return;
  }
}

// Adds a digit to the Go to % draft. Only sets the draft: the caller repaints
// the sheet. Returns true when the value changed.
bool EpubReaderActivity::typeGoToPercentDigit(const int digit) {
  const int next = goToPercentDraft <= 0 ? digit : goToPercentDraft * 10 + digit;  // "0" is replaced, not extended
  if (next > 100) return false;                                                    // a book has no more than 100%
  if (next == goToPercentDraft) return false;
  goToPercentDraft = next;
  return true;
}

void EpubReaderActivity::flashGoToPercentKey(const int key) {
  goToPercentFlash = key;
  repaintOverlay();
  goToPercentFlashAt = millis();  // from when the pressed key is on the glass
}

void EpubReaderActivity::handleOverlayInput() {
  if (!toolbarUi) return;
  if (goToPercentFlash >= 0 && millis() - goToPercentFlashAt >= GO_TO_PERCENT_FLASH_MS) {
    // No tap for a while: release the pressed key.
    goToPercentFlash = -1;
    if (overlay == Overlay::GoToPercent) repaintOverlay();
  }

  // Touch first: FreeInkUI routes the frame against the targets the last render
  // registered and hands back the id it mapped to.
  const auto routed = toolbarUi->route(mappedInput);
  if (routed.quick != QuickSettings::Result::None) {
    if (routed.quick == QuickSettings::Result::Redraw) repaintOverlay();
    if (QuickSettings::opensScreen(routed.quick)) openQuickSettingsScreen(routed.quick);
    return;
  }
  if (routed.id == ReaderToolbarUi::kDismiss) {
    closeOverlayToPage();  // a tap on the page above the sheet closes the menu
    return;
  }
  if (routed.id == ID_SIZE_TRACK || routed.id == ID_MARGIN_TRACK) {
    // Held frames only move the draft; the sheet changes once, on lift (a tap is a lift too).
    if (routed.permille >= 0) {
      sliderDraft = routed.permille;
      sliderDirty = true;
    }
    if (routed.released && sliderDirty) commitSliderDraft();
    return;
  }
  if (routed.released && sliderDirty) {
    // The drag ended off the track: apply the value it left behind.
    commitSliderDraft();
    return;
  }
  if (routed.id != 0) {
    activateMenuId(routed.id);
    return;
  }
  // A swipe down closes the whole menu, like a sheet dragged away. It is checked
  // before the routed return: the swipe's release frame counts as routed.
  if (mappedInput.wasSwipe() == MappedInputManager::SwipeDir::Down) {
    closeOverlayToPage();
    return;
  }
  if (routed.routed) return;  // a touch frame the chrome consumed

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    menuBack();
    return;
  }

  // Buttons: Up/Down move the cursor; Confirm activates it. The first press
  // only shows the cursor. Left/Right step a pager, else move the cursor.
  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    if (!panelCursorShown) {
      panelCursorShown = true;
      toolbarUi->moveCursor(1);
      repaintOverlay();
      return;
    }
    // A slider or pager has no action of its own on Confirm; Left/Right step it.
    const auto& confirmSheet = toolbarUi->sheet();
    if (confirmSheet.cursor >= 0 && confirmSheet.cursor < confirmSheet.count &&
        (confirmSheet.items[confirmSheet.cursor].kind == ReaderToolbarUi::Kind::Slider ||
         confirmSheet.items[confirmSheet.cursor].kind == ReaderToolbarUi::Kind::Pager)) {
      return;
    }
    const int id = toolbarUi->cursorId();
    if (id != 0) activateMenuId(id);
    return;
  }

  const bool left = mappedInput.wasReleased(MappedInputManager::Button::Left);
  const bool right = mappedInput.wasReleased(MappedInputManager::Button::Right);
  const bool up = mappedInput.wasReleased(MappedInputManager::Button::Up);
  const bool down = mappedInput.wasReleased(MappedInputManager::Button::Down);
  if (!left && !right && !up && !down) return;

  const auto& sheet = toolbarUi->sheet();
  if ((left || right) && panelCursorShown && sheet.cursor >= 0 && sheet.cursor < sheet.count &&
      (sheet.items[sheet.cursor].kind == ReaderToolbarUi::Kind::Pager ||
       sheet.items[sheet.cursor].kind == ReaderToolbarUi::Kind::Slider)) {
    const auto& stepper = sheet.items[sheet.cursor];
    activateMenuId(left ? stepper.id : stepper.id2);
    return;
  }
  panelCursorShown = true;
  if (toolbarUi->moveCursor((down || right) ? 1 : -1)) repaintOverlay();
}
void EpubReaderActivity::applyReaderTextSettings() {
  {
    RenderLock lock;
    if (section) {
      rememberCurrentContentOffset();
      cachedSpineIndex = currentSpineIndex;
      cachedChapterTotalPageCount = section->pageCount;
      nextPageNumber = section->currentPage;
    }
    // Release the old parser and page table before settings serialization needs heap.
    section.reset();  // force re-pagination with the new settings
  }
  SETTINGS.saveToFile();
  // (Re)load or unload the selected SD-card font for the current family/size.
  // The reader otherwise only loads SD fonts on book open, so without this an
  // in-reader font change wouldn't take effect until re-opening the book.
  // Locked because the render task can load or unload SD font variants too.
  RenderLock lock;
  sdFontSystem.ensureLoaded(renderer);
}

void EpubReaderActivity::navigateToHref(const std::string& hrefStr, const bool savePosition) {
  if (!epub) return;

  std::string anchor;
  const auto hashPos = hrefStr.find('#');
  if (hashPos != std::string::npos && hashPos + 1 < hrefStr.size()) {
    anchor = hrefStr.substr(hashPos + 1);
  }

  bool sameFile = !hrefStr.empty() && hrefStr[0] == '#';
  int targetSpineIndex = sameFile ? currentSpineIndex : epub->resolveHrefToSpineIndex(hrefStr);

  if (targetSpineIndex < 0) {
    LOG_DBG("ERS", "Could not resolve href: %s", hrefStr.c_str());
    return;
  }

  if (savePosition) {
    // Full: drop the oldest entry so Back always returns from the newest jump.
    if (footnoteDepth == MAX_FOOTNOTE_DEPTH) {
      std::copy(savedPositions + 1, savedPositions + MAX_FOOTNOTE_DEPTH, savedPositions);
      footnoteDepth--;
    }
    // A child screen (menu, footnote list) may have released the section;
    // nextPageNumber then holds the page it was on.
    const int page = section ? section->currentPage : nextPageNumber;
    savedPositions[footnoteDepth] = {currentSpineIndex, page};
    footnoteDepth++;
    LOG_DBG("ERS", "Saved position [%d]: spine %d, page %d", footnoteDepth, currentSpineIndex, page);
  }

  {
    RenderLock lock;
    clearDeferredReposition();
    pendingAnchor = std::move(anchor);
    currentSpineIndex = targetSpineIndex;
    nextPageNumber = 0;
    section.reset();
  }
  requestUpdate();
  LOG_DBG("ERS", "Navigated to spine %d for href: %s", targetSpineIndex, hrefStr.c_str());
}

void EpubReaderActivity::saveLinkStack() const {
  // [depth] then depth x (spine u16 LE, page u16 LE)
  uint8_t data[1 + MAX_FOOTNOTE_DEPTH * 4];
  size_t size = 0;
  data[size++] = static_cast<uint8_t>(footnoteDepth);
  for (int i = 0; i < footnoteDepth; i++) {
    const SavedPosition& pos = savedPositions[i];
    data[size++] = pos.spineIndex & 0xFF;
    data[size++] = (pos.spineIndex >> 8) & 0xFF;
    data[size++] = pos.pageNumber & 0xFF;
    data[size++] = (pos.pageNumber >> 8) & 0xFF;
  }
  HalFile f;
  if (!Storage.openFileForWrite("ERS", epub->getCachePath() + "/links.bin", f)) return;
  if (f.write(data, size) != size) LOG_ERR("ERS", "Failed to write link stack");
}

void EpubReaderActivity::loadLinkStack() {
  const std::string path = epub->getCachePath() + "/links.bin";
  if (!Storage.exists(path.c_str())) return;
  {
    HalFile f;
    uint8_t data[1 + MAX_FOOTNOTE_DEPTH * 4];
    if (Storage.openFileForRead("ERS", path, f)) {
      const int size = f.read(data, sizeof(data));
      const int depth = size > 0 ? data[0] : 0;
      if (depth >= 1 && depth <= MAX_FOOTNOTE_DEPTH && size == 1 + depth * 4) {
        const int spineCount = epub->getSpineItemsCount();
        bool valid = true;
        for (int i = 0; i < depth; i++) {
          const uint8_t* p = data + 1 + i * 4;
          savedPositions[i] = {p[0] | (p[1] << 8), p[2] | (p[3] << 8)};
          valid = valid && savedPositions[i].spineIndex < spineCount;
        }
        if (valid) {
          footnoteDepth = depth;
          LOG_DBG("ERS", "Loaded link stack, depth %d", depth);
        }
      }
    }
  }
  // Consumed once: a later exit rewrites it, and an unclean shutdown must not
  // resurrect a stale stack.
  Storage.remove(path.c_str());
}

void EpubReaderActivity::restoreSavedPosition() {
  if (footnoteDepth <= 0) return;
  footnoteDepth--;
  const auto& pos = savedPositions[footnoteDepth];
  LOG_DBG("ERS", "Restoring position [%d]: spine %d, page %d", footnoteDepth, pos.spineIndex, pos.pageNumber);

  {
    RenderLock lock;
    clearDeferredReposition();
    currentSpineIndex = pos.spineIndex;
    nextPageNumber = pos.pageNumber;
    section.reset();
  }
  requestUpdate();
}

void EpubReaderActivity::prepareForSleep() {
  ReaderActivity::prepareForSleep();
  if (!epub || !KOREADER_STORE.getSyncOnSleep() || !KOREADER_STORE.hasCredentials()) return;
  // Sync On Sleep runs after this activity is gone, so hand over the position now.
  // ActivityManager already holds the render lock here; taking it again would deadlock.
  CrossPointPosition position = getCurrentPosition();
  if (isAtEndOfBook() && epub->getSpineItemsCount() > 0) {
    // The finished screen sits one past the last chapter, which has no size or XPath.
    // Hand over the end of the last chapter instead.
    position = {epub->getSpineItemsCount() - 1, 1, 2};
    position.hasResolvedSpineIndex = true;
  }
  syncEngine::noteSleepBook(epub->getPath(), position);
}

// The page itself is in the book's progress file.
void EpubReaderActivity::saveState(const JsonObject state) const {
  ReaderActivity::saveState(state);
  if (isAtEndOfBook()) state["end"] = true;
  if (automaticPageTurnActive) state["turnEvery"] = pageTurnDuration;
  if (overlay == Overlay::None) return;
  state["sheet"] = static_cast<int>(overlay.load());
  const JsonArray pages = state["pages"].to<JsonArray>();
  for (const int page : {spacingPage, settingsPage, pickerPage, pageTurningPage, statusBarPage}) pages.add(page);
  state["turnOption"] = pageTurnOption;
  state["barOption"] = statusBarOption;
  state["percent"] = goToPercentDraft;
  if (toolbarUi && panelCursorShown) state["cursor"] = toolbarUi->sheet().cursor;
}

bool EpubReaderActivity::restoreState(const JsonObjectConst state) {
  if (!epub) return true;  // the message why it cannot be opened
  if (const unsigned long every = state["turnEvery"] | 0UL) {
    pageTurnDuration = every;
    lastPageTurnTime = millis();
    automaticPageTurnActive = true;
  }
  const int sheet = state["sheet"] | 0;
  const bool open = sheet > static_cast<int>(Overlay::None) && sheet <= static_cast<int>(Overlay::StatusBarOption);
  RenderLock lock;
  if (state["end"] | false) {
    currentSpineIndex = epub->getSpineItemsCount();
    section.reset();
  }
  if (!open) return true;
  const auto target = static_cast<Overlay>(sheet);
  if (target == Overlay::Dictionary) scanDictionaries();
  // The page and the sheet over it are drawn as one frame.
  openReaderMenu(target);
  const JsonArrayConst pages = state["pages"];
  spacingPage = pages[0] | 0;
  settingsPage = pages[1] | 0;
  pickerPage = pages[2] | -1;
  pageTurningPage = pages[3] | 0;
  statusBarPage = pages[4] | 0;
  pageTurnOption = state["turnOption"] | 0;
  statusBarOption = state["barOption"] | 0;
  goToPercentDraft = state["percent"] | -1;
  if (!state["cursor"].isNull()) {
    panelCursorShown = true;
    toolbarUi->sheet().cursor = state["cursor"] | -1;
  }
  return true;
}

bool EpubReaderActivity::repeat(const screenstate::Step& step, const std::string& child) {
  using Kind = screenstate::Step::Kind;
  if (!epub) return false;
  if (step.kind == Kind::Quick) {
    // Closing that screen goes back to the sheet it was opened from.
    overlay = static_cast<Overlay>(std::clamp(atoi(step.what.c_str()), 0, static_cast<int>(Overlay::StatusBarOption)));
    openQuickSettingsScreen(static_cast<QuickSettings::Result>(step.index));
    return true;
  }
  if (step.kind != Kind::Action) return false;
  if (step.index == STEP_XRAY) return openXRayFor(step.what);
  if (step.index == STEP_LOOKUP) {
    reopenLookup(step.what);
    return true;
  }
  const auto action = static_cast<MenuAction>(step.index);
  switch (action) {
    case MenuAction::FOOTNOTES:
      if (currentPageFootnotes.size() < 2) return false;
      openFootnoteSelect(!step.what.empty());
      return true;
    case MenuAction::SELECT_CHAPTER:
    case MenuAction::GO_TO_PERCENT:
    case MenuAction::BOOKMARKS:
    case MenuAction::SAVE_CLIPPING:
    case MenuAction::VIEW_CLIPPINGS:
    case MenuAction::XRAY:
    case MenuAction::DISPLAY_QR:
    case MenuAction::DICTIONARY:
    case MenuAction::TAP_TARGETS:
      onReaderMenuConfirm(action);
      return true;
    default:
      return false;
  }
}

void EpubReaderActivity::reopenLookup(const std::string& text) {
  auto page = section ? section->loadPage(section->currentPage) : nullptr;
  if (!page) return;
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  auto lookup = makeUniqueNoThrow<DictionaryWordSelectActivity>(
      renderer, mappedInput, std::move(page), left + SETTINGS.screenMargin, top + SETTINGS.screenMargin, text);
  if (!lookup) {
    LOG_ERR("CLIP", "OOM: dictionary lookup activity");
    return;
  }
  startActivityForResult(std::move(lookup), [this](const ActivityResult&) { requestUpdate(); });
}

void EpubReaderActivity::loadCachedBookmarks() {
  cachedBookmarks.clear();
  if (!epub) {
    currentPageBookmarked = false;
    return;
  }

  BookmarkFile::load(epub->getPath(), cachedBookmarks);
  updateBookmarkFlag();
}

void EpubReaderActivity::addBookmark() {
  if (!section || !epub) return;
  LOG_DBG("ERS", "Toggle bookmark at spine %d, page %d", currentSpineIndex, section ? section->currentPage : -1);
  int currentPage;
  int pageCount;
  {
    RenderLock lock;
    pageCount = section->estimatedTotalPages();
    currentPage = section->currentPage;
  }

  SavedProgressPosition progress = ProgressMapper::toSavedProgress(epub, getCurrentPosition());
  const ProgressRange pageRange = getPageProgressRange(epub, currentSpineIndex, currentPage, pageCount);

  const size_t bookmarkCountBeforeToggle = cachedBookmarks.size();
  cachedBookmarks.erase(std::remove_if(cachedBookmarks.begin(), cachedBookmarks.end(),
                                       [&](const BookmarkEntry& b) {
                                         return bookmarkMatchesProgress(b, currentSpineIndex, currentPage, pageCount,
                                                                        pageRange);
                                       }),
                        cachedBookmarks.end());
  if (cachedBookmarks.size() != bookmarkCountBeforeToggle) {
    bookmarkRemoved = true;
    currentPageBookmarked = false;
  } else {
    std::string pageText;
    if (currentPage >= 0 && currentPage < pageCount) {
      pageText = section->getTextFromSectionFile();
    }
    BookmarkEntry entry;
    entry.percentage = progress.percentage;
    entry.xpath = progress.xpath;
    entry.summary = BookmarkUtil::sanitizeBookmarkSummary(pageText);
    entry.computedSpineIndex = currentSpineIndex;
    entry.computedChapterPageCount = pageCount;
    entry.computedChapterProgress = currentPage;
    const std::optional<uint32_t> offset =
        currentPageVisibleOffset.has_value() ? currentPageVisibleOffset
        : (currentPage >= 0 && currentPage < section->pageCount)
            ? section->getVisibleTextOffsetForPage(static_cast<uint16_t>(currentPage))
            : std::nullopt;
    if (offset.has_value()) {
      entry.visibleTextOffset = *offset;
      entry.hasVisibleTextOffset = true;
    }
    cachedBookmarks.insert(cachedBookmarks.begin(), entry);
    bookmarkRemoved = false;
    currentPageBookmarked = true;
  }

  if (!BookmarkFile::save(epub->getPath(), cachedBookmarks)) {
    LOG_ERR("ERS", "Failed to save bookmarks");
  }
  requestUpdate();
}

void EpubReaderActivity::updateBookmarkFlag() {
  if (!section || !epub || cachedBookmarks.empty()) {
    currentPageBookmarked = false;
    return;
  }
  const int pageCount = section->estimatedTotalPages();
  const ProgressRange pageRange = getPageProgressRange(epub, currentSpineIndex, section->currentPage, pageCount);
  currentPageBookmarked = std::any_of(cachedBookmarks.begin(), cachedBookmarks.end(), [&](const BookmarkEntry& b) {
    return bookmarkMatchesProgress(b, currentSpineIndex, section->currentPage, pageCount, pageRange);
  });
}

ScreenshotInfo EpubReaderActivity::getScreenshotInfo() const {
  ScreenshotInfo info;
  info.readerType = ScreenshotInfo::ReaderType::Epub;
  if (epub) {
    snprintf(info.title, sizeof(info.title), "%s", epub->getTitle().c_str());
    info.spineIndex = currentSpineIndex;
  }
  // With the section released (reader left from the chapter list), the saved position stands in.
  const ChapterPosition position = chapterPosition();
  if (section || position.hasTotal()) {
    info.currentPage = position.displayPage();
    info.totalPages = position.totalPages;
    if (epub && epub->getBookSize() > 0 && position.hasTotal()) {
      info.progressPercent = bookPercentFor(position);
      // 100 only on the last page of a fully laid-out chapter: rounding must not
      // report a long book finished early. Without the section that is unknown.
      const bool lastPage = section && currentSpineIndex == epub->getSpineItemsCount() - 1 && !section->isBuilding() &&
                            !section->isPartial() && position.displayPage() >= position.totalPages;
      const float chapterEnd = static_cast<float>(position.displayPage()) / static_cast<float>(position.totalPages);
      const int endPct = static_cast<int>(epub->calculateProgress(currentSpineIndex, chapterEnd) * 100.0f);
      info.endProgressPercent = lastPage ? 100 : std::clamp(endPct, 0, 99);
    }
  }
  if (isAtEndOfBook()) info.endProgressPercent = 100;
  return info;
}

bool EpubReaderActivity::onLastPageOfBook() const {
  if (!epub || !section || section->isBuilding() || section->isPartial()) return false;
  const int total = section->estimatedTotalPages();
  return currentSpineIndex == epub->getSpineItemsCount() - 1 && total > 0 && section->currentPage >= total - 1;
}

int EpubReaderActivity::pageEndPercent() const {
  if (!epub || !section) return 0;
  const int total = section->estimatedTotalPages();
  const float chapterEnd =
      total > 0 ? std::clamp(static_cast<float>(section->currentPage + 1) / static_cast<float>(total), 0.0f, 1.0f)
                : 0.0f;
  // Rounding must not report a book finished before its last page.
  if (onLastPageOfBook()) return 100;
  return std::clamp(static_cast<int>(epub->calculateProgress(currentSpineIndex, chapterEnd) * 100.0f + 0.5f), 0, 99);
}

int EpubReaderActivity::getProgressBasisPoints() const {
  if (isAtEndOfBook()) return 10000;
  if (!epub || !section || epub->getBookSize() == 0) return getProgressPercent() * 100;
  const int totalPages = section->estimatedTotalPages();
  if (totalPages <= 0) return getProgressPercent() * 100;
  if (onLastPageOfBook()) return 10000;
  const float chapterProgress = static_cast<float>(section->currentPage) / static_cast<float>(totalPages);
  const int basisPoints =
      static_cast<int>(epub->calculateProgress(currentSpineIndex, chapterProgress) * 10000.0f + 0.5f);
  return std::clamp(basisPoints, 0, 10000);
}

CrossPointPosition EpubReaderActivity::getCurrentPosition() const {
  const int currentPage = section ? section->currentPage : nextPageNumber;
  const int totalPages = section ? section->estimatedTotalPages() : cachedChapterTotalPageCount;
  std::optional<uint16_t> paragraphIndex;
  if (section && currentPage >= 0 && currentPage < section->pageCount) {
    const uint16_t paragraphPage =
        currentPage > 0 ? static_cast<uint16_t>(currentPage - 1) : static_cast<uint16_t>(currentPage);
    if (const auto pIdx = section->getParagraphIndexForPage(paragraphPage)) {
      paragraphIndex = *pIdx;
    }
  }

  CrossPointPosition localPos = {currentSpineIndex, currentPage, totalPages};
  localPos.hasResolvedSpineIndex = true;
  localPos.hasMappedPage = true;
  if (section && currentPage >= 0 && currentPage < section->pageCount) {
    if (const auto offset = section->getVisibleTextOffsetForPage(static_cast<uint16_t>(currentPage))) {
      localPos.visibleTextOffset = *offset;
      localPos.hasVisibleTextOffset = true;
    }
  }
  if (paragraphIndex.has_value()) {
    localPos.paragraphIndex = *paragraphIndex;
    localPos.hasParagraphIndex = true;
  }
  return localPos;
}
