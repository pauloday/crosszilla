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
  Number1,  // Settings > Controls: the number of a row, drawn as text
  Number2,
  Number3,
  Number4,
  Number5,
  Number6,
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
  // The chapters of a book for its status bar: how long each one is, and which one is read.
  struct BookChapters {
    std::vector<uint32_t> sizes;
    int current = 0;
  };
  // The status bar at the foot of the book's menu: the title over a row with the percentage, a line of the chapters and
  // the chapter's number. A long title takes more lines. Returns the height; without `draw` it only measures.
  int menuStatusBar(const GfxRenderer& renderer, float bookProgress, const std::string& title,
                    const BookChapters& chapters, bool draw) const;
  // Status line (components/StatusLine.h): the strip in the header status row where a short
  // message replaces the clock, and its font.
  Rect statusLineSlot(const GfxRenderer& renderer) const;
  int statusLineFont() const;
  void drawHeaderStatusRow(const GfxRenderer& renderer, bool battery = false) const;

  // The battery, light switches and sliders, and what uses the radio ("control center"); QuickSettings runs the actions.
  struct ControlCenterSpec {
    int top = -1;             // where it starts, -1 = under the icon strip
    bool switches = false;    // row with the sun, the two lights, invert and the battery
    bool slider[2] = {};      // of the cool and the warm light; linked, the first is for both
    bool radio = false;       // line with what uses the radio now
  };
  struct ControlCenterLayout {
    int bottom = 0;  // first y below the panel
    Rect sun, toggle[2], both, invert;  // the button for both lies between the two lights
    Rect minus[2], track[2], plus[2];
    Rect radio, radioOff;  // the line, and the X in it
  };
  struct ControlCenterState {
    int percent[2] = {0, 0};
    bool on[2] = {false, false};
    bool linked = false;
    radiouse::Use radio;
    bool inverted = false;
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
  // Keys of the English and address layouts that move the cursor. Their values are not in the SDK.
  static constexpr int16_t KEYBOARD_LEFT = -7;
  static constexpr int16_t KEYBOARD_RIGHT = -8;
  // The voice and landscape keys, at the left and right of the space key, each a tenth of the panel wide.
  enum class KeyboardToolIcon : uint8_t { Microphone, Landscape, Portrait };
  struct KeyboardTool {
    int16_t value = 0;
    KeyboardToolIcon icon = KeyboardToolIcon::Microphone;
    bool on = false;  // underlined
  };

  // Keyboard entry: the theme draws the key panel
  // and its touch hits; the activity keeps the layouts, selection and routing.
  // Every row fills the width, divided by the widthUnits of its keys.
  struct KeyboardDrawSpec {
    const freeink::ui::KeyboardLayout* layout = nullptr;
    uint16_t keyAction = 0;
    uint16_t inputMask = 0;
    int16_t selectedIndex = -1;  // button focus over the keys (flat index)
    bool shiftActive = false;    // shift key is underlined
    bool modeActive = false;     // mode key is underlined
    // Key with the angles of a press until the clear frame; INT16_MIN = none.
    int16_t flashValue = INT16_MIN;
    const KeyboardTool* tools = nullptr;
    uint8_t toolCount = 0;
    const char* okLabel = nullptr;
    const char* modeLabel = nullptr;
    const char* langLabel = nullptr;
    int bottomHitOverflow = 0;  // extra hit height under the last row
    // Typing: draw only these keys, over the panel already on the screen, and leave the hits alone.
    static constexpr int REDRAW_MAX = 2;
    bool onlyRedraw = false;
    int16_t redraw[REDRAW_MAX] = {INT16_MIN, INT16_MIN};
  };
  int keyboardPanelHeight(const GfxRenderer& renderer) const;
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
    Rect place[navstrip::PLACES];  // by navstrip::Place; empty for a part this build leaves out
    // The place a tap at a point goes to; false when there is none.
    bool placeAt(const int x, const int y, navstrip::Place& hit) const {
      for (int i = 0; i < navstrip::PLACES; ++i) {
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
  // `title` may be null and is left out where it does not fit. `divider`: the line under the title row. `here` is the strip icon of this screen.
  void drawLibraryHeader(const GfxRenderer& renderer, Rect rect, bool divider, navstrip::Place here,
                         LibraryHeaderLayout& layout, bool battery = false) const;
  // Height of the bottom band drawSegmentedFooter fills (the SegmentedHeaderSpec
  // title is ignored; labels, count, selected and focused are used).
  int segmentedFooterHeight(const GfxRenderer& renderer) const;
  void drawSegmentedFooter(const GfxRenderer& renderer, Rect rect, const SegmentedHeaderSpec& spec,
                           SegmentedHeaderLayout& layout) const;
  // The library above its list: the cover of the selected book or an empty-state message, and
  // beside it the button that adds books, the filters and the orders, in this order.
  enum BookOption : uint8_t {
    BOOK_ALL,
    BOOK_READING,
    BOOK_UNREAD,
    BOOK_FINISHED,
    BOOK_BY_TITLE,
    BOOK_BY_AUTHOR,
    BOOK_BY_DATE
  };
  static constexpr int BOOK_OPTIONS = 7;
  struct BookPanelLayout {
    Rect cover;
    Rect add;
    Rect option[BOOK_OPTIONS];
    Rect list;
  };
  BookPanelLayout bookPanelLayout(const GfxRenderer& renderer) const;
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
  struct BookPanelSpec {
    const char* coverPath = nullptr;  // null: a placeholder
    BookOption filter = BOOK_ALL;     // these two have the dot
    BookOption order = BOOK_BY_TITLE;
    // In place of a cover, when there is no book.
    const char* emptyTitle = nullptr;
    const char* emptyBody = nullptr;
    EmptyIcon emptyIcon = EmptyIcon::Book;
  };
  void drawBookPanel(GfxRenderer& renderer, const BookPanelSpec& spec, const BookPanelLayout& layout) const;
  // Height to make the cover's thumb at.
  int bookCoverThumbHeight(const GfxRenderer& renderer) const;
  // Drops the covers kept in memory, for when their files may have changed.
  void releaseBookCovers() const;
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
    bool compact = false;      // less room above and below the text
    bool current = false;      // a dot before the title and both lines indented
    bool inkValue = false;     // the value in black
  };
  int rowListMinHeight(const GfxRenderer& renderer) const;
  int compactRowHeight(const GfxRenderer& renderer) const;
  int rowListHeight(const GfxRenderer& renderer, const ListRowSpec& spec, int width) const;
  // Height of the heading band that rowListHeight adds when `heading` is set.
  int rowListHeadingHeight(const GfxRenderer& renderer) const;
  // `highlight` paints the focus plate. `row` includes the heading band, if any.
  void drawRowListRow(const GfxRenderer& renderer, const Rect& row, const ListRowSpec& spec, bool highlight) const;
  // A menu tile, as in the reader menu: the icon over the label.
  // `highlight` draws the button cursor round it.
  void drawMenuTile(const GfxRenderer& renderer, const Rect& tile, UIIcon icon, const char* label,
                    bool highlight) const;
  // Settings > Controls: the device drawing with its numbered badges, centred in `area`.
  // Bottom pager of a paged full-screen list: chevrons and "Page x of y".
  void drawRowPager(const GfxRenderer& renderer, const Rect& rect, const char* text, bool prevEnabled,
                    bool nextEnabled) const;
  void drawButtonDevice(const GfxRenderer& renderer, const Rect& area) const;
  // A full-width action button under a list (e.g. Details of a book).
  void drawWideButton(const GfxRenderer& renderer, const Rect& rect, const char* label, bool pressed) const;
  // The solid (fill/strong) button of a message screen's bottom band; Base draws the wide button.
  void drawStrongButton(const GfxRenderer& renderer, const Rect& rect, const char* label) const;
  static void drawHelpText(const GfxRenderer& renderer, Rect rect, const char* label);
  // Keyboard screen: the clear button's icon in `button`, and the hint in the band above the keys.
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
// A text button: its label centred in `rc`, bold, with no plate and no underline. Shared by the keyboard's Done key
// and the settings list's updates row (ControlCenter.cpp).
void themeTextButton(const GfxRenderer& r, const Rect& rc, const char* text, int font);
// The sizes of the dots, in design px. There is no other size on the screens, apart from the 1 px dots of the lines
// between rows (themeDottedHLine) and the places on the map.
constexpr int DOT_SMALL = 3;   // of a dotted line; a solid line is as thick
constexpr int DOT_MEDIUM = 8;  // marks a spot: the open place, the corners of a pressed control, the ends of the chapters
constexpr int DOT_LARGE = 12;  // a handle: of a slider, of a switch
// The dots of a slider, also of a switch that is off, along a line as thick as they are, across
// or down (ControlCenter.cpp).
void themeDots(const GfxRenderer& r, const Rect& line);
// The line under a text or number that is typed, `box` being the row it is in: dotted, whether the keys are open or not
// (Keyboard.cpp). A text entry has no border.
constexpr int ENTRY_LINE_Y = 43;  // design px, from the top of a box of 48
void themeEntryLine(const GfxRenderer& r, const Rect& box);
// The dot that marks the chosen row of a list, with its left edge at `x` (List.cpp). Returns how far the row's text
// moves to the right for it.
int themeRowDot(const GfxRenderer& r, int x, int centerY);
// The scrollbar at the right side of a list, in the look of the sliders: a dotted line, solid where the `shown` rows
// from `top` on are among all `count` (List.cpp). Nothing when all of them are shown.
void themeListScrollbar(const GfxRenderer& r, const Rect& list, int count, int shown, int top);
// A slider's track (ControlCenter.cpp): a dotted line, with a knob on it at `permille` (0..1000) and a needle up from the
// knob, like a radio dial. `left` and `right` are in ink at the track's ends, white where the needle covers them.
void themeSlider(const GfxRenderer& r, const Rect& track, int font, const char* left, const char* right, int permille);
// The track in the cell of a grid: lower than the cell, so that tracks in cells above each other stay apart.
// Minus, track and plus of a slider that fills `rc`, which goes to the sides of the screen or, for two, its middle.
void themeSliderCells(const GfxRenderer& r, const Rect& rc, Rect& minus, Rect& track, Rect& plus);
Rect themeSliderTrack(const GfxRenderer& r, const Rect& cell);
// A track that is higher than wide runs down, with its line in the middle.
// Where the line of a track is, and the line without gaps from one place of the knob to another (DragLine.h).
Rect themeSliderLine(const GfxRenderer& r, const Rect& track);
void themeSliderFill(const GfxRenderer& r, const Rect& track, int from, int to);
// The top row of the screens with the icon strip, in place of the status bar (StatusBar.cpp): a grid with one cell
// for each place.
struct StripRow {
  Rect place[navstrip::PLACES];  // by navstrip::Place; empty for a part this build leaves out
};
// The columns of the icon strip, one for each place. On a portrait screen the light sliders share them.
int stripRowTop(const GfxRenderer& r);
int stripHeaderHeight(const GfxRenderer& r);  // from the screen's top
// `withMessage`: draws the status line message, which takes the place of what it covers while it lasts.
// `battery`: the clock in the row under the last icon, full to the level of the battery (ClockFace.h). A battery while
// the time is not known, and on the clock screen, which it opens.
StripRow stripRow(const GfxRenderer& r, navstrip::Place here, bool withMessage = true, bool battery = false);
// The time of the stopwatch and the clock change by themselves: ActivityManager calls these around each render, and
// stripTick() on every pass of the main loop, which draws only what changed.
void stripBeforeRender();
void stripAfterRender();
void stripTick(const GfxRenderer& r);
// The middle of an icon of the strip, and the left side of its column. The row of the lights has the same columns.
int stripIconX(const GfxRenderer& r, int column);
int stripColumnX(const GfxRenderer& r, int column);
// The button of a screen beside the battery, under the last but one icon of the strip: its cell, and `art` in it.
Rect stripActionCell(const GfxRenderer& r);
void stripAction(const GfxRenderer& r, const MaskArt& art);
// Where status line messages go on the screen being drawn (StatusBar.cpp).
void setStatusSlots(const Rect& beside, const Rect& over);
int themeBatteryLeft(const GfxRenderer& r);  // without the bolt that is before it while it charges
int footLineHeight();  // one line of text at the foot of the screen
// `title` where the book's menu has its status bar; nothing when it is empty. A long title takes more lines.
int menuFootHeight(const GfxRenderer& r, const std::string& title);
void menuFoot(const GfxRenderer& r, int top, const std::string& title);
// The now-playing foot of the audio screens: the time over the track title, the artist or chapter below it, and a
// progress bar at the very bottom. A long title takes more lines.
struct AudioFoot {
  std::string title;
  std::string right;  // "1:23/45:67"
  std::string sub;    // artist, chapter, or why nothing is heard
  int percent = -1;   // -1: not known, the bar stays empty
};
int audioFootHeight(const GfxRenderer& r, const AudioFoot& foot);
void themeAudioFoot(const GfxRenderer& r, int top, const AudioFoot& foot);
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
// Right angles in the corners of `rc`: the control there is pressed; the press mark adds a dot in each once its action runs.
void themeCornerAngles(const GfxRenderer& r, const Rect& rc, bool black);
// Tone curve for cover art on the panel (Library.cpp): GfxRenderer::remapGray table.
const uint8_t* coverToneLut();
// A book cover in `box`: the thumb at `coverPath` for Art, else a placeholder (List.cpp).
void bookCover(const GfxRenderer& r, const Rect& box, Theme::ListRowSpec::Cover cover, const char* coverPath);
// Sync result block: icon, title, description lines and a secondary button. Returns its height.
int syncBlock(const GfxRenderer& r, const Rect& area, UIIcon icon, const char* title, const char* const* lines,
              int lineCount, const char* buttonLabel, bool focused, Rect& button);
