#pragma once

#include <BoardConfig.h>

#include "activities/Activity.h"
#include "components/ListPager.h"
#include "components/UiAppHost.h"
#include "components/theme/Theme.h"
#include "util/ButtonNavigator.h"

// Base for activities hosting a single FreeInkUI list screen. UiAppHost owns
// the app-hosting protocol (render target, FreeInkApp, uiReady handshake);
// this base layers the list protocol on top: the touch-routing / page-turning
// / button-navigation loop (swipes and the page line turn the pages without
// moving the selection; buttons move the selection, and the page with it
// shows), and the render skeleton (chrome, app, footer). Subclasses
// supply the data: item count, screen content, and what activating a row does.
//
// Screens that are not a single list (sliders, tab layouts, state machines)
// should NOT derive from this — they use UiAppHost directly.
struct ThemedRowOptions;

class UiListActivity : public Activity, protected UiAppHost {
 public:
  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;
  bool repeat(const screenstate::Step& step, const std::string& child) override;

 protected:
  // Set before the first frame to draw it with a clean (half) refresh, e.g. after leaving a book.
  bool cleanNextRefresh = false;
  // Base-owned row action; subclass-registered actions start at ACTION_USER.
  static constexpr freeink::ui::ActionId ACTION_ROW = 1;
  static constexpr freeink::ui::ActionId ACTION_USER = 2;

  UiListActivity(const char* name, GfxRenderer& renderer, MappedInputManager& mappedInput,
                 bool wantsTouchLongPress = false);

  // --- subclass contract -----------------------------------------------------
  // Current number of list rows (re-read every loop pass; may change).
  virtual int listCount() const = 0;
  // Build the screen: content margin, items, ListProps (call syncListViewport
  // right before screen.list). Runs on the render task via the base trampoline.
  virtual void buildScreen(UiScreen& screen) = 0;
  // Activate a row (touch tap or Confirm on the selection). Handlers that
  // leave this screen should call app.clearTapFlash() so a lingering flash
  // can't gray an unrelated element on the next render.
  virtual void activateIndex(int index) = 0;
  // Touch long-press on a row; only fires when the subclass opted in via the
  // wantsTouchLongPress constructor flag (rows must also carry InputLongPress).
  virtual void onRowLongPress(int index) {}
  // What row `index` is about (a path or title), where the rows can differ on the next start (ScreenState.h).
  virtual std::string rowKey(int index) const { return {}; }
  // activateIndex() and onRowLongPress() for a tap or a button.
  void activateRow(int index);
  void longPressRow(int index);
  static void saveNav(const freeink::ui::ListNav& nav, JsonArray out);
  static void restoreNav(freeink::ui::ListNav& nav, JsonArrayConst in);
  // The selection/viewport state the loop, sync, and row dispatch operate on.
  // Default is the single `nav` member; subclasses may redirect it.
  virtual freeink::ui::ListNav& activeNav() { return nav; }
  // Bounds-checked ACTION_ROW dispatch: selection follows the tapped row,
  // then long-press/activate.
  virtual void onRowAction(const freeink::ui::ActionEvent& event);
  // The button-navigation tail of loop(): press steps the selection, hold
  // jumps by page. Subclasses may override it.
  virtual void navigateButtons();
  // First hook in loop(); return true when the pass is consumed (popups, extra
  // buttons, gestures). Runs before the base button handling.
  virtual bool handleCustomInput() { return false; }
  // Back/Confirm handling; override wholesale for press/release or hold
  // variants. Return true when a button consumed the pass.
  virtual bool handleButtons();
  virtual void onBackButton() { finish(); }
  // Themed rows: the theme draws each row and the base keeps the viewport and
  // hit rects. A screen calls prepareThemedRows before syncListViewport and
  // drawRows instead of screen.list.
  // rowIcon names the icon of row `index`.
  virtual UIIcon rowIcon(int index) const { return UIIcon::None; }
  // Trailing icon and secondary-gray text of row `index`.
  virtual UIIcon rowTrailingIcon(int index) const { return UIIcon::None; }
  virtual bool rowMuted(int index) const { return false; }
  // Row `index` draws its value in Medium (Figma label/medium) instead of Regular.
  virtual bool rowValueMedium(int index) const { return false; }
  // Row `index` belongs to a row above it.
  virtual bool rowChild(int index) const { return false; }
  // Row `index` is the current choice: a dot before its title.
  virtual bool rowChosen(int index) const { return false; }
  // Icon left of the title of one row, in a column that every row keeps.
  virtual bool hasRowMarks() const { return false; }
  virtual UIIcon rowMark(int index) const { return UIIcon::None; }
  // Book cover of row `index`; sets `path` for Art.
  virtual Theme::ListRowSpec::Cover rowCover(int index, const char*& path) const {
    return Theme::ListRowSpec::Cover::None;
  }
  virtual bool squareCovers() const { return false; }
  // Row `index` is drawn by drawOwnRow() (ThemedRowOptions::ownRow).
  virtual bool ownRow(int index) const { return false; }
  virtual void drawOwnRow(int index, const Rect& row) {}
  virtual bool lastRowDivider() const { return true; }
  // Wrap limit of a themed row's subtitle (1 = truncate on one line).
  virtual uint8_t rowSubtitleLines() const { return 2; }
  // What it takes to divide the rows into pages: the heights of all of them, once or for every frame, or of one.
  enum class RowHeights : uint8_t { Each, Kept, Same };
  virtual RowHeights rowHeights(const freeink::ui::ListProps& props) const {
    return props.items || props.rowProvider ? RowHeights::Each : RowHeights::Same;
  }
  // For RowHeights::Kept, holding the render lock: the rows are other ones now.
  void forgetRowHeights() { keptPages_ = {}; }
  // The height of row `index`. A list that reads its rows only when it knows its page overrides it.
  virtual int rowHeight(const freeink::ui::ListProps& props, const ThemedRowOptions& options, int index, int width);
  void prepareThemedRows(freeink::ui::ListProps& props);
  void drawRows(UiScreen& screen, const freeink::ui::ListProps& props);
  // drawThemedRowList with the screen's own options.
  void drawThemedRows(UiScreen& screen, const freeink::ui::ListProps& props, const ThemedRowOptions& options);
  // Header band, drawn before the app renders. Default paints GUI.drawHeader
  // with headerTitle(); override either for custom chrome.
  virtual const char* headerTitle() const { return nullptr; }
  virtual bool headerBattery() const { return false; }
  virtual void drawChrome();
  // A band under the list, drawn after the app renders.
  virtual void drawFooter() {}

  // --- helpers ---------------------------------------------------------------
  // Divide the rows into pages for the screen band, apply follow-on-build, and
  // write selection/viewport into props: props.topIndex is the first row of the
  // page on screen, and activeNav().visibleRows how many it has. Call from
  // buildScreen right before drawRows(props).
  // SDK resolves fonts, content padding and touch minimum before measuring.
  // selectionOffset reserves leading ring entries.
  void syncListViewport(UiScreen& screen, freeink::ui::ListProps& props, int selectionOffset = 0);
  // The same for a screen that has divided its rows itself.
  void syncToPages(UiScreen& screen, freeink::ui::ListProps& props, ListPages pages, int selectionOffset = 0);
  // Move the selection to index and turn to its page.
  void moveSelectionTo(int index);

  // --- shared state ----------------------------------------------------------
  // Selection + viewport (selected/top/visibleRows/followOnBuild). Access via
  // activeNav() in shared code; `nav` is the single-list default storage.
  freeink::ui::ListNav nav;
  ButtonNavigator buttonNavigator;
  // The first letters of the rows, under the page line. For a list in alphabetical order: set it with the rows, holding
  // the render lock.
  ListPager::Letters letters;
  // The sections of the rows, each with pages of its own: the page line shows them and is always there. Set as letters.
  ListPager::Sections sections;
  ListPager pager;

 private:
  static void screenTrampoline(UiScreen& screen, void* user);
  static void rowActionTrampoline(const freeink::ui::ActionEvent& event, void* user);
  // Named apart from UiAppHost::routeTouch so the host overload stays visible
  // (not name-hidden) to subclasses with extra touch surfaces.
  bool routeListTouch();
  // What a tap or swipe on the page line has done; true when it took it.
  bool follow(ListPager::Touch touch, int row);
  ThemedRowOptions rowOptions();

  const bool wantsTouchLongPress;
  // RowHeights::Kept: the pages, and the count and area they are for.
  struct KeptPages {
    ListPages pages;
    int count = 0;
    int width = 0;
    int height = 0;
  } keptPages_;
};
