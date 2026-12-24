#pragma once

#include <BoardConfig.h>

#include <atomic>

#include "activities/Activity.h"
#include "components/UiAppHost.h"
#include "components/themes/BaseTheme.h"
#include "util/ButtonNavigator.h"

// Base for activities hosting a single FreeInkUI list screen. UiAppHost owns
// the app-hosting protocol (render target, FreeInkApp, uiReady handshake);
// this base layers the list protocol on top: the touch-routing / swipe-scroll
// / button-navigation loop (swipes scroll the viewport without moving the
// selection; buttons move the selection and pull the viewport along via
// fui::ListNav), and the render skeleton (chrome, app, footer). Subclasses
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
#if CROSSPOINT_GRAY_UI_4TONE
  // The list last drawn and its view: when the same list's view moved (a swipe
  // or paging with the buttons), the frame is a scroll step
  // (GfxRenderer::markScrollFrame). Tabs each have their own list.
  const void* lastNav_ = nullptr;
  int lastTop_ = -1;
  int lastCount_ = -1;
#endif
  // Base-owned row action; subclass-registered actions start at ACTION_USER.
  static constexpr freeink::ui::ActionId ACTION_ROW = 1;
  static constexpr freeink::ui::ActionId ACTION_SWIPE_DELETE = 2;
  static constexpr freeink::ui::ActionId ACTION_USER = 3;

  UiListActivity(const char* name, GfxRenderer& renderer, MappedInputManager& mappedInput,
                 bool wantsTouchLongPress = false);

  // Bottom space screens leave under their content: button hints plus the tab
  // bar, if this screen has one.
  int listBottomInset() const;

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
#if FREEINK_CAP_TOUCH
  virtual bool canSwipeDelete(int index) const { return false; }
  virtual void swipeDelete(int index) {}
  void configureSwipeDelete(UiScreen& screen, freeink::ui::ListProps& props);
  void closeSwipeDelete();
#endif
  // What row `index` is about (a path or title), where the rows can differ on the next start (ScreenState.h).
  virtual std::string rowKey(int index) const { return {}; }
  // activateIndex() and onRowLongPress() for a tap or a button.
  void activateRow(int index);
  void longPressRow(int index);
  static void saveNav(const freeink::ui::ListNav& nav, JsonArray out);
  static void restoreNav(freeink::ui::ListNav& nav, JsonArrayConst in);
  // The selection/viewport state the loop, sync, and row dispatch operate on.
  // Default is the single `nav` member; UiTabListActivity redirects it to the
  // active tab's per-tab state.
  virtual freeink::ui::ListNav& activeNav() { return nav; }
  // Bounds-checked ACTION_ROW dispatch. Default: selection follows the tapped
  // row, then long-press/activate. UiTabListActivity remaps row -> ring.
  virtual void onRowAction(const freeink::ui::ActionEvent& event);
  // The button-navigation tail of loop(): press steps the selection, hold
  // jumps by page. UiTabListActivity replaces it with the ring walk.
  virtual void navigateButtons();
  // Rows a vertical swipe of `travel` pixels scrolls: the whole rows the
  // finger moved over, at least one and at most a page.
  virtual int swipeRows(int travel);
  // First hook in loop(); return true when the pass is consumed (popups, extra
  // buttons, gestures). Runs before the base button handling.
  virtual bool handleCustomInput() { return false; }
  // Back/Confirm handling; override wholesale for press/release or hold
  // variants. Return true when a button consumed the pass.
  virtual bool handleButtons();
  virtual void onBackButton() { finish(); }
  // Themed rows (BaseTheme::hasRowList): the theme draws each row and the base
  // keeps the viewport and hit rects. A screen calls
  // prepareThemedRows before syncListViewport and drawRows instead of
  // screen.list; with no themed rows both fall back to the SDK list.
  // rowIcon names the icon of row `index` (themed rows only).
  virtual UIIcon rowIcon(int index) const { return UIIcon::None; }
  // Trailing icon and secondary-gray text of row `index` (themed rows only).
  virtual UIIcon rowTrailingIcon(int index) const { return UIIcon::None; }
  virtual bool rowMuted(int index) const { return false; }
  // Row `index` draws its value in Medium (Figma label/medium) instead of Regular.
  virtual bool rowValueMedium(int index) const { return false; }
  // Row `index` belongs to a row above it (themed rows only).
  virtual bool rowChild(int index) const { return false; }
  // Icon left of the title of one row, in a column that every row keeps.
  virtual bool hasRowMarks() const { return false; }
  virtual UIIcon rowMark(int index) const { return UIIcon::None; }
  // Book cover of row `index` (themed rows only); sets `path` for Art.
  virtual BaseTheme::ListRowSpec::Cover rowCover(int index, const char*& path) const {
    return BaseTheme::ListRowSpec::Cover::None;
  }
  virtual bool squareCovers() const { return false; }
  virtual bool lastRowDivider() const { return true; }
  // Wrap limit of a themed row's subtitle (1 = truncate on one line).
  virtual uint8_t rowSubtitleLines() const { return 2; }
  // Draw a clipped preview of the row that does not fit at the bottom. Rows
  // under a ListItem::sectionHeading show it as a heading band.
  virtual bool themedPartialRow() const { return true; }
  bool prepareThemedRows(freeink::ui::ListProps& props);
  void drawRows(UiScreen& screen, const freeink::ui::ListProps& props, bool themed);
  // drawThemedRowList with the screen's own options; remembers the row height for swipes.
  void drawThemedRows(UiScreen& screen, const freeink::ui::ListProps& props, const ThemedRowOptions& options);
  // Header band, drawn before the app renders. Default paints GUI.drawHeader
  // with headerTitle(); override either for custom chrome.
  virtual const char* headerTitle() const { return nullptr; }
  virtual void drawChrome();
  // Whether the header draws a back button: not on tab roots of themes that
  // leave it out (BaseTheme::tabRootsHaveBack).
  bool headerBackButton() const;
  // Button hints, drawn after the app renders. Default: Back/Select/Up/Down.
  virtual void drawFooter();

  // --- helpers ---------------------------------------------------------------
  // Measure visibleRows for the screen band, apply follow-on-build, clamp the
  // viewport, and write selection/viewport into props. Call from buildScreen
  // right before screen.list(props).
  // SDK resolves fonts, content padding and touch minimum before measuring.
  // selectionOffset reserves leading ring entries such as the tab bar.
  void syncListViewport(UiScreen& screen, freeink::ui::ListProps& props, int selectionOffset = 0);
  // Move the selection to index and pull the viewport to it.
  void moveSelectionTo(int index);

  // --- shared state ----------------------------------------------------------
  // Selection + viewport (selected/top/visibleRows/followOnBuild). Access via
  // activeNav() in shared code; `nav` is the single-list default storage.
  freeink::ui::ListNav nav;
  ButtonNavigator buttonNavigator;

 private:
  static void screenTrampoline(UiScreen& screen, void* user);
  static void rowActionTrampoline(const freeink::ui::ActionEvent& event, void* user);
  // Named apart from UiAppHost::routeTouch so the host overload stays visible
  // (not name-hidden) to subclasses with extra touch surfaces.
  bool routeListTouch();
#if FREEINK_CAP_TOUCH
  static void swipeDeleteTrampoline(const freeink::ui::ActionEvent& event, void* user);
  bool handleSwipeDeleteInput();
  std::atomic<int16_t> revealedIndex{-1};
  freeink::ui::ListRevealAction swipeReveal{};
#endif

  const bool wantsTouchLongPress;
  // Height of the list band and of one drawn row at the last build (render task writes).
  std::atomic<int> listHeight_{0};
  std::atomic<int> rowPitch_{0};  // 0: not measured (the SDK list)
};
