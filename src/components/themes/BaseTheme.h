#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "components/NavStrip.h"

class Bitmap;
class GfxRenderer;
struct RecentBook;
namespace freeink {
namespace ui {
struct HeaderProps;
struct Rect;
struct BitmapRef;
struct ListItem;
struct KeyboardLayout;
class InteractionSink;
}  // namespace ui
}  // namespace freeink

struct Rect {
  int x;
  int y;
  int width;
  int height;

  explicit Rect(int x = 0, int y = 0, int width = 0, int height = 0) : x(x), y(y), width(width), height(height) {}
};

struct ThemeMetrics {
  int batteryWidth;
  int batteryHeight;

  int topPadding;
  int batteryBarHeight;
  int headerHeight;
  int verticalSpacing;

  int previewPadding;
  int previewHeightPercent;

  int contentSidePadding;
  int listRowHeight;
  int listWithSubtitleRowHeight;
  // FreeInkUI list shape, consumed by uiThemeTokens() for screens rendered
  // through FreeInkApp: the theme supplies geometry and selection style, the
  // uiScale fonts supply the sizes. Plain data by design — the eventual
  // SD-card theme files will provide exactly these values.
  int listRowGap;          // vertical gap between rows
  int listRowRadius;       // row corner radius (RoundedRaff cards, Lyra pill)
  int listInset;           // horizontal inset of the whole list band
  int listSidePadding;     // text inset within a row
  int listSelectionStyle;  // 0=invert fill, 1=light pill, 2=underline, 3=triangle (fui::SelectionStyle order)
  int listScrollWidth;     // scroll indicator thickness
  int listScrollSide;      // 0 = right edge, 1 = left edge
  bool listTitleBold;      // bold row titles (RoundedRaff)
  // FreeInkUI header shape, same contract as the list fields above.
  int headerSidePadding;    // title text inset
  int headerUnderlineSize;  // bottom rule thickness (Lyra), 0 = none
  int headerTitleAlign;     // 0 = left, 1 = center, 2 = right (fui::TextAlign order)
  int headerBatterySide;    // 0 = right edge, 1 = left edge
  // Header status positioning is shared across built-in themes.
  // These legacy metrics no longer determine clock visibility or placement.
  bool headerShowsClock = true;
  // Ignored: the clock stays in the top-left corner until a user setting exists.
  bool headerClockCentered = false;
  int menuSpacing;

  int tabSpacing;
  int tabBarHeight;
  int coverGridTabBarHeight = 72;
  // Selected-tab pill fills its equal-width slot (legacy RoundedRaff tabs)
  // instead of shrinking to hug the label (legacy Lyra tabs).
  bool tabPillFullSlot = false;

  int scrollBarWidth;
  int scrollBarRightOffset;

  int homeTopPadding;
  bool homeContinueReadingInMenu;
  int homeMenuTopOffset;

  int buttonHintsHeight;
  int sideButtonHintsWidth;

  int progressBarHeight;
  int progressBarMarginTop;
  int statusBarHorizontalMargin;
  int statusBarVerticalMargin;
  int keyboardKeyHeight;
  int keyboardKeySpacing;
  bool keyboardCenteredText;
  int keyboardVerticalOffset;
  int keyboardTextFieldWidthPercent;
  int keyboardWidthPercent;

  float popupTopOffsetRatio;
  int popupMarginX;
  int popupMarginY;
  int popupFrameThickness;
  int popupCornerRadius;
  bool popupTextBold;
  bool popupTextInverted;
  int popupTextBaselineOffsetY;

  int optionPopupItemSpacing;
  int optionPopupInnerPadding;
  int optionPopupSelectionVPadding;
  int optionPopupDialogSideMargin;

  int textFieldHorizontalPadding;
  int textFieldNormalThickness;
  int textFieldCursorThickness;
  int textFieldLineEndOffset;

  // FreeInkUI control shape (the control center panel), same contract as the
  // list fields above: quick-setting tiles and slider step buttons, the
  // sheet's free-edge corners, and the capsule slider's corners (255 = full
  // stadium, i.e. radius = half the control height).
  int controlRadius;
  int sheetRadius;
  int capsuleRadius;

  // Smallest height, in logical px, of any tappable button or control; shared
  // sites raise their own size with UITheme::touchHeight(). 0 = no rule.
  int minTouchHeight = 0;
};

enum UIIcon {
  None = 0,
  Folder,
  Text,
  Image,
  Book,
  File,
  Recent,
  Settings,
  Transfer,
  Library,
  Plugins,
  Wifi,
  Hotspot,
  Bookmark,
  Usb,
  Blocks,
  WifiSignal100,  // Wi-Fi network rows: signal strength (full, two bars, one bar)
  WifiSignal66,
  WifiSignal33,
  Lock,  // trailing mark of an encrypted network
  Next,  // trailing right-pointing triangle
  Badge1,  // Button mapping: numbered badge of a row
  Badge2,
  Badge3,
  Badge4,
  RadioChecked,  // option rows of a full-screen choice list
  RadioUnchecked,
  SettingsFiles,  // Settings root rows (Kaft: secondary-gray icons)
  SettingsPlugins,
  SettingsSystem,
  SettingsDisplay,
  SettingsControls,
  SettingsLibrary,
  SettingsWifi,
  FileFolder,  // file browser rows (Kaft: secondary-gray icons per file kind)
  FileBook,
  FileImage,
  FileFont,
  FileOther,
  BookInSeries,  // Kaft: the indented "Book in series" row of Book details
  Globe,         // Kaft: the remote side of the sync result (other themes draw the book)
  NextTertiary,  // Kaft: the Next triangle in icon/tertiary, at the end of folder rows
  ClippingRow,   // Kaft: clippings list rows
  Device,        // Kaft: the local side of the sync result
  Cloud,         // OPDS rows (themes without a cloud draw the book)
  Speaker,       // Kaft: the audio settings
  Headphones,    // Kaft: the audio rows (other themes draw the book)
  Music,
  Podcast,
  Artist,
  Album,
  Playlist,
  Shuffle,
  Download,
  Playing,  // trailing: this item is the one that plays
  Done,     // trailing: played to the end
  Here      // Kaft: the entry of a list that holds the page being read
};

// Default theme implementation (Classic Theme)
// Additional themes can inherit from this and override methods as needed

namespace BaseMetrics {
constexpr ThemeMetrics values = {.batteryWidth = 15,
                                 .batteryHeight = 12,
                                 .topPadding = 5,
                                 .batteryBarHeight = 20,
                                 .headerHeight = 84,
                                 .verticalSpacing = 10,
                                 .previewPadding = 12,
                                 .previewHeightPercent = 30,
                                 .contentSidePadding = 20,
                                 .listRowHeight = 30,
                                 .listWithSubtitleRowHeight = 50,
                                 .listRowGap = 0,
                                 .listRowRadius = 0,
                                 .listInset = 0,
                                 .listSidePadding = 20,
                                 .listSelectionStyle = 0,  // invert fill
                                 .listScrollWidth = 4,
                                 .listScrollSide = 0,
                                 .listTitleBold = false,
                                 .headerSidePadding = 18,
                                 .headerUnderlineSize = 0,
                                 .headerTitleAlign = 1,  // centered
                                 .headerBatterySide = 0,
                                 // Corner clock: a centered clock would collide with the centered title.
                                 .headerClockCentered = false,
                                 .menuSpacing = 8,
                                 .tabSpacing = 10,
                                 .tabBarHeight = 50,
                                 .scrollBarWidth = 4,
                                 .scrollBarRightOffset = 5,
                                 .homeTopPadding = 40,
                                 .homeContinueReadingInMenu = false,
                                 .homeMenuTopOffset = 10,
                                 .buttonHintsHeight = 40,
                                 .sideButtonHintsWidth = 30,
                                 .progressBarHeight = 16,
                                 .progressBarMarginTop = 1,
                                 .statusBarHorizontalMargin = 5,
                                 .statusBarVerticalMargin = 19,
                                 .keyboardKeyHeight = 56,
                                 .keyboardKeySpacing = 0,
                                 .keyboardCenteredText = false,
                                 .keyboardVerticalOffset = -13,
                                 .keyboardTextFieldWidthPercent = 85,
                                 .keyboardWidthPercent = 94,
                                 .popupTopOffsetRatio = 0.075f,
                                 .popupMarginX = 15,
                                 .popupMarginY = 15,
                                 .popupFrameThickness = 2,
                                 .popupCornerRadius = 0,
                                 .popupTextBold = true,
                                 .popupTextInverted = true,
                                 .popupTextBaselineOffsetY = -2,
                                 .optionPopupItemSpacing = 6,
                                 .optionPopupInnerPadding = 16,
                                 .optionPopupSelectionVPadding = 4,
                                 .optionPopupDialogSideMargin = 20,
                                 .textFieldHorizontalPadding = 6,
                                 .textFieldNormalThickness = 1,
                                 .textFieldCursorThickness = 3,
                                 .textFieldLineEndOffset = 0,
                                 .controlRadius = 0,
                                 .sheetRadius = 0,
                                 .capsuleRadius = 0};
}

class BaseTheme {
 public:
  virtual ~BaseTheme() = default;

  // Component drawing methods
  static void setCheckboxRow(freeink::ui::ListItem& item, bool checked);
  static void drawCoverPlaceholder(const GfxRenderer& renderer, Rect rect);
  // Draws a pre-dithered cover thumb 1:1, centered and clipped to fill the
  // slot. Rescaling a dithered bitmap aliases badly, so overflow is cropped.
  static bool drawCoverThumbFill(const GfxRenderer& renderer, const Bitmap& bitmap, Rect slot, int xOffset = 0);
  static constexpr int PROGRESS_LABEL_GAP = 15;
  static void drawProgressBar(const GfxRenderer& renderer, Rect rect, size_t current, size_t total);
  void drawBatteryLeft(const GfxRenderer& renderer, Rect rect,
                       bool showPercentage = true) const;  // Left aligned (reader mode)
  virtual void drawButtonHints(GfxRenderer& renderer, const char* btn1, const char* btn2, const char* btn3,
                               const char* btn4) const;
  // The hint row is a picture of four front buttons under the screen. Touch
  // boards drive the UI by tapping, and boards with only a side rocker never had
  // that row, so on both the labels name controls the user cannot see. Every
  // theme's drawButtonHints() returns early on this, and UITheme::getMetrics()
  // reclaims the reserved strip.
  static bool buttonHintsHidden();
  // Shared by every theme's drawButtonHints(): centres a hint label in its box,
  // wrapping to two lines rather than overflowing when it's too wide to fit.
  static void drawHintLabel(const GfxRenderer& renderer, int fontId, const char* label, int x, int boxWidth, int boxTop,
                            int boxHeight);
  virtual void drawSideButtonHints(const GfxRenderer& renderer, const char* topBtn, const char* bottomBtn) const;
  // Also draws the wall clock opposite the battery when the user enabled
  // SETTINGS.clockShowInHeader and an RTC is present. On touch boards a
  // tappable back button leads the band (see HeaderBackTapTarget); root
  // screens that own their stack bottom pass backButton = false.
  virtual void drawHeader(const GfxRenderer& renderer, Rect rect, const char* title, const char* subtitle = nullptr,
                          bool backButton = true) const;
  // A header with a secondary value at the right of the title row.
  virtual void drawValueHeader(const GfxRenderer& renderer, Rect rect, const char* title, const char* value) const {
    drawHeader(renderer, rect, title, value);
  }
  // Fill the battery/clock status chrome (settings + theme metrics) into
  // header props, so FUI-native screens drawing their own interactive header
  // carry the same band as drawHeader. Status text is styled with the
  // FONT_LABEL slot (bound to the fixed small font by makeUiTarget and
  // drawHeader). The label strings point at internal static buffers refreshed
  // per call (headers draw on the single render task).
  static void applyHeaderStatus(const GfxRenderer& renderer, freeink::ui::HeaderProps& props);
  // The header band every screen draws in: the caller's full-width rect inset
  // by the board's side insets, its top edge lowered by the board's
  // headerOffsetY (bottom edge fixed, so content below keeps its boundary).
  // Sets props.bleed so the band's fill and rule still span `rect`, and widens
  // the status line's edge inset to clear rounded corners. Call after
  // applyHeaderStatus.
  static freeink::ui::Rect headerBand(const GfxRenderer& renderer, freeink::ui::Rect rect,
                                      freeink::ui::HeaderProps& props);
  // Shared clock/battery positioning copied from Lyra (all themes),
  // without changing the header or content height.
  static constexpr int HEADER_STATUS_TOP = 10;
  static constexpr int HEADER_STATUS_HEIGHT = 20;
  static constexpr int HEADER_STATUS_EDGE_INSET = 22;
  static int headerStatusInset();
  virtual void drawSubHeader(const GfxRenderer& renderer, Rect rect, const char* label,
                             const char* rightLabel = nullptr) const;
  static void drawSelectionHandle(const GfxRenderer& renderer, Rect rect, bool left);
  static void drawSelectionActions(const GfxRenderer& renderer, Rect rect, int count = 3, int firstAction = 0);
  // Designed selection chrome (Kaft, ClipSelectionActivity and the link chooser): a toolbar of tiles in a
  // bar at the bottom or top of the screen, teardrop handles, and a flat highlight. A theme without it
  // keeps the pop-up above.
  enum class SelectionIcon : uint8_t { None, Lookup, Clip, Bookmark, Previous, Next };
  struct SelectionTool {
    const char* label;
    SelectionIcon icon;
    bool enabled;
  };
  virtual bool hasSelectionToolbar() const { return false; }
  virtual int selectionToolbarHeight(const GfxRenderer&) const { return 0; }
  virtual Rect selectionToolbarTile(const GfxRenderer&, bool /*atTop*/, int /*index*/, int /*count*/) const {
    return Rect{};
  }
  virtual void drawSelectionToolbar(const GfxRenderer&, bool /*atTop*/, const SelectionTool* /*tools*/,
                                    int /*count*/) const {}
  // `above`: the handle sits above-left or above-right of the word it marks (the start), else below.
  // `leftOfWord`: it sits at the word's left edge, else at its right edge.
  virtual void drawSelectionTeardrop(const GfxRenderer&, Rect /*rect*/, bool /*above*/, bool /*leftOfWord*/) const {}
  virtual int selectionHandleSize(const GfxRenderer&) const { return 0; }
  // Highlight over a run of words. Gray frames darken the paper by the design's 30% overlay.
  virtual void drawSelectionFill(const GfxRenderer& renderer, Rect rect) const;
  virtual Rect drawPopup(const GfxRenderer& renderer, const char* message) const;
  // Reader-only status bar data: chapter starts (per mille of the book) cut
  // the book progress bar into segments; a book page count replaces the
  // chapter one when the Page Numbers setting asks for it.
  struct StatusBarExtras {
    const std::vector<uint16_t>* chapterMarks = nullptr;
    int bookPage = 0;
    int bookPageCount = 0;  // 0 = unknown
    bool battery = true;  // false: left out, whatever the setting says
  };
  virtual void drawStatusBar(GfxRenderer& renderer, const float bookProgress, const int currentPage,
                             const int pageCount, std::string title, const int paddingBottom = 0,
                             const int textYOffset = 0, const bool fillMargin = true,
                             const bool isPageBookmarked = false, const bool pageCountEstimated = false,
                             const StatusBarExtras* extras = nullptr) const;
  // Height the reader's status bar takes: a text row, a progress bar of
  // `barPx` (0 = none), or both.
  virtual int statusBarReserve(bool textLane, int barPx) const;
  // The reader status bar's bookmark glyph (BOOKMARK_ICON_W x BOOKMARK_ICON_H), black on white.
  static constexpr int BOOKMARK_ICON_W = 16;
  static constexpr int BOOKMARK_ICON_H = 14;
  static void drawBookmarkStatusIcon(const GfxRenderer& renderer, int x, int y);
  // Themes that draw their own status row at the top of a header band return
  // its strip height here; applyHeaderStatus then leaves battery and clock to
  // drawHeaderStatusRow, which every header calls after drawing the band.
  virtual int headerStatusRowStrip() const { return 0; }
  // Status line (components/StatusLine.h): the strip in the header status row where a short
  // message replaces the clock, and its font. An empty rect: the theme has none (pill fallback).
  virtual Rect statusLineSlot(const GfxRenderer&) const { return Rect{}; }
  virtual int statusLineFont() const { return 0; }
  // Logical pixels of the bottom tab bar (NavTabBar), 0 = the theme has none.
  virtual int navBarHeight(const GfxRenderer&) const { return 0; }
  virtual void drawHeaderStatusRow(const GfxRenderer&, const freeink::ui::Rect&) const {}

  // Designed frontlight panel ("control center"). A theme that returns true
  // from hasControlCenter() lays out and draws the whole panel itself;
  // QuickSettings runs the actions. Other themes keep the generic FreeInkUI sheet.
  // Tiles left to right; Bluetooth is last and optional. CC_TILES is the count.
  enum ControlCenterTile {
    CC_TILE_WIFI,
    CC_TILE_INVERTED,
    CC_TILE_BLUETOOTH,
    CC_TILES
  };
  struct ControlCenterSpec {
    int top = -1;             // where it starts, -1 = under the icon strip
    bool brightness = false;  // brightness row
    bool warmth = false;      // warmth row, below brightness
    bool lamp = false;        // lamp button after the brightness row
    int tileCount = 0;        // 0 = no quick tiles
    bool tileTap[CC_TILES] = {};   // false = shows its state but takes no tap
  };
  struct ControlCenterLayout {
    int bottom = 0;  // first y below the panel
    Rect minus[2], track[2], plus[2], toggle[2];
    Rect tile[CC_TILES];
  };
  struct ControlCenterState {
    int percent[2] = {0, 0};
    bool toggleOn[2] = {false, false};
    bool autoWarmth = false;  // the warmth row follows the schedule: shown disabled, takes no input
    bool tileOn[CC_TILES] = {};
  };
  virtual bool hasControlCenter() const { return false; }
  virtual void layoutControlCenter(const GfxRenderer&, const ControlCenterSpec&, ControlCenterLayout&) const {}
  virtual void drawControlCenter(GfxRenderer&, const ControlCenterSpec&, const ControlCenterLayout&,
                                 const ControlCenterState&) const {}
  // Designed option picker (bottom sheet). A theme that returns true from
  // hasOptionPicker() lays out and draws the sheet; OptionPopup keeps the
  // input, scrolling and hit registration. Other themes keep fui::optionDialog.
  static constexpr int OPTION_PICKER_MAX_ROWS = 16;
  struct OptionPickerSpec {
    const char* title = nullptr;     // semibold, centred
    const char* subtitle = nullptr;  // gray, under the title
    const char* message = nullptr;   // wrapped body
    const std::string* options = nullptr;
    int optionCount = 0;
    int first = 0;     // first visible option (draw only)
    int current = -1;  // the current value, drawn as the dark pill
    int cursor = -1;   // focused option, drawn as an outline (-1 = none)
  };
  struct OptionPickerLayout {
    Rect sheet;
    Rect option[OPTION_PICKER_MAX_ROWS];
    int visible = 0;
  };
  virtual bool hasOptionPicker() const { return false; }
  virtual void layoutOptionPicker(const GfxRenderer&, const OptionPickerSpec&, OptionPickerLayout&) const {}
  virtual void drawOptionPicker(const GfxRenderer&, const OptionPickerSpec&, const OptionPickerLayout&) const {}
  // The voice and landscape keys. They sit in their own row above the keys, or in
  // `toolArea` when the caller gives one (landscape, where a row more does not fit).
  enum class KeyboardToolIcon : uint8_t { Microphone, Landscape, Portrait };
  struct KeyboardTool {
    int16_t value = 0;
    KeyboardToolIcon icon = KeyboardToolIcon::Microphone;
    bool on = false;  // drawn as ink
  };

  // Designed keyboard entry. A theme that returns true from hasKeyboard() draws
  // the key panel, the long-press variant row and their touch hits; the activity
  // keeps the layouts, selection and routing. Other themes keep fui::keyboard.
  // Columns come from the layout: insetUnits and widthUnits count columns.
  struct KeyboardDrawSpec {
    const freeink::ui::KeyboardLayout* layout = nullptr;
    // Variant row drawn above the panel, or null when closed.
    const freeink::ui::KeyboardLayout* accent = nullptr;
    uint16_t keyAction = 0;
    uint16_t inputMask = 0;
    int16_t selectedIndex = -1;        // button focus over the main keys (flat index)
    int16_t accentSelectedIndex = -1;  // button focus over the variant keys
    bool hasInkValue = false;          // main key drawn as ink while the variant row is open
    int16_t inkValue = 0;
    bool mainTouchable = true;  // false while the variant row owns the touches
    bool shiftActive = false;   // shift key shows its active border
    bool modeActive = false;    // mode key shows its active border
    // Main key drawn pressed (tap feedback) until the clear frame; INT16_MIN = none.
    int16_t flashValue = INT16_MIN;
    const KeyboardTool* tools = nullptr;
    uint8_t toolCount = 0;
    Rect toolArea;  // empty: the row above the keys
    const char* okLabel = nullptr;
    const char* modeLabel = nullptr;
    const char* langLabel = nullptr;
    int bottomHitOverflow = 0;  // extra hit height under the last row
    // Typing: draw only these main keys, over the panel already on the screen, and leave the hits alone.
    static constexpr int REDRAW_MAX = 2;
    bool onlyRedraw = false;
    int16_t redraw[REDRAW_MAX] = {INT16_MIN, INT16_MIN};
  };
  virtual bool hasKeyboard() const { return false; }
  virtual int keyboardPanelHeight(const GfxRenderer&, int /*rows*/) const { return 0; }
  virtual void drawKeyboard(const GfxRenderer&, const freeink::ui::Rect& /*panel*/, const KeyboardDrawSpec&,
                            freeink::ui::InteractionSink& /*interactions*/) const {}
  // Designed bar for a folder path ("Root > a > b"), at the bottom of the file
  // browser. A theme that returns true from hasBreadcrumbBar() draws it in a
  // band breadcrumbBarHeight() tall; the header then shows only the folder's name.
  // `path` is "/" or "/a/b". drawBreadcrumbBar fills `layout` with what it drew:
  // a tap on piece i means "keep the first depth[i] folders of the path".
  static constexpr int BREADCRUMB_MAX_PIECES = 8;
  struct BreadcrumbLayout {
    int count = 0;
    Rect rect[BREADCRUMB_MAX_PIECES];
    int depth[BREADCRUMB_MAX_PIECES] = {};
  };
  virtual bool hasBreadcrumbBar() const { return false; }
  virtual int breadcrumbBarHeight(const GfxRenderer&) const { return 0; }
  virtual void drawBreadcrumbBar(const GfxRenderer&, Rect, const char* /*root*/, const char* /*path*/,
                                 BreadcrumbLayout& layout) const {
    layout.count = 0;
  }
  // false = root screens of the tab bar draw no back button in the header.
  virtual bool tabRootsHaveBack() const { return true; }
  // Designed header with up to two action icons and a segmented filter row
  // (Library). A theme that returns true from hasSegmentedHeader() draws the
  // whole band, `segmentedHeaderHeight` tall, and fills `layout` with the hit
  // rects it drew; the activity hit-tests and acts. Rects are empty when absent.
  static constexpr int SEGMENTED_HEADER_MAX = 4;
  struct SegmentedHeaderSpec {
    const char* title = nullptr;
    const char* const* labels = nullptr;
    int count = 0;
    int selected = -1;
    int focused = -1;  // button cursor, -1 = none
    bool refresh = false;
    bool search = false;
    bool online = false;  // online catalogs (OPDS)
    bool back = false;
    bool tall = false;  // header: a higher control (Book details)
  };
  struct SegmentedHeaderLayout {
    Rect refresh;
    Rect search;
    Rect online;
    Rect segment[SEGMENTED_HEADER_MAX];
    int count = 0;
  };
  virtual bool hasSegmentedHeader() const { return false; }
  // Header height with a `tall` segmented control (SegmentedHeaderSpec::tall).
  virtual int tallSegmentedHeaderHeight(const GfxRenderer& r) const { return segmentedHeaderHeight(r); }
  virtual int segmentedHeaderHeight(const GfxRenderer&) const { return 0; }
  virtual void drawSegmentedHeader(const GfxRenderer&, Rect, const SegmentedHeaderSpec&,
                                   SegmentedHeaderLayout& layout) const {
    layout = SegmentedHeaderLayout();
  }
  // Designed header with an optional search box at the right of the title row
  // (catalog screens). Returns false when the theme has none; the caller then
  // draws the generic header. `searchHit` is the box to hit-test.
  virtual bool drawSearchHeader(const GfxRenderer&, Rect, const char* /*title*/, bool /*search*/,
                                Rect& /*searchHit*/) const {
    return false;
  }
  // Designed header with a "+" box at the right of the title row (OPDS servers). Returns false when
  // the theme has none; the caller then keeps its own "add" row. `addHit` is the box to hit-test.
  virtual bool drawAddHeader(const GfxRenderer&, Rect, const char* /*title*/, Rect& /*addHit*/) const {
    return false;
  }
  // The book list, the audio screen, the wiki and Tools (Kaft): a top row with the icon strip, a
  // segmented control in a band at the bottom where the tab bar sits, and a Reading shelf above that band. The activity
  // hit-tests the rects these hooks fill in.
  struct LibraryHeaderLayout {
    Rect place[navstrip::COUNT];  // by navstrip::Place; empty for a part this build leaves out
    // The place a tap at a point goes to; false when there is none.
    bool placeAt(const int x, const int y, navstrip::Place& hit) const {
      for (int i = 0; i < navstrip::COUNT; ++i) {
        const Rect& r = place[i];
        if (r.width <= 0 || x < r.x || x >= r.x + r.width || y < r.y || y >= r.y + r.height) continue;
        hit = static_cast<navstrip::Place>(i);
        return true;
      }
      return false;
    }
  };
  virtual bool hasLibraryHeader() const { return false; }
  // From metrics.topPadding, like metrics.headerHeight.
  virtual int libraryHeaderHeight(const GfxRenderer&) const { return 0; }
  // `title` may be null and is left out where it does not fit. `divider`: the line under the title row (the lists have
  // it, Reading not). `here` is the strip icon of this screen.
  virtual void drawLibraryHeader(const GfxRenderer&, Rect, const char* /*title*/, bool /*divider*/,
                                 navstrip::Place /*here*/, LibraryHeaderLayout& layout) const {
    layout = LibraryHeaderLayout();
  }
  // Height of the bottom band drawSegmentedFooter fills (the SegmentedHeaderSpec
  // title is ignored; labels, count, selected and focused are used).
  virtual int segmentedFooterHeight(const GfxRenderer&) const { return 0; }
  virtual void drawSegmentedFooter(const GfxRenderer&, Rect, const SegmentedHeaderSpec&,
                                   SegmentedHeaderLayout& layout) const {
    layout = SegmentedHeaderLayout();
  }
  // The Reading shelf: the front book's cover with up to two covers peeking out
  // behind it, its progress bar and a text block, or an empty-state message.
  struct ReadingShelfSpec {
    enum class Mode : uint8_t { Stack, NothingReading, Welcome };
    Mode mode = Mode::Stack;
    const RecentBook* front = nullptr;
    // Neighbours in the carousel, nearest first, drawn faded behind the front:
    // later books peek out on the right, earlier ones on the left.
    const RecentBook* right[2] = {};
    int rightCount = 0;
    const RecentBook* left[2] = {};
    int leftCount = 0;
    int progress = -1;                    // front book percent, -1 unknown
    const char* progressText = nullptr;   // caption under the author, or null
  };
  struct ReadingShelfLayout {
    Rect open;     // the whole shelf: a tap opens the front book...
    Rect front;    // ...unless it lands left or right of this front cover
    Rect addLine;  // Welcome mode: "Tap [+] to start adding books"
  };
  // Cover thumb height (logical px) the shelf draws; the Library makes thumbs of this size.
  virtual int readingShelfThumbHeight(const GfxRenderer&) const { return 0; }
  // Drops what the shelf keeps in memory, for when cover files may have changed.
  virtual void releaseReadingShelf() const {}
  virtual void drawReadingShelf(GfxRenderer&, Rect /*area*/, const ReadingShelfSpec&,
                                ReadingShelfLayout& layout) const {
    layout = ReadingShelfLayout();
  }
  // An empty Library tab or a message screen (error, result, empty): a 96 px icon, a title and one line
  // of help (body may be null), centred in `area`. SdCard and later are for message screens; see
  // components/StatusMessage.h. None is "no icon" and only drawStatusMessage looks at it.
  enum class EmptyIcon : uint8_t {
    Unread,
    Finished,
    Book,
    File,
    SdCard,
    Image,
    Error,       // x in a circle
    Wifi,
    WifiFailed,  // wifi fan in a diamond with a gap
    Lock,
    Sync,        // two arrows
    Cloud,
    List,
    Plugins,     // 2x2 grid
    Settings,    // gear
    CrossPoint,  // the CrossPoint sync logo
    Usb,
    Music,
    Podcast,
    None
  };
  // `lead` is an optional line between the title and the body (15 px, primary ink); `reserveBelow`
  // keeps that much space free under the text inside the centred block (a progress bar). Returns the
  // y under the text.
  virtual int drawEmptyState(GfxRenderer&, Rect /*area*/, EmptyIcon, const char* /*title*/, const char* /*body*/,
                             const char* /*lead*/ = nullptr, int /*reserveBelow*/ = 0) const {
    return 0;
  }
  // Designed list rows. A theme that returns true from hasRowList() sizes and
  // draws each row (full width, divider included); UiListActivity keeps the
  // viewport and hit rects.
  struct ListRowSpec {
    const char* title = nullptr;
    const char* description = nullptr;  // wraps to two lines
    const char* value = nullptr;        // right aligned, e.g. a file extension
    UIIcon icon = UIIcon::None;
    const char* heading = nullptr;      // section label above the row
    uint8_t descriptionLines = 2;       // wrap limit; 1 truncates instead
    UIIcon trailingIcon = UIIcon::None;  // right edge, before the value (e.g. a lock)
    bool valueMedium = false;            // value in Figma label/medium (UI_VALUE_FONT_ID)
    bool divider = true;                 // the line under the row (the last row of a list may drop it)
    bool muted = false;                  // title and value in the secondary gray (a fixed, locked row)
    bool toggle = false;                 // an on/off switch at the right edge
    bool toggleOn = false;
    bool child = false;                  // belongs to a row above: indented, in regular weight
    UIIcon mark = UIIcon::None;          // left of the title, in the icon's place
    bool markColumn = false;             // a row of this list can have a mark
    // Book cover in place of the icon (lists of books). Art draws the thumb at
    // coverPath; Pending (still being made) and Missing get placeholders.
    enum class Cover : uint8_t { None, Pending, Missing, Art };
    Cover cover = Cover::None;
    const char* coverPath = nullptr;
    bool squareCover = false;  // audio: the art is square
  };
  // Height to make list cover thumbs at (as readingShelfThumbHeight); 0 = no covers.
  virtual int listCoverThumbHeight(const GfxRenderer&) const { return 0; }
  // Book grid (the Library's grid view): books per page in `area` (0 = no
  // grid), the cell of page slot `slot`, the thumb height its covers need,
  // and one cell (ListRowSpec title, description = author, cover).
  virtual bool hasBookGrid() const { return false; }
  virtual int bookGridPageSize(const GfxRenderer&, const Rect& /*area*/) const { return 0; }
  virtual Rect bookGridCell(const GfxRenderer&, const Rect& /*area*/, int /*slot*/) const { return Rect(); }
  virtual int bookGridThumbHeight(const GfxRenderer&, const Rect& /*area*/) const { return 0; }
  virtual void drawBookGridCell(const GfxRenderer&, const Rect& /*cell*/, const ListRowSpec&, bool /*highlight*/) const {}
  virtual bool hasRowList() const { return false; }
  virtual int rowListMinHeight(const GfxRenderer&) const { return 0; }
  virtual int rowListHeight(const GfxRenderer&, const ListRowSpec&, int /*width*/) const { return 0; }
  // Height of the heading band that rowListHeight adds when `heading` is set.
  virtual int rowListHeadingHeight(const GfxRenderer&) const { return 0; }
  // `highlight` paints the focus plate. `row` includes the heading band, if any.
  virtual void drawRowListRow(const GfxRenderer&, const Rect& /*row*/, const ListRowSpec&, bool /*highlight*/) const {}
  // A menu tile, as in the reader menu: the icon over the label.
  // `highlight` draws the button cursor round it.
  virtual void drawMenuTile(const GfxRenderer&, const Rect& /*tile*/, UIIcon, const char* /*label*/,
                            bool /*highlight*/) const {}
  // Button mapping: the device drawing with its numbered badges, centred in `area`.
  // Bottom pager of a paged full-screen list: chevrons and "Page x of y".
  virtual void drawRowPager(const GfxRenderer&, const Rect& /*rect*/, const char* /*text*/, bool /*prevEnabled*/,
                            bool /*nextEnabled*/) const {}
  virtual void drawButtonDevice(const GfxRenderer&, const Rect& /*area*/) const {}
  // A full-width action button under a list (e.g. System > Check for updates).
  virtual void drawWideButton(const GfxRenderer& renderer, const Rect& rect, const char* label, bool pressed) const;
  // The solid (fill/strong) button of a message screen's bottom band; Base draws the wide button.
  virtual void drawStrongButton(const GfxRenderer& renderer, const Rect& rect, const char* label) const {
    drawWideButton(renderer, rect, label, false);
  }
  static void drawHelpText(const GfxRenderer& renderer, Rect rect, const char* label);
  virtual void drawTextField(const GfxRenderer& renderer, Rect rect, const int textWidth, bool cursorMode = false,
                             int contentStartX = 0, int contentWidth = 0) const;
  // Keyboard screen (Kaft): the clear button's plate and icon in `button`, and the hint in the band above the keys.
  virtual void drawTextFieldClear(const GfxRenderer&, Rect /*button*/) const {}
  virtual void drawKeyboardHint(const GfxRenderer&, Rect /*band*/, const char* /*text*/) const {}
  // Landscape keyboard, which has no header: the back arrow in `box`, recorded as the Back tap target.
  virtual void drawKeyboardBack(const GfxRenderer&, Rect /*box*/) const {}
  virtual bool showsFileIcons() const { return false; }

  static constexpr int batteryPercentSpacing = 4;
};
