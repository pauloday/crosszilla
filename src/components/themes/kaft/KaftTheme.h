#pragma once

#include <BoardConfig.h>

#include "components/KaftShade.h"
#include "components/themes/BaseTheme.h"

class GfxRenderer;


// Kaft theme metrics (zero runtime cost)
namespace KaftMetrics {
// Every tappable button or control is at least 40 design px tall (80 physical
// px, 53 logical): the same size as D(40) in MaskIcon.h on a 1.5x panel.
constexpr int MIN_TOUCH_HEIGHT = 53;
constexpr ThemeMetrics values = {.batteryWidth = 16,
                                 .batteryHeight = 12,
                                 // Shared anchor for every header band, including the cover-grid
                                 // home's status band; roomy enough that the strip clears the edge.
                                 .topPadding = 10,
                                 // Title row centring: the status bar (67) less the title frame's
                                 // 16 design px bottom padding (21), less topPadding.
                                 .batteryBarHeight = 36,
                                 // Icon strip 57 + header 49 design px (title row 40, 4 above and below, divider 1), less
                                 // topPadding.
                                 // Plus the bezel offset that lowers the status row (X4 Pro), so the title keeps its gap.
                                 .headerHeight = 131 + BoardConfig::DEFAULT_DEVICE.headerOffsetY,
                                 .verticalSpacing = 16,
                                 .previewPadding = 12,
                                 .previewHeightPercent = 30,
                                 .contentSidePadding = 20,
                                 .listRowHeight = 40,
                                 .listWithSubtitleRowHeight = 60,
                                 .listRowGap = 0,
                                 .listRowRadius = 6,
                                 .listInset = 0,
                                 .listSidePadding = 16,
                                 .listSelectionStyle = 1,  // light pill
                                 .listScrollWidth = 4,
                                 .listScrollSide = 0,
                                 .listTitleBold = false,
                                 .headerSidePadding = 18,
                                 .headerUnderlineSize = 3,
                                 .headerTitleAlign = 0,  // left
                                 .headerBatterySide = 0,
                                 .headerClockCentered = false,
                                 .menuSpacing = 8,
                                 .tabSpacing = 8,
                                 .tabBarHeight = 48,
                                 .scrollBarWidth = 4,
                                 .scrollBarRightOffset = 5,
                                 .homeTopPadding = 67,  // under the 50 design px status bar
                                 .homeContinueReadingInMenu = false,
                                 .homeMenuTopOffset = 16,
                                 .buttonHintsHeight = 40,
                                 .sideButtonHintsWidth = 30,
                                 .progressBarHeight = 16,
                                 .progressBarMarginTop = 1,
                                 .statusBarHorizontalMargin = 5,
                                 .statusBarVerticalMargin = 35,  // status row + gap: room for a title shown over a bar-only status bar
                                 .keyboardKeyHeight = 56,
                                 .keyboardKeySpacing = 0,
                                 .keyboardCenteredText = false,
                                 .keyboardVerticalOffset = -7,
                                 .keyboardTextFieldWidthPercent = 85,
                                 .keyboardWidthPercent = 94,
                                 .popupTopOffsetRatio = 0.165f,
                                 .popupMarginX = 16,
                                 .popupMarginY = 12,
                                 .popupFrameThickness = 2,
                                 .popupCornerRadius = 6,
                                 .popupTextBold = false,
                                 .popupTextInverted = false,
                                 .popupTextBaselineOffsetY = -2,
                                 .optionPopupItemSpacing = 8,
                                 .optionPopupInnerPadding = 20,
                                 .optionPopupSelectionVPadding = 12,
                                 .optionPopupDialogSideMargin = 20,
                                 .textFieldHorizontalPadding = 6,
                                 .textFieldNormalThickness = 1,
                                 .textFieldCursorThickness = 3,
                                 .textFieldLineEndOffset = 0,
                                 .controlRadius = 6,
                                 .sheetRadius = 6,
                                 .capsuleRadius = 6,
                                 .minTouchHeight = MIN_TOUCH_HEIGHT};
}  // namespace KaftMetrics

// The light button plate shared by the frontlight panel and the option picker
// (KaftControlCenter.cpp).
void kaftPlate(const GfxRenderer& r, const Rect& rc, int radius, bool left, bool right, bool dark);
// The same at a panel gray level.
void kaftPlateLevel(const GfxRenderer& r, const Rect& rc, int radius, bool left, bool right, int level);
// One cell of a grid that runs to the edges of the screen (KaftControlCenter.cpp): paper, or a light gray when `on`.
// There are no lines between the cells.
void kaftCell(const GfxRenderer& r, const Rect& rc, bool on);
// The top row of the screens with the icon strip, in place of the status bar (KaftStatusBar.cpp): a grid with one cell
// for each place, the first with the battery. On a landscape screen the free cell after it holds the clock and the title.
struct KaftStripRow {
  Rect place[navstrip::COUNT];      // by navstrip::Place; empty for a part this build leaves out
  int freeLeft = 0, freeRight = 0;  // what is left of the free cell
};
// The columns that the icon strip and the light sliders share: one for each place, the battery and wrench cell takes
// two. A landscape screen has more, for the free cell.
int kaftColumns(const GfxRenderer& r);
int kaftColumnX(const GfxRenderer& r, int column);  // its left edge; kaftColumns() = the screen's right edge
int kaftStripRowTop(const GfxRenderer& r);
int kaftStripHeaderHeight(const GfxRenderer& r);  // from the screen's top
// `withMessage`: draws the status line message, which takes the place of what it covers while it lasts.
KaftStripRow kaftStripRow(const GfxRenderer& r, navstrip::Place here, bool withMessage = true);
// Where status line messages go on the screen being drawn (KaftStatusBar.cpp).
void kaftSetStatusSlots(const Rect& beside, const Rect& over);
// One line of text at `top`, where the book's menu has its status bar.
int kaftFootLineHeight();
// Centred, or at the left with `right` at the other end.
void kaftFootLine(const GfxRenderer& r, int top, const char* text, const char* right);
// The title of a text, `right` at the other end, over a progress bar. `sub` is an indented line between them.
struct KaftTitleFoot {
  std::string title;
  std::string right;
  std::string sub;
  std::string subRight;
  int percent = -1;  // -1: not known, the bar stays empty
};
int kaftTitleFootHeight(const KaftTitleFoot& foot);
void kaftTitleFoot(const GfxRenderer& r, int top, const KaftTitleFoot& foot);
// Height of a tile, design px: with space around it, and as a cell of a grid.
constexpr int KAFT_TILE_HEIGHT = 64;
constexpr int KAFT_CELL_HEIGHT = 72;
// The folded corner of a bookmarked book page, at its top right (KaftStatusBar.cpp).
void kaftBookmarkCorner(const GfxRenderer& r);
// A flat rectangle at a panel gray level (0 paper .. 15 ink); a light dither
// where the frame has no grays (KaftList.cpp).
void kaftGrayFill(const GfxRenderer& r, int x, int y, int w, int h, int level);
// Tone curve for cover art on the panel (KaftLibrary.cpp): GfxRenderer::remapGray table.
const uint8_t* kaftCoverToneLut();
// A book cover in `box`: the thumb at `coverPath` for Art, else a placeholder (KaftList.cpp).
void kaftBookCover(const GfxRenderer& r, const Rect& box, BaseTheme::ListRowSpec::Cover cover, const char* coverPath);
// Sync result block: icon, title, description lines and a secondary button. Returns its height.
int kaftSyncBlock(const GfxRenderer& r, const Rect& area, UIIcon icon, const char* title, const char* const* lines,
                  int lineCount, const char* buttonLabel, bool focused, Rect& button);

class KaftTheme : public BaseTheme {
 public:
  // Component drawing methods
  void drawSubHeader(const GfxRenderer& renderer, Rect rect, const char* label,
                     const char* rightLabel = nullptr) const override;
  void drawButtonHints(GfxRenderer& renderer, const char* btn1, const char* btn2, const char* btn3,
                       const char* btn4) const override;
  void drawSideButtonHints(const GfxRenderer& renderer, const char* topBtn, const char* bottomBtn) const override;
  bool showsFileIcons() const override { return true; }
  // Figma "Status Bar": one row of battery, clock, title, page numbers over a
  // chapter-segmented progress bar (KaftStatusBar.cpp).
  void drawStatusBar(GfxRenderer& renderer, const float bookProgress, const int currentPage, const int pageCount,
                     std::string title, const int paddingBottom = 0, const int textYOffset = 0,
                     const bool fillMargin = true, const bool isPageBookmarked = false,
                     const bool pageCountEstimated = false, const StatusBarExtras* extras = nullptr) const override;
  int statusBarReserve(bool textLane, int barPx) const override;
  int headerStatusRowStrip() const override;
  // Centre of the header status row, between the battery and the radios (KaftStatusBar.cpp).
  Rect statusLineSlot(const GfxRenderer& renderer) const override;
  int statusLineFont() const override;
  int navBarHeight(const GfxRenderer& renderer) const override;
  void drawHeaderStatusRow(const GfxRenderer& renderer, const freeink::ui::Rect& band) const override;
  // Figma "Header" (KaftHeader.cpp) and "List Item" (KaftList.cpp).
  void drawHeader(const GfxRenderer& renderer, Rect rect, const char* title, const char* subtitle = nullptr,
                  bool backButton = true) const override;
  void drawValueHeader(const GfxRenderer& renderer, Rect rect, const char* title, const char* value) const override;
  bool hasBreadcrumbBar() const override { return true; }
  int breadcrumbBarHeight(const GfxRenderer& renderer) const override;
  void drawBreadcrumbBar(const GfxRenderer& renderer, Rect rect, const char* root, const char* path,
                         BreadcrumbLayout& layout) const override;
  bool tabRootsHaveBack() const override { return true; }
  bool hasSegmentedHeader() const override { return true; }
  int segmentedHeaderHeight(const GfxRenderer& renderer) const override;
  int tallSegmentedHeaderHeight(const GfxRenderer& renderer) const override;
  void drawSegmentedHeader(const GfxRenderer& renderer, Rect rect, const SegmentedHeaderSpec& spec,
                           SegmentedHeaderLayout& layout) const override;
  bool drawSearchHeader(const GfxRenderer& renderer, Rect rect, const char* title, bool search,
                        Rect& searchHit) const override;
  bool drawAddHeader(const GfxRenderer& renderer, Rect rect, const char* title, Rect& addHit) const override;
  // Library home (KaftHeader.cpp, KaftLibrary.cpp): title row, bottom band, Reading shelf.
  bool hasLibraryHeader() const override { return true; }
  int libraryHeaderHeight(const GfxRenderer& renderer) const override;
  void drawLibraryHeader(const GfxRenderer& renderer, Rect rect, const char* title, bool divider,
                         navstrip::Place here, LibraryHeaderLayout& layout) const override;
  int segmentedFooterHeight(const GfxRenderer& renderer) const override;
  void drawSegmentedFooter(const GfxRenderer& renderer, Rect rect, const SegmentedHeaderSpec& spec,
                           SegmentedHeaderLayout& layout) const override;
  int readingShelfThumbHeight(const GfxRenderer& renderer) const override;
  void releaseReadingShelf() const override;
  void drawReadingShelf(GfxRenderer& renderer, Rect area, const ReadingShelfSpec& spec,
                        ReadingShelfLayout& layout) const override;
  int drawEmptyState(GfxRenderer& renderer, Rect area, EmptyIcon icon, const char* title, const char* body,
                     const char* lead = nullptr, int reserveBelow = 0) const override;
  bool hasRowList() const override { return true; }
  int rowListMinHeight(const GfxRenderer& renderer) const override;
  int rowListHeight(const GfxRenderer& renderer, const ListRowSpec& spec, int width) const override;
  int rowListHeadingHeight(const GfxRenderer& renderer) const override;
  int listCoverThumbHeight(const GfxRenderer& renderer) const override;
  // Figma "Library - grid" (KaftLibrary.cpp).
  bool hasBookGrid() const override { return true; }
  int bookGridPageSize(const GfxRenderer& renderer, const Rect& area) const override;
  Rect bookGridCell(const GfxRenderer& renderer, const Rect& area, int slot) const override;
  int bookGridThumbHeight(const GfxRenderer& renderer, const Rect& area) const override;
  void drawBookGridCell(const GfxRenderer& renderer, const Rect& cell, const ListRowSpec& spec,
                        bool highlight) const override;
  void drawRowListRow(const GfxRenderer& renderer, const Rect& row, const ListRowSpec& spec,
                      bool highlight) const override;
  void drawRowPager(const GfxRenderer& renderer, const Rect& rect, const char* text, bool prevEnabled,
                    bool nextEnabled) const override;
  void drawMenuTile(const GfxRenderer& renderer, const Rect& tile, UIIcon icon, const char* label,
                    bool highlight) const override;
  void drawButtonDevice(const GfxRenderer& renderer, const Rect& area) const override;
  void drawWideButton(const GfxRenderer& renderer, const Rect& rect, const char* label, bool pressed) const override;
  void drawStrongButton(const GfxRenderer& renderer, const Rect& rect, const char* label) const override;
  // Figma "Frontlight panel" (KaftControlCenter.cpp).
  bool hasControlCenter() const override { return true; }
  void layoutControlCenter(const GfxRenderer& renderer, const ControlCenterSpec& spec,
                           ControlCenterLayout& layout) const override;
  void drawControlCenter(GfxRenderer& renderer, const ControlCenterSpec& spec, const ControlCenterLayout& layout,
                         const ControlCenterState& state) const override;
  // Figma "Settings - option picker" (KaftOptionPicker.cpp).
  bool hasOptionPicker() const override { return true; }
  void layoutOptionPicker(const GfxRenderer& renderer, const OptionPickerSpec& spec,
                          OptionPickerLayout& layout) const override;
  void drawOptionPicker(const GfxRenderer& renderer, const OptionPickerSpec& spec, const OptionPickerLayout& layout) const override;
  // Figma "Keyboard" (KaftKeyboard.cpp).
  bool hasKeyboard() const override { return true; }
  // The field box, its clear button and the hint above the keys (KaftKeyboard.cpp).
  void drawTextField(const GfxRenderer& renderer, Rect rect, int textWidth, bool cursorMode = false,
                     int contentStartX = 0, int contentWidth = 0) const override;
  void drawTextFieldClear(const GfxRenderer& renderer, Rect button) const override;
  void drawKeyboardHint(const GfxRenderer& renderer, Rect band, const char* text) const override;
  void drawKeyboardBack(const GfxRenderer& renderer, Rect box) const override;
  int keyboardPanelHeight(const GfxRenderer& renderer, int rows) const override;
  void drawKeyboard(const GfxRenderer& renderer, const freeink::ui::Rect& panel, const KeyboardDrawSpec& spec,
                    freeink::ui::InteractionSink& interactions) const override;
  // Figma "Reader: hold a word" (KaftReaderMenu.cpp): toolbar tiles, teardrop handles, 30% overlay highlight.
  bool hasSelectionToolbar() const override { return true; }
  int selectionToolbarHeight(const GfxRenderer& renderer) const override;
  Rect selectionToolbarTile(const GfxRenderer& renderer, bool atTop, int index, int count) const override;
  void drawSelectionToolbar(const GfxRenderer& renderer, bool atTop, const SelectionTool* tools,
                            int count) const override;
  void drawSelectionTeardrop(const GfxRenderer& renderer, Rect rect, bool above, bool leftOfWord) const override;
  int selectionHandleSize(const GfxRenderer& renderer) const override;
  void drawSelectionFill(const GfxRenderer& renderer, Rect rect) const override;
};
