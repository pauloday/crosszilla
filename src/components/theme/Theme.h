#pragma once

#include <BoardConfig.h>

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "components/NavStrip.h"
#include "components/RadioUse.h"
#include "components/theme/Shade.h"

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
  int topPadding;
  int headerHeight;
  int verticalSpacing;

  int contentSidePadding;
  int listRowHeight;
  // FreeInkUI list shape, consumed by uiThemeTokens() for screens rendered
  // through FreeInkApp: the theme supplies geometry and selection style, the
  // uiScale fonts supply the sizes.
  int listRowGap;          // vertical gap between rows
  int listRowRadius;       // row corner radius
  int listInset;           // horizontal inset of the whole list band
  int listSidePadding;     // text inset within a row
  int listSelectionStyle;  // 0=invert fill, 1=light pill, 2=underline, 3=triangle (fui::SelectionStyle order)
  int listScrollWidth;     // scroll indicator thickness
  int listScrollSide;      // 0 = right edge, 1 = left edge
  bool listTitleBold;      // bold row titles
  // FreeInkUI header shape, same contract as the list fields above.
  int headerSidePadding;    // title text inset
  int headerUnderlineSize;  // bottom rule thickness, 0 = none
  int headerTitleAlign;     // 0 = left, 1 = center, 2 = right (fui::TextAlign order)
  int menuSpacing;
  int tabBarHeight;

  int progressBarHeight;
  int statusBarVerticalMargin;
  int keyboardKeyHeight;
  int keyboardKeySpacing;
  int keyboardVerticalOffset;
  int popupFrameThickness;
  int popupCornerRadius;

  int optionPopupItemSpacing;
  int optionPopupInnerPadding;
  int optionPopupSelectionVPadding;
  int optionPopupDialogSideMargin;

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
  Transfer,
  Library,
  Wifi,
  Hotspot,
  Bookmark,
  Usb,
  WifiSignal100,  // Wi-Fi network rows: signal strength (full, two bars, one bar)
  WifiSignal66,
  WifiSignal33,
  Lock,    // trailing mark of an encrypted network
  Next,    // trailing right-pointing triangle
  Badge1,  // Button mapping: numbered badge of a row
  Badge2,
  Badge3,
  Badge4,
  RadioChecked,  // option rows of a full-screen choice list
  RadioUnchecked,
  SettingsPlugins,
  SettingsSystem,
  SettingsDisplay,
  SettingsControls,
  SettingsLibrary,
  SettingsWifi,
  FileFolder,  // file browser rows (secondary-gray icons per file kind)
  FileBook,
  FileImage,
  FileFont,
  FileOther,
  BookInSeries,  // the indented "Book in series" row of Book details
  Globe,         // the remote side of the sync result
  NextTertiary,  // the Next triangle in icon/tertiary, at the end of folder rows
  ClippingRow,   // clippings list rows
  Device,        // the local side of the sync result
  Cloud,         // OPDS rows
  Speaker,       // the audio settings
  Headphones,    // the audio rows
  Music,
  Podcast,
  Artist,
  Album,
  Playlist,
  Shuffle,
  Download,
  Playing,  // trailing: this item is the one that plays
  Done,     // trailing: played to the end
  Here      // the entry of a list that holds the page being read
};

namespace themeMetrics {
// Every tappable button or control is at least 40 design px tall (80 physical
// px, 53 logical): the same size as D(40) in MaskIcon.h on a 1.5x panel.
constexpr int MIN_TOUCH_HEIGHT = 53;
constexpr ThemeMetrics values = {  // Shared anchor for every header band; roomy enough that the strip clears the edge.
    .topPadding = 10,
    // Icon strip 57 + header 49 design px (title row 40, 4 above and below, divider 1), less
    // topPadding.
    .headerHeight = 131,
    .verticalSpacing = 16,
    .contentSidePadding = 20,
    .listRowHeight = 40,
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
    .menuSpacing = 8,
    .tabBarHeight = 48,
    .progressBarHeight = 16,
    .statusBarVerticalMargin = 35,  // status row + gap: room for a title shown over a bar-only status bar
    .keyboardKeyHeight = 56,
    .keyboardKeySpacing = 0,
    .keyboardVerticalOffset = -7,
    .popupFrameThickness = 2,
    .popupCornerRadius = 6,
    .optionPopupItemSpacing = 8,
    .optionPopupInnerPadding = 20,
    .optionPopupSelectionVPadding = 12,
    .optionPopupDialogSideMargin = 20,
    .controlRadius = 6,
    .sheetRadius = 6,
    .capsuleRadius = 6,
    .minTouchHeight = MIN_TOUCH_HEIGHT};
}  // namespace themeMetrics

class Theme {
 public:
  // Component drawing methods
  static void setCheckboxRow(freeink::ui::ListItem& item, bool checked);
  static void drawCoverPlaceholder(const GfxRenderer& renderer, Rect rect);
  static constexpr int PROGRESS_LABEL_GAP = 15;
  static void drawProgressBar(const GfxRenderer& renderer, Rect rect, size_t current, size_t total);
  // A tappable back button leads the band (see HeaderBackTapTarget); root
  // screens that own their stack bottom pass backButton = false.
  void drawHeader(const GfxRenderer& renderer, Rect rect, const char* title, const char* subtitle = nullptr,
                  bool backButton = true, bool battery = false) const;
  // A header with a secondary value at the right of the title row.
  void drawValueHeader(const GfxRenderer& renderer, Rect rect, const char* title, const char* value) const;
  // Top of the status row, on every screen.
  static constexpr int HEADER_STATUS_TOP = 10;
  void drawSubHeader(const GfxRenderer& renderer, Rect rect, const char* label, const char* rightLabel = nullptr) const;
  // Selection chrome (ClipSelectionActivity and the link chooser): a toolbar of tiles in a
  // bar at the bottom or top of the screen, teardrop handles, and a flat highlight.
  enum class SelectionIcon : uint8_t { None, Lookup, Clip, Bookmark, Previous, Next };
  struct SelectionTool {
    const char* label;
    SelectionIcon icon;
    bool enabled;
  };
  int selectionToolbarHeight(const GfxRenderer& renderer) const;
  Rect selectionToolbarTile(const GfxRenderer& renderer, bool atTop, int index, int count) const;
  void drawSelectionToolbar(const GfxRenderer& renderer, bool atTop, const SelectionTool* tools, int count) const;
  // `above`: the handle sits above-left or above-right of the word it marks (the start), else below.
  // `leftOfWord`: it sits at the word's left edge, else at its right edge.
  void drawSelectionTeardrop(const GfxRenderer& renderer, Rect rect, bool above, bool leftOfWord) const;
  int selectionHandleSize(const GfxRenderer& renderer) const;
  // Highlight over a run of words. Gray frames darken the paper by the design's 30% overlay.
  void drawSelectionFill(const GfxRenderer& renderer, Rect rect) const;
  // Reader-only status bar data: chapter starts (per mille of the book) cut
  // the book progress bar into segments; a book page count replaces the
  // chapter one when the Page Numbers setting asks for it.
  struct StatusBarExtras {
    const std::vector<uint16_t>* chapterMarks = nullptr;
    int bookPage = 0;
    int bookPageCount = 0;  // 0 = unknown
  };
  // The status bar at the foot of the book's menu, an info line above the title. A long
  // title takes more lines. Returns the height; without `draw` it only measures.
  int menuStatusBar(const GfxRenderer& renderer, float bookProgress, int currentPage, int pageCount,
                    const std::string& title, bool pageCountEstimated, const StatusBarExtras& extras, bool draw) const;
  // Height the reader's status bar takes: a text row, a progress bar of
  // `barPx` (0 = none), or both.
  int statusBarReserve(bool textLane, int barPx) const;
  // Status line (components/StatusLine.h): the strip in the header status row where a short
  // message replaces the clock, and its font.
  Rect statusLineSlot(const GfxRenderer& renderer) const;
  int statusLineFont() const;
  void drawHeaderStatusRow(const GfxRenderer& renderer) const;

  // The battery, light switches and sliders, and quick tiles ("control center"); QuickSettings runs the actions.
  // Tiles left to right. CC_TILES is the count.
  enum ControlCenterTile {
    CC_TILE_INVERTED,
    CC_TILES
  };
  struct ControlCenterSpec {
    int top = -1;             // where it starts, -1 = under the icon strip
    bool switches = false;    // row with the bulb, the two lights and the battery
    bool slider[2] = {};      // of the cool and the warm light; linked, the first is for both
    bool radio = false;       // line with what uses the radio now
    int tileCount = 0;        // 0 = no quick tiles
  };
  struct ControlCenterLayout {
    int bottom = 0;  // first y below the panel
    Rect bulb, toggle[2], link, battery;  // the link lies between the two lights
    Rect minus[2], track[2], plus[2];
    Rect radio, radioOff;  // the line, and the X in it
    Rect tile[CC_TILES];
  };
  struct ControlCenterState {
    int percent[2] = {0, 0};
    bool on[2] = {false, false};
    bool linked = false;
    radiouse::Use radio;
    bool tileOn[CC_TILES] = {};
  };
  void layoutControlCenter(const GfxRenderer& renderer, const ControlCenterSpec& spec,
                           ControlCenterLayout& layout) const;
  void drawControlCenter(GfxRenderer& renderer, const ControlCenterSpec& spec, const ControlCenterLayout& layout,
                         const ControlCenterState& state) const;
  // Option picker (bottom sheet): the theme lays out and draws the sheet;
  // OptionPopup keeps the input, scrolling and hit registration.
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
  void layoutOptionPicker(const GfxRenderer& renderer, const OptionPickerSpec& spec, OptionPickerLayout& layout) const;
  void drawOptionPicker(const GfxRenderer& renderer, const OptionPickerSpec& spec,
                        const OptionPickerLayout& layout) const;
  // The voice and landscape keys. They sit in their own row above the keys, or in
  // `toolArea` when the caller gives one (landscape, where a row more does not fit).
  enum class KeyboardToolIcon : uint8_t { Microphone, Landscape, Portrait };
  struct KeyboardTool {
    int16_t value = 0;
    KeyboardToolIcon icon = KeyboardToolIcon::Microphone;
    bool on = false;  // drawn as ink
  };

  // Keyboard entry: the theme draws the key panel, the long-press variant row
  // and their touch hits; the activity keeps the layouts, selection and routing.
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
  int keyboardPanelHeight(const GfxRenderer& renderer, int rows) const;
  void drawKeyboard(const GfxRenderer& renderer, const freeink::ui::Rect& panel, const KeyboardDrawSpec& spec,
                    freeink::ui::InteractionSink& interactions) const;
  // Bar for a folder path ("Root > a > b"), at the bottom of the file
  // browser. It is
  // breadcrumbBarHeight() tall; the header then shows only the folder's name.
  // `path` is "/" or "/a/b". drawBreadcrumbBar fills `layout` with what it drew:
  // a tap on piece i means "keep the first depth[i] folders of the path".
  static constexpr int BREADCRUMB_MAX_PIECES = 8;
  struct BreadcrumbLayout {
    int count = 0;
    Rect rect[BREADCRUMB_MAX_PIECES];
    int depth[BREADCRUMB_MAX_PIECES] = {};
  };
  int breadcrumbBarHeight(const GfxRenderer& renderer) const;
  void drawBreadcrumbBar(const GfxRenderer& renderer, Rect rect, const char* root, const char* path,
                         BreadcrumbLayout& layout) const;
  // A segmented control, in a header under the title row (Book details) or in a band at the foot of the screen. The
  // hooks fill `layout` with the rects they drew; the activity hit-tests and acts.
  static constexpr int SEGMENTED_HEADER_MAX = 4;
  struct SegmentedHeaderSpec {
    const char* title = nullptr;  // in a header
    const char* const* labels = nullptr;
    int count = 0;
    int selected = -1;
    int focused = -1;  // button cursor, -1 = none
  };
  struct SegmentedHeaderLayout {
    Rect segment[SEGMENTED_HEADER_MAX];
    int count = 0;
  };
  int segmentedHeaderHeight(const GfxRenderer& renderer) const;
  void drawSegmentedHeader(const GfxRenderer& renderer, Rect rect, const SegmentedHeaderSpec& spec,
                           SegmentedHeaderLayout& layout) const;
  // Header with an optional search box at the right of the title row
  // (catalog screens). `searchHit` is the box to hit-test.
  void drawSearchHeader(const GfxRenderer& renderer, Rect rect, const char* title, bool search, Rect& searchHit) const;
  // Header with a "+" box at the right of the title row (OPDS servers). `addHit` is the box to hit-test.
  void drawAddHeader(const GfxRenderer& renderer, Rect rect, const char* title, Rect& addHit) const;
  // The book list, the audio screen, the wiki and Tools: a top row with the icon strip, a
  // segmented control in a band at the bottom, and a Reading shelf above that band. The activity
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
  // From metrics.topPadding, like metrics.headerHeight.
  int libraryHeaderHeight(const GfxRenderer& renderer) const;
  // `title` may be null and is left out where it does not fit. `divider`: the line under the title row (the lists have
  // it, Reading not). `here` is the strip icon of this screen.
  void drawLibraryHeader(const GfxRenderer& renderer, Rect rect, bool divider, navstrip::Place here,
                         LibraryHeaderLayout& layout) const;
  // Height of the bottom band drawSegmentedFooter fills (the SegmentedHeaderSpec
  // title is ignored; labels, count, selected and focused are used).
  int segmentedFooterHeight(const GfxRenderer& renderer) const;
  void drawSegmentedFooter(const GfxRenderer& renderer, Rect rect, const SegmentedHeaderSpec& spec,
                           SegmentedHeaderLayout& layout) const;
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
  int readingShelfThumbHeight(const GfxRenderer& renderer) const;
  // Drops what the shelf keeps in memory, for when cover files may have changed.
  void releaseReadingShelf() const;
  void drawReadingShelf(GfxRenderer& renderer, Rect area, const ReadingShelfSpec& spec,
                        ReadingShelfLayout& layout) const;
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
  int drawEmptyState(GfxRenderer& renderer, Rect area, EmptyIcon icon, const char* title, const char* body,
                     const char* lead = nullptr, int reserveBelow = 0) const;
  // List rows: the theme sizes and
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
  int listCoverThumbHeight(const GfxRenderer& renderer) const;
  int bookGridPageSize(const GfxRenderer& renderer, const Rect& area) const;
  Rect bookGridCell(const GfxRenderer& renderer, const Rect& area, int slot) const;
  int bookGridThumbHeight(const GfxRenderer& renderer, const Rect& area) const;
  void drawBookGridCell(const GfxRenderer& renderer, const Rect& cell, const ListRowSpec& spec, bool highlight) const;
  int rowListMinHeight(const GfxRenderer& renderer) const;
  int rowListHeight(const GfxRenderer& renderer, const ListRowSpec& spec, int width) const;
  // Height of the heading band that rowListHeight adds when `heading` is set.
  int rowListHeadingHeight(const GfxRenderer& renderer) const;
  // `highlight` paints the focus plate. `row` includes the heading band, if any.
  void drawRowListRow(const GfxRenderer& renderer, const Rect& row, const ListRowSpec& spec, bool highlight) const;
  // A menu tile, as in the reader menu: the icon over the label.
  // `highlight` draws the button cursor round it.
  void drawMenuTile(const GfxRenderer& renderer, const Rect& tile, UIIcon icon, const char* label,
                    bool highlight) const;
  // Button mapping: the device drawing with its numbered badges, centred in `area`.
  // Bottom pager of a paged full-screen list: chevrons and "Page x of y".
  void drawRowPager(const GfxRenderer& renderer, const Rect& rect, const char* text, bool prevEnabled,
                    bool nextEnabled) const;
  void drawButtonDevice(const GfxRenderer& renderer, const Rect& area) const;
  // A full-width action button under a list (e.g. System > Check for updates).
  void drawWideButton(const GfxRenderer& renderer, const Rect& rect, const char* label, bool pressed) const;
  // The solid (fill/strong) button of a message screen's bottom band; Base draws the wide button.
  void drawStrongButton(const GfxRenderer& renderer, const Rect& rect, const char* label) const;
  static void drawHelpText(const GfxRenderer& renderer, Rect rect, const char* label);
  void drawTextField(const GfxRenderer& renderer, Rect rect, int textWidth, bool cursorMode = false,
                     int contentStartX = 0, int contentWidth = 0) const;
  // Keyboard screen: the clear button's plate and icon in `button`, and the hint in the band above the keys.
  void drawTextFieldClear(const GfxRenderer& renderer, Rect button) const;
  void drawKeyboardHint(const GfxRenderer& renderer, Rect band, const char* text) const;
  // Landscape keyboard, which has no header: the back arrow in `box`, recorded as the Back tap target.
  void drawKeyboardBack(const GfxRenderer& renderer, Rect box) const;

  static constexpr int batteryPercentSpacing = 4;
};

// The light button plate shared by the frontlight panel and the option picker
// (ControlCenter.cpp).
void themePlate(const GfxRenderer& r, const Rect& rc, int radius, bool left, bool right, bool dark);
// The same at a panel gray level.
void plateLevel(const GfxRenderer& r, const Rect& rc, int radius, bool left, bool right, int level);
// One cell of a grid that runs to the edges of the screen (ControlCenter.cpp): paper. There are no lines between the
// cells.
void themeCell(const GfxRenderer& r, const Rect& rc);
// Marks a selected button or a switch that is on: a black line at the bottom of `rc`, centred, a little wider than the
// icon or text in it (`contentWidth`).
void themeUnderline(const GfxRenderer& r, const Rect& rc, int contentWidth);
// The dots of a slider, also of a switch that is off, along a line as thick as they are (ControlCenter.cpp).
void themeDots(const GfxRenderer& r, const Rect& line);
// A slider's track (ControlCenter.cpp): a dotted line, with a knob on it at `permille` (0..1000) and a needle up from the
// knob, like a radio dial. `left` and `right` are in ink at the track's ends, white where the needle covers them.
void themeSlider(const GfxRenderer& r, const Rect& track, int font, const char* left, const char* right, int permille);
// The track in the cell of a grid: lower than the cell, so that tracks in cells above each other stay apart.
// Minus, track and plus of a slider that fills `rc`, which goes to the sides of the screen or, for two, its middle.
void themeSliderCells(const GfxRenderer& r, const Rect& rc, Rect& minus, Rect& track, Rect& plus);
Rect themeSliderTrack(const GfxRenderer& r, const Rect& cell);
// Where the line of a track is, and the line without gaps from one place of the knob to another (DragLine.h).
Rect themeSliderLine(const GfxRenderer& r, const Rect& track);
void themeSliderFill(const GfxRenderer& r, const Rect& track, int from, int to);
// The top row of the screens with the icon strip, in place of the status bar (StatusBar.cpp): a grid with one cell
// for each place.
struct StripRow {
  Rect place[navstrip::COUNT];  // by navstrip::Place; empty for a part this build leaves out
};
// The columns of the icon strip, one for each place. On a portrait screen the light sliders share them.
int stripRowTop(const GfxRenderer& r);
int stripHeaderHeight(const GfxRenderer& r);  // from the screen's top
// `withMessage`: draws the status line message, which takes the place of what it covers while it lasts.
StripRow stripRow(const GfxRenderer& r, navstrip::Place here, bool withMessage = true);
// Where status line messages go on the screen being drawn (StatusBar.cpp).
void setStatusSlots(const Rect& beside, const Rect& over);
// The battery with its percentage inside, at the right of the row that starts at `top`: the one under the icon strip, so that it
// has the same place on every screen.
void themeBattery(const GfxRenderer& r, int top);
int themeBatteryWidth(const GfxRenderer& r);  // with the bolt that it has while it charges
int footLineHeight();  // one line of text at the foot of the screen
// `title` where the book's menu has its status bar; nothing when it is empty. A long title takes more lines.
int menuFootHeight(const GfxRenderer& r, const std::string& title);
void menuFoot(const GfxRenderer& r, int top, const std::string& title);
// The title of a text, `right` at the other end, over a progress bar. In a menu `percent` and `right` have
// a line of their own above the title, and `sub` is below it. A long title takes more lines.
struct TitleFoot {
  std::string title;
  std::string right;
  std::string sub;
  int percent = -1;     // -1: not known, the bar stays empty
  bool inMenu = false;
  // In a menu:
  bool percentText = true;  // `percent` in the info line too, not only as the bar
  bool bar = true;          // false: the bar's place stays empty
};
int titleFootHeight(const GfxRenderer& r, const TitleFoot& foot);
void themeTitleFoot(const GfxRenderer& r, int top, const TitleFoot& foot);
// Height of a tile, design px: with space around it, and as a cell of a grid.
constexpr int UI_TILE_HEIGHT = 64;
constexpr int CELL_HEIGHT = 72;
// The folded corner of a bookmarked book page, at its top right (StatusBar.cpp).
void bookmarkCorner(const GfxRenderer& r);
// A flat rectangle at a panel gray level (0 paper .. 15 ink); a light dither
// where the frame has no grays (List.cpp).
void themeGrayFill(const GfxRenderer& r, int x, int y, int w, int h, int level);
// A horizontal black dotted line, `thickness` px tall, with sparse gaps
// between dots (List.cpp). Used for every horizontal separator so the line
// draws in the black pass only, never as a gray that pops in after.
void themeDottedHLine(const GfxRenderer& r, int x, int y, int w, int thickness);
// Tone curve for cover art on the panel (Library.cpp): GfxRenderer::remapGray table.
const uint8_t* coverToneLut();
// A book cover in `box`: the thumb at `coverPath` for Art, else a placeholder (List.cpp).
void bookCover(const GfxRenderer& r, const Rect& box, Theme::ListRowSpec::Cover cover, const char* coverPath);
// Sync result block: icon, title, description lines and a secondary button. Returns its height.
int syncBlock(const GfxRenderer& r, const Rect& area, UIIcon icon, const char* title, const char* const* lines,
              int lineCount, const char* buttonLabel, bool focused, Rect& button);
