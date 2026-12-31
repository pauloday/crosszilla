#pragma once

#include <Epub.h>
#include <Epub/FootnoteEntry.h>
#include <Epub/PageLink.h>
#include <Epub/Section.h>
#include <HalMemory.h>

#include <atomic>
#include <memory>
#include <optional>
#include <vector>

#include "BookmarkEntry.h"
#include "ChapterPosition.h"
#include "ClipSelectionActivity.h"
#include "EpubReaderMenuActivity.h"
#include "LinkNoteTitle.h"
#include "MovedPages.h"
#include "NoteSheet.h"
#include "ProgressMapper.h"
#include "ReaderActivity.h"
#include "ReaderToolbarUi.h"
#include "components/OptionPopup.h"
#include "components/StatusLine.h"
#include "util/DictionaryRegistry.h"
#include "xray/XRayFile.h"

class EpubReaderActivity final : public ReaderActivity {
  // Reused for this reader's lifetime; never consumes internal RAM.
  HalMemory::PsramBuffer grayPlanes;
  std::shared_ptr<Epub> epub;
  std::unique_ptr<Epub::SyncMetadata> vocabularyMetadata;
  std::unique_ptr<Section> section = nullptr;
  int currentSpineIndex = 0;
  int nextPageNumber = 0;
  std::optional<uint16_t> pendingPageJump;
  std::string pendingAnchor;
  int cachedSpineIndex = 0;
  int cachedChapterTotalPageCount = 0;
  std::optional<uint32_t> cachedVisibleTextOffset;
  std::optional<uint32_t> currentPageVisibleOffset;
  std::optional<uint32_t> pendingOffsetJump;
  unsigned long lastPageTurnTime = 0UL;
  unsigned long pageTurnDuration = 0UL;
  int8_t pendingManualTurn = 0;
  bool pendingManualTurnTouch = false;
  bool pendingPercentJump = false;
  float pendingSpineProgress = 0.0f;
  bool pendingScreenshot = false;
  bool pendingSyncSaveError = false;
  unsigned long syncSaveErrorTime = 0UL;  // when "Couldn't save your place" was shown
  uint8_t pageLoadRetryCount = 0;
  static constexpr uint8_t MAX_PAGE_LOAD_RETRIES = 3;
  bool automaticPageTurnActive = false;
  bool showBookmarkMessage = false;
  bool showDictionaryMessage = false;
  unsigned long dictionaryMessageTime = 0UL;
  bool showFontDamagedMessage = false;
  unsigned long fontDamagedMessageTime = 0UL;
  bool showClippingMessage = false;
  StrId clippingMessage = StrId::STR_CLIPPING_SAVED;
  unsigned long clippingMessageTime = 0UL;
  bool currentPageBookmarked = false;
  int idlePrewarmSpine = -1;
  int idlePrewarmPage = -1;
  int idlePrewarmOffset = 0;
  bool idlePrewarmBackward = false;
  unsigned long lastRenderCompleteMs = 0;
  bool bookmarkRemoved = false;
  std::vector<BookmarkEntry> cachedBookmarks;
  bool recentsEntryRemoved = false;
  unsigned long bookmarkMessageTime = 0UL;
  bool pendingReadFolderMove = false;

  // Reader menu sheet (ReaderToolbarUi). Toolbar is the main sheet; the others
  // are sub-sheets that replace it in place. Typography, Spacing and Advanced
  // are text settings sheets behind one icon; their option sheets sit under them (FontSize and
  // FontWeight under Typography, the Spacing rows under Spacing, Publisher,
  // AutoTurn, StatusTitle and the image and dictionary sheets under Advanced).
  enum class Overlay {
    None, Toolbar, Typography, Spacing, Advanced, AutoTurn, Font,
    FontSize, FontWeight, Orientation, LineHeight, WordSpacing, LetterSpacing, Indent, Alignment, Margin, Publisher,
    ImageDisplay, Dictionary, StatusTitle,
    Note  // a note of the book (NoteSheet), not a sheet of the menu
  };
  // Written by the loop task and read by the render task, which paints the
  // overlay as soon as it sees it open.
  std::atomic<Overlay> overlay{Overlay::None};
  // Text settings sheets keep the page visible above them (no header band, no dim).
  static bool isTextSheet(Overlay o);
  // The lists of settings, from the icon strip to the foot of the screen.
  static bool isFullScreen(Overlay o);
  // The sheet Back returns to; None for the main sheet, whose Back closes the menu.
  static Overlay parentOf(Overlay o);
  // Pages of sheets over the page (each at most 60% of the screen height).
  // pickerPage -1 = the page holding the current choice.
  int pickerPage = -1;  // Font picker, Text alignment, Publisher fonts, and the other pickers
  // Dictionary sheet: the folders found when the sheet opened. Filled and freed
  // by openOverlay()/closeOverlayToPage() under the RenderLock, never per render.
  std::vector<DictionaryEntry> dictionaries;
  // First rows of the full-screen lists; kept while their option sheets are open.
  int spacingRow = 0;   // Layout
  int settingsRow = 0;  // Font and Advanced
  // Written by buildMenuSheet (render task): the rows of such a list that are whole, and how far it can scroll.
  std::atomic<int> wholeRows{0};
  std::atomic<int> lastFirstRow{0};
  bool scrollRows(int by);  // false: there is nothing more that way
  void scanDictionaries();
  void releaseDictionaries();
  // Written by buildMenuSheet (render task): the page shown and the page count.
  std::atomic<int> shownPage{0};
  std::atomic<int> sheetPages{1};
  std::atomic<Overlay> pagedOverlay{Overlay::None};  // the sheet those two belong to
  // Whether the sheet draws its button cursor. Button boards always do; touch
  // boards only once a button has moved it.
  bool panelCursorShown = false;
  // FreeInkUI chrome + tap targets for the overlay; created when it opens,
  // released when it closes.
  std::unique_ptr<ReaderToolbarUi> toolbarUi;
  // True while a clean-page snapshot (renderer.storeBwBuffer) backs the open
  // overlay, letting panel->toolbar steps restore the page without a full
  // re-render. Discarded on close / whenever the page under the overlay changes.
  bool overlayPageStored = false;
  // Counts the overlay paints renderBook() makes after rendering a page. It
  // tells openOverlay() that the render task painted the overlay it was
  // opening while it waited for the RenderLock.
  std::atomic<uint32_t> overlayPaintsAfterRender{0};
  // A background build step lent the framebuffer: it came back white while the panel still shows the
  // page. Until renderBook() redraws, nothing may be painted straight onto it. Set by the loop task,
  // cleared by the render task.
  std::atomic<bool> pageBufferStale{false};
  // True while a deferred overlay chrome refresh (pushOverlayRefresh) may still
  // be running on the panel. settleOverlayRefresh() must run before the
  // framebuffer is touched or another differential refresh is pushed.
  bool overlayRefreshPending = false;
  void pushOverlayRefresh();
  void settleOverlayRefresh();
  int autoTurnOption = 0;  // current auto page-turn rate index (Advanced sheet)
  // Slider drags (font size, screen margin): held frames only move the
  // draft; the sheet changes once, on lift.
  bool sliderDirty = false;
  int sliderDraft = 0;  // track position 0..1000 of the drag in progress

  // Footnote support
  std::vector<FootnoteEntry> currentPageFootnotes;
  std::vector<PageLink> currentPageLinks;
  int currentPageLinkMarginLeft = 0;
  int currentPageLinkMarginTop = 0;
  struct SavedPosition {
    int spineIndex;
    int pageNumber;
  };
  static constexpr int MAX_FOOTNOTE_DEPTH = 3;
  SavedPosition savedPositions[MAX_FOOTNOTE_DEPTH] = {};
  int footnoteDepth = 0;
  void pushSavedPosition();
  struct Start {
    std::string chapter;
    uint32_t offset;
  };
  std::optional<Start> start_;  // of startAt()
  // The back-stack outlives the reader (sleep, home) in links.bin so Back
  // still returns to where a followed link was tapped.
  void saveLinkStack() const;
  void loadLinkStack();

  uint16_t buildViewportWidth = 0;
  uint16_t buildViewportHeight = 0;
  bool partialRebuildStartFailed = false;

  int lastSavedSpineIndex = -1;
  int lastSavedPage = -1;
  int lastSavedPageCount = -1;
  // The last save was the end-of-book position.
  bool lastSavedAtEnd = false;
  // Chapter title shown in the status bar, cached per spine item.
  mutable int statusTitleSpine = -1;
  mutable std::string statusTitle;
  // Status bar data, loaded once per book when a status bar item needs it:
  // each spine item's cumulative size, the chapters, and the page counts of spine items laid out at spinePagesSpec's
  // settings.
  mutable bool spineEndsLoaded = false;
  mutable bool chaptersLoaded = false;
  mutable std::vector<int> chapterStarts;  // the first spine item of each
  mutable Theme::BookChapters chapters;
  mutable std::vector<uint32_t> spineEnds;
  mutable std::vector<uint16_t> spinePages;
  mutable uint32_t spinePagesSpec = 0;

  static constexpr int BUILD_PAGES_PER_CHUNK = 8;
  static constexpr int BACKGROUND_BUILD_PAGES_PER_TICK = 2;
  static constexpr size_t BACKGROUND_BUILD_MIN_FREE_HEAP = 32 * 1024;
  static constexpr size_t BACKGROUND_BUILD_MIN_MAX_ALLOC = 16 * 1024;
  // Requires the render lock; heap admission is checked separately by the build tick.
  bool backgroundBuildWanted() const;
  bool buildTickHeapGate();
  bool buildHeapPaused = false;
  // One bounded build step on the loop task, in a frame whose input did nothing. Lays out about
  // BACKGROUND_BUILD_PAGES_PER_TICK pages (one 1 KB parse step may add more) and hands the loop
  // back as soon as a button is down, so a short press is seen before more pages are built.
  // Returns true if a repaint was requested (caller should skip idle prewarm for this frame).
  bool backgroundBuildTick();
  void idlePrewarmTick();
  bool anyButtonPressed() const;
  // A background build failed in this spine. The error would likely recur, so from then on the
  // spine is built only as far as the reader goes; pages from earlier build steps stay readable.
  int backgroundBuildFailedSpine = -1;
  // Bluetooth page turner: every chapter build stops the radio until the chapter is built and its
  // page is shown. False: the radio still holds or is taking the heap, and the build must not run.
  std::atomic<bool> radioReleasedForBuild{false};
  bool makeRoomForChapterBuild();
  static constexpr uint32_t BUILD_ROOM_WAIT_MS = 5000;
  static constexpr uint32_t BUILD_ROOM_STEP_MS = 50;
  // The menu, since there is no home screen to go to.
  bool handleHomeGesture() override;
  void leaveFor(navstrip::Place place) override;
  bool handleLightPanelGesture() override;
  bool inputOverPage() const override { return overlay != Overlay::None || ReaderActivity::inputOverPage(); }
  // "Connecting Bluetooth…" or "Bluetooth failed" in the status line slot.
  mutable LinkNoteTitle linkNoteTitle;
  // Status line (components/StatusLine.h): true when no font fits in the top margin and messages
  // take the status bar's title slot instead.
  void updateStatusLineSlot(int marginTop, int marginLeft, int marginRight);
  // The message the page shows in the status line slot, if any (build, note, Bluetooth link).
  const char* readerNote(bleturner::LinkNote link, statusline::Tone& tone) const;
  // The page drawn before a chapter build (PSRAM), so a message shown during the build can be
  // painted over it: the build lends the framebuffer and returns it white.
  uint8_t* buildPageSnapshot = nullptr;
  void takeBuildPageSnapshot();
  void dropBuildPageSnapshot();
  static constexpr size_t RENDER_MIN_FREE_HEAP = 24 * 1024;
  static constexpr int PARTIAL_REBUILD_START_MARGIN = 15;
  static constexpr int BUILD_POPUP_PAGE_THRESHOLD = 20;
  static constexpr size_t BUILD_POPUP_BYTE_THRESHOLD = 96 * 1024;
  static constexpr unsigned long BUILD_POPUP_DEADLINE_MS = 1000;
  bool buildPopupPending = false;
  void showBuildPopup();
  bool applyDeferredReposition();
  void clearDeferredReposition();
  bool pageTurnLocked(bool isForward);  // Caller holds RenderLock.
  // Where the text was moved to with a finger. It counts for this page in this layout only: any other page is shown as
  // it was laid out.
  struct MovedText {
    int spine = -1;
    MovedPages::Place at;
    uint32_t layout = 0;
  } movedText;
  uint32_t layoutSignature() const;
  MovedPages movedPages() const;
  // What is on the screen: from here to where the next screen starts.
  MovedPages::Place viewPlace() const;
  void setViewPlace(MovedPages::Place place);
  std::unique_ptr<Page> loadView(MovedPages::Place* next = nullptr) const;
  void moveText(int down);  // pixels
  void rememberCurrentContentOffset();
  bool saveProgress(int spineIndex, int currentPage, int pageCount);
  void jumpTo(float fraction);  // of the book
  void openNavigation();
  void onReaderMenuConfirm(EpubReaderMenuActivity::MenuAction action);
  int currentTocIndex() const;
  // Live section position, or the values cached before a child screen
  // released the section.
  ChapterPosition chapterPosition() const;
  int bookPercentFor(const ChapterPosition& position) const;
  // `target`: the sheet to show; any sheet but the main menu keeps its page.
  void openReaderMenu(Overlay target = Overlay::Toolbar);
  // The toolbar and its panels are UI drawn over the page: on a gray-UI panel
  // their frames go out as 16-level images like any other screen's. Begun when
  // the chrome is painted, ended once that paint has been pushed.
  bool overlayGrayFrame = false;
  // The page on screen went out with a grayscale pass (images or AA text).
  bool pageShownWithGrays = false;
  void endOverlayGrayFrame();
  void openOverlay(Overlay target);
  void closeOverlayToPage();
  void discardOverlayPage();
  void handleOverlayInput();
  void renderOverlay();
  // Reader menu: ids routed from ReaderToolbarUi, the sheet repaint, and the
  // option pickers for the text settings rows.
  void activateMenuId(int id);
  void menuBack();
  void repaintOverlay();
  void runMenuLeaf(EpubReaderMenuActivity::MenuAction action);
  void selectSheetOption(int option);
  void commitSliderDraft();
  bool setScreenMarginIndex(int index);
  void buildMenuSheet(ReaderToolbarUi::Sheet& sheet, int bookPercent);
  std::string fontFamilyLabel() const;
  // Persist + re-paginate + re-render under the open panel (live preview).
  void applyTextSettingLive();
  void stepFontSize(int direction);
  // Persist the reader text settings, (re)load the selected SD font, and
  // re-paginate the current chapter so changes apply without re-opening the book.
  void applyReaderTextSettings();
  int fontCount() const;
  int currentFontIndex() const;
  void selectFont(int index);
  void openFootnoteSelect(bool reopenMenuOnCancel);
  // The number of a note shows the note over the page; any other link leads to its place. `pageShown`: the page is on
  // the screen, not another one that was over it.
  void followLink(std::string href, bool pageShown);
  bool openNote(const std::string& href, bool pageShown);
  void handleNoteInput();
  NoteSheet note;
  std::string noteHref;
  std::string restoreNoteHref;  // the note that was open when the reader slept, until its page is laid out
  void openDictionaryWordSelect();
  // Selection to restore when returning from a dictionary lookup.
  ClipSelectionActivity::Selection pendingLookupSelection;
  ClipSelectionActivity::Selection lookupReturnSelection;
  void startClipSelection(int initialX = -1, int initialY = -1,
                          ClipSelectionActivity::Mode mode = ClipSelectionActivity::Mode::Clip);
  int clippingAtPoint(const Page& page, int x, int y) const;
  // The book's X-Ray file: its path (empty: none), and what it holds once it was needed.
  std::string xrayPath;
  std::shared_ptr<xray::XRayFile> xrayFile;
  bool loadXRay();  // false: shows that the file cannot be read
  xray::Position xrayPosition() const;
  void openXRay(const xray::Position& at);
  // The entry, or the entries, a text on the page names. False: none.
  bool openXRayFor(const std::string& text);
  void showNote(StrId message);
  // The word again whose definition was open. It is in the vocabulary already.
  void reopenLookup(const std::string& text);
  void applyProgressChange(const ProgressChangeResult& progress);
  bool launchKOReaderSync();
  unsigned long confirmLongPressThreshold() const;
  void toggleAutoPageTurn(uint8_t selectedPageTurnOption);
  void loadCachedBookmarks();
  void addBookmark();
  void updateBookmarkFlag();

  void navigateToHref(const std::string& href, bool savePosition = false);
  void restoreSavedPosition();

  void renderContents(std::unique_ptr<Page> page, int orientedMarginTop, int orientedMarginRight,
                      int orientedMarginBottom, int orientedMarginLeft, bool sheetOpen);
  bool drawClippingHighlights(const Page& page, int fontId, int orientedMarginTop, int orientedMarginLeft) const;
  // What a page shows besides its text: the bookmark corner and a note.
  void renderStatusBar() const;
  // The status bar, at the foot of the menu.
  // Returns its height; without `draw` it only measures.
  int menuStatusBar(bool draw) const;
  bool loadSpineEnds() const;
  void loadChapters() const;
  // Book page and page count, estimated from the chapters laid out so far;
  // {0, 0} when nothing is known yet.
  std::pair<int, int> estimatedBookPage(int currentPage, int chapterPages) const;
  void applyOrientation(uint8_t orientation);
  void applyInitialOrientation() override;
  // The orientation the current layout was built for. The control center's
  // orientation tile can move SETTINGS.orientation while this reader sits on
  // the activity stack, and Pop restores it without onEnter(), so the drift has
  // to be noticed here rather than assumed away.
  uint8_t appliedOrientation = 0;

  // Modal shown when a protected book refuses to open (loan expired /
  // date unverified); OK exits, "Connect to Wi-Fi" (when offered) gets
  // the date and reopens the book.
  OptionPopup loadFailurePopup;
  // Protection error captured by loadBook() for handleLoadFailure(); the
  // failed Epub itself does not outlive loadBook().
  std::string loadProtectionError;

  bool loadBook() override;
  bool handleLoadFailure() override;
  // Wi-Fi join + SNTP for a loan whose date could not be verified, then a
  // clean re-open of the book.
  void beginLoanTimeSync();
  std::string getBookTitle() const override { return epub ? epub->getTitle() : ""; }
  std::string getBookAuthor() const override { return epub ? epub->getAuthor() : ""; }
  std::string getBookThumbBmpPath() const override { return epub ? epub->getThumbBmpPath() : ""; }
  int getProgressBasisPoints() const override;
  // On the book's last page, with its chapter fully laid out (a partial layout's page total is an estimate).
  bool onLastPageOfBook() const;
  // The book percent at the end of the current page: as the status bar and toolbar show it.
  int pageEndPercent() const;
  void renderBook() override;
  void onEndOfBookRendered() override;
  void cacheLibraryState() override;

  // Last book page / total written to pages.bin (-1: none yet this session).
  int cachedBookPage = -1;
  int cachedBookPages = -1;

 public:
  explicit EpubReaderActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string bookPath,
                              bool allowFastInitialRefresh)
      : ReaderActivity("EpubReader", renderer, mappedInput, std::move(bookPath), allowFastInitialRefresh) {}
  ~EpubReaderActivity() override;

  void startAt(std::string chapter, uint32_t offset) override { start_ = {std::move(chapter), offset}; }

  void loop() override;
  void prepareForSleep() override;
  void render(RenderLock&& lock) override;

  bool pageTurn(bool isForward) override;
  bool skipPages(int amount) override;
  bool remoteShortcut(bool readerMenu) override;
  bool isAtEndOfBook() const override;
  bool showsSideMark(sidemark::Turns& turns) const override;
  void onReturnFromEndOfBook() override;

  bool skipLoopDelay() override;
  // Auto page turn is reading without input, so it must not trip the sleep timeout.
  bool preventAutoSleep() override { return automaticPageTurnActive; }

  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;

  ScreenshotInfo getScreenshotInfo() const override;
  CrossPointPosition getCurrentPosition() const;
};
