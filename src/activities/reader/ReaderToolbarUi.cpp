#include "ReaderToolbarUi.h"

#include <BoardConfig.h>
#include <GfxRenderer.h>

#include <algorithm>

#include "MappedInputManager.h"
#include "components/DragLine.h"
#include "components/MaskIcon.h"
#include "components/StripTapTarget.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "components/theme/ReaderMenu.h"
#include "components/theme/Theme.h"
#include "fontIds.h"

namespace fui = freeink::ui;

namespace {
constexpr fui::ActionId ACTION_DISMISS = 1;  // tap the page above the sheet
constexpr fui::ActionId ACTION_ITEM = 2;     // value = item index * 4 + part (see onAction)
constexpr fui::ActionId ACTION_KEY = 3;      // value = item index * 16 + key (grid order, see readerKeypad)

constexpr int PAD = 16;
constexpr int ICON_ROW_H = 57;  // a row of icons, as high as the icon strip
constexpr int GAP = 8;
constexpr int BUTTON_H = 48;
constexpr int SEGMENT_PAD = 16;  // segmented control block: 16 all round (Figma 261:55399)
constexpr int SEGMENT_H = 40;
constexpr int SEGMENT_GAP = 2;
constexpr int CAPTION_GAP = 16;
constexpr int CAPTION_H = 20;

int px(const GfxRenderer& r, const int design) { return readerPx(r, design); }


::Rect asRect(const fui::Rect& r) { return ::Rect(r.x, r.y, r.width, r.height); }

fui::Rect box(const int x, const int y, const int w, const int h) {
  return fui::Rect{static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(w), static_cast<int16_t>(h)};
}

// The cell of icon `i` of `n` in a row. The outer icons are under those of the strip.
::Rect iconCell(const GfxRenderer& r, const int i, const int n, const int y, const int h) {
  const int W = r.getScreenWidth();
  const int first = stripIconX(r, 0);
  const int span = W - 2 * first;
  const int steps = std::max(1, n - 1);
  const int left = i == 0 ? 0 : first + span * (2 * i - 1) / (2 * steps);
  const int right = i == n - 1 ? W : first + span * (2 * i + 1) / (2 * steps);
  return ::Rect(left, y, right - left, h);
}

int iconX(const GfxRenderer& r, const int i, const int n) {
  const int first = stripIconX(r, 0);
  return first + (r.getScreenWidth() - 2 * first) * i / std::max(1, n - 1);
}

bool isRowKind(const ReaderToolbarUi::Kind kind) {
  return kind == ReaderToolbarUi::Kind::Row || kind == ReaderToolbarUi::Kind::Toggle ||
         kind == ReaderToolbarUi::Kind::Radio;
}
}  // namespace

ReaderToolbarUi::ReaderToolbarUi(GfxRenderer& renderer) : UiAppHost(renderer), gfx_(renderer), quick_(renderer) {}

void ReaderToolbarUi::begin() {
  resetUi();
  pendingId_ = 0;
  quickShown_ = false;
  sheet_.clear();
  app.on(ACTION_DISMISS, &ReaderToolbarUi::onAction, this);
  app.on(ACTION_ITEM, &ReaderToolbarUi::onAction, this);
  app.on(ACTION_KEY, &ReaderToolbarUi::onAction, this);
  app.setScreen(&ReaderToolbarUi::screenFn, this);
  quietAction = ACTION_DISMISS;
}

void ReaderToolbarUi::render() {
  inputfeedback::clearTargets();
  renderUi();
}

// Held frames are routed so a drag on a Slider track keeps reporting its position.
ReaderToolbarUi::Routed ReaderToolbarUi::route(const MappedInputManager& input) {
  pendingId_ = 0;
  pendingPermille_ = -1;
  Routed out;
  if (quickShown_) {
    out.quick = quick_.handleInput(input);
    if (out.quick != QuickSettings::Result::None) {
      out.routed = true;
      return out;
    }
  }
  const auto touch = routeTouch(input, false, true);
  out.routed = touch.routed;
  out.id = pendingId_;
  out.permille = pendingPermille_;
  out.released = touch.snap.touchReleased;
  if (out.permille >= 0 && touch.snap.touchHeld) {
    const Item& slider = sheet_.items[pendingItem_];
    ::Rect minus, track, plus;
    readerSliderRects(gfx_, asRect(slider.rect), minus, track, plus);
    dragline::begin(gfx_, track, slider.level);
    const int steps = std::max(1, slider.steps);
    dragline::moveTo((out.permille * steps + 500) / 1000 * 1000 / steps);
  }
  pendingId_ = 0;
  pendingPermille_ = -1;
  return out;
}

// Text and the number entry are touch-only: the button cursor steps over them.
bool ReaderToolbarUi::isTouchOnly(const Kind kind) {
  return kind == Kind::Caption || kind == Kind::NumberField || kind == Kind::Keypad;
}

bool ReaderToolbarUi::moveCursor(const int direction) {
  if (sheet_.count <= 0) return false;
  // Header buttons sit outside the cursor's path: it starts on the first body item.
  if (sheet_.cursor < 0) {
    int first = 0;
    while (first < sheet_.count && (sheet_.items[first].kind == Kind::Header || isTouchOnly(sheet_.items[first].kind)))
      ++first;
    if (first >= sheet_.count) return false;
    int last = sheet_.count - 1;
    while (last > first && (sheet_.items[last].kind == Kind::Header || isTouchOnly(sheet_.items[last].kind))) --last;
    sheet_.cursor = direction > 0 ? first : last;
    return true;
  }
  // A caption or the number entry is touch-only: the cursor steps over it.
  int next = sheet_.cursor + (direction > 0 ? 1 : -1);
  while (next >= 0 && next < sheet_.count && isTouchOnly(sheet_.items[next].kind)) next += direction > 0 ? 1 : -1;
  if (next < 0 || next >= sheet_.count) return false;
  sheet_.cursor = next;
  return true;
}

int ReaderToolbarUi::cursorId() const {
  if (sheet_.cursor < 0 || sheet_.cursor >= sheet_.count) return 0;
  return sheet_.items[sheet_.cursor].id;
}

void ReaderToolbarUi::onAction(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<ReaderToolbarUi*>(user);
  if (event.action == ACTION_DISMISS) {
    self->pendingId_ = kDismiss;
  } else if (event.action == ACTION_KEY) {
    // Grid order: 1-9, Confirm (9), 0 (10), delete (11).
    const int index = event.value / 16;
    const int key = event.value % 16;
    if (index >= 0 && index < self->sheet_.count) {
      const Item& item = self->sheet_.items[index];
      self->pendingId_ = key == 9 ? item.id3 : key == 11 ? item.id2 : item.id + (key == 10 ? 0 : key + 1);
    }
  } else if (event.action == ACTION_ITEM) {
    // value = item index * 4 + part: 0 first target, 1 second (Pager next, Slider plus), 2 Slider track.
    const int index = event.value / 4;
    const int part = event.value % 4;
    if (index >= 0 && index < self->sheet_.count) {
      const Item& item = self->sheet_.items[index];
      if (part == 2) {
        self->pendingId_ = item.id3;
        self->pendingPermille_ = event.dragPermille;
        self->pendingItem_ = index;
      } else {
        self->pendingId_ = part == 1 ? item.id2 : item.id;
      }
    }
  }
  // A handled action repaints through the reader's own fast path.
  self->app.clearTapFlash();
}

void ReaderToolbarUi::screenFn(UiScreen& screen, void* user) {
  static_cast<ReaderToolbarUi*>(user)->buildSheet(screen);
}

bool ReaderToolbarUi::pagerInTitleRow(const GfxRenderer& r) { return r.getScreenWidth() > r.getScreenHeight(); }

int ReaderToolbarUi::pagerRowHeight(const GfxRenderer& r, const bool withPager) {
  return withPager && !pagerInTitleRow(r) ? readerRowHeight(r) : 0;
}

int ReaderToolbarUi::rowBudget(const GfxRenderer& r, const bool withPager) {
  int t = 0, rt = 0, b = 0, l = 0;
  r.getOrientedViewableTRBL(&t, &rt, &b, &l);
  // Same chrome as buildSheet() for a sub-sheet.
  const int chrome = subSheetTop(r) + std::max(0, b) + pagerRowHeight(r, withPager);
  const bool landscape = r.getScreenWidth() > r.getScreenHeight();
  return r.getScreenHeight() * (landscape ? kMaxSheetPercentLandscape : kMaxSheetPercent) / 100 - chrome;
}

int ReaderToolbarUi::bandRowBudget(const GfxRenderer& r, const bool withPager) {
  int t = 0, rt = 0, b = 0, l = 0;
  r.getOrientedViewableTRBL(&t, &rt, &b, &l);
  // A landscape screen has no room for the quick settings above a list.
  const int band = stripHeaderHeight(r) + std::max(1, px(r, 1)) +
                   (r.getScreenWidth() > r.getScreenHeight() ? 0 : QuickSettings::menuMaxHeight(r));
  const int belowBand =
      r.getScreenHeight() - band - subSheetTop(r) - std::max(0, b) - pagerRowHeight(r, withPager);
  return std::min(belowBand, rowBudget(r, withPager));
}

int ReaderToolbarUi::subSheetTop(const GfxRenderer& r) {
  return px(r, 8) + std::max(1, px(r, 1)) + readerSubHeaderHeight(r);
}

int ReaderToolbarUi::tileRowHeight(const GfxRenderer& r) { return px(r, CELL_HEIGHT); }

int ReaderToolbarUi::rowHeight(const GfxRenderer& r, const Item& it) {
  if (!it.detail || !*it.detail) return readerRowHeight(r);
  int t = 0, rt = 0, b = 0, l = 0;
  r.getOrientedViewableTRBL(&t, &rt, &b, &l);
  return readerDetailRowHeight(r, it.detail, r.getScreenWidth() - l - rt, it.kind == Kind::Toggle,
                               it.child);
}

// One pass sets every rect relative to the sheet top, the dock then fixes the
// sheet's place, and a second pass paints and registers the touch targets.
void ReaderToolbarUi::buildSheet(UiScreen& screen) {
  GfxRenderer& r = gfx_;
  const int W = r.getScreenWidth();
  int t = 0, rt = 0, b = 0, l = 0;
  r.getOrientedViewableTRBL(&t, &rt, &b, &l);
  const int pad = px(r, PAD);
  const int gap = px(r, GAP);  // half the space around a button
  const int contentLeft = l + pad;
  const int contentW = W - l - rt - 2 * pad;
  // Tiles are the cells of a grid from edge to edge: 3 across; the landscape main menu puts all six in one row.
  const bool landscapeTiles = !sheet_.sub && pagerInTitleRow(r);
  const int tilesPerRow = landscapeTiles ? 6 : 3;
  const int tileH = tileRowHeight(r);
  const int rowW = W - l - rt;
  const int rowH = readerRowHeight(r);
  const bool sub = sheet_.sub;
  const bool overPage = sheet_.overPage;
  const bool compactPager = sub && pagerInTitleRow(r);
  const int subH = sub ? readerSubHeaderHeight(r) : 0;
  // Bezel clearance at the bottom: the sheet's paper runs to the glass edge, its
  // content stops this far above it.
  const int bottomInset = std::max(0, b);
  const int rule = std::max(1, px(r, 1));  // the sheet's top border

  // Pass 1: heights relative to the sheet top. `trailing` is the gap the last
  // item added below itself; `endPad` replaces it at the sheet's foot.
  int body = 0;
  while (body < sheet_.count && sheet_.items[body].kind == Kind::Header) ++body;
  const bool empty = body == sheet_.count;  // the strip alone
  // Rows have their own padding and tiles fill theirs.
  const bool flush = !sub && (empty || isRowKind(sheet_.items[body].kind) || sheet_.items[body].kind == Kind::Tile);
  int y = sub ? subSheetTop(r) - subH : flush ? rule : px(r, 16) + rule;
  const int subY = y;
  y += subH;
  int trailing = 0;
  int endPad = pad;
  for (int i = 0; i < sheet_.count; ++i) {
    Item& it = sheet_.items[i];
    switch (it.kind) {
      case Kind::Header:
        break;  // placed in the header band below
      case Kind::Back:
      case Kind::Tab:
        it.rect = box(0, 0, 0, 0);  // placed in the title row below
        break;
      case Kind::Tile: {
        // Position within the run of consecutive tiles.
        int start = i;
        while (start > 0 && sheet_.items[start - 1].kind == Kind::Tile) --start;
        const int run = i - start;
        if (it.label.empty()) {
          int end = i;
          while (end + 1 < sheet_.count && sheet_.items[end + 1].kind == Kind::Tile) ++end;
          const ::Rect cell = iconCell(r, run, end - start + 1, y, px(r, ICON_ROW_H));
          it.rect = box(cell.x, cell.y, cell.width, cell.height);
          if (i == end) {
            y += cell.height;
            trailing = 0;
            endPad = 0;
          }
          break;
        }
        const int c = run % tilesPerRow;
        const int rowIdx = run / tilesPerRow;
        const int left = W * c / tilesPerRow;
        it.rect = box(left, y + rowIdx * tileH, W * (c + 1) / tilesPerRow - left, tileH);
        // The run's last tile closes the group: advance once, after the last tile.
        const bool lastInRun = (i + 1 >= sheet_.count) || sheet_.items[i + 1].kind != Kind::Tile;
        if (lastInRun) {
          const int rows = run / tilesPerRow + 1;
          y += rows * tileH;
          trailing = i + 1 < sheet_.count && sheet_.items[i + 1].kind == Kind::Button ? gap * 2 : 0;
          y += trailing;
          endPad = 0;
        }
        break;
      }
      case Kind::Row:
      case Kind::Toggle:
      case Kind::Radio: {
        const int h = rowHeight(r, it);
        it.rect = box(l, y, rowW, h);
        const bool more = (i + 1 < sheet_.count) && isRowKind(sheet_.items[i + 1].kind);
        // A run followed by a full-width button, the pager or a segment block keeps its last divider.
        const bool beforeButton = (i + 1 < sheet_.count) && sheet_.items[i + 1].kind == Kind::Button;
        const bool beforePager = !compactPager && (i + 1 < sheet_.count) && sheet_.items[i + 1].kind == Kind::Pager;
        const bool beforeSegment = (i + 1 < sheet_.count) && sheet_.items[i + 1].kind == Kind::Segment;
        it.divider = more || beforeButton || beforePager || beforeSegment;
        // Rows run flush to whatever follows and to the sheet foot (the last row
        // carries its own 16 px padding); only a full-width button gets 16 above it.
        const bool lastInRun = !more;
        y += h;
        if (lastInRun) {
          trailing = beforeButton ? gap * 2 : 0;
          y += trailing;
          endPad = 0;
        }
        break;
      }
      case Kind::Pager:
        if (compactPager) {
          // In the title row: adds no height and leaves the sheet's foot as the last item set it.
          const ::Rect at = readerCompactPagerRect(r, ::Rect(l, subY, rowW, subH), it.label.c_str());
          it.rect = box(at.x, at.y, at.width, at.height);
          break;
        }
        // Full-width row on the paper, under the last row's divider, flush to the sheet foot.
        it.rect = box(l, y, rowW, rowH);
        y += rowH;
        trailing = 0;
        endPad = 0;
        break;
      case Kind::Slider: {
        // The block carries its own padding and divider, so it runs flush to the sheet
        // foot; only a full-width button (Go to %'s Confirm) gets 16 above it.
        it.rect = box(l, y, rowW, readerSliderHeight(r));
        it.divider = true;
        y += readerSliderHeight(r);
        const bool beforeButton = (i + 1 < sheet_.count) && sheet_.items[i + 1].kind == Kind::Button;
        trailing = beforeButton ? gap * 2 : 0;
        y += trailing;
        endPad = 0;
        break;
      }
      case Kind::Button:
        it.rect = box(contentLeft, y, contentW, px(r, BUTTON_H));
        y += px(r, BUTTON_H);
        trailing = gap * 2;
        y += trailing;
        endPad = pad;
        break;
      case Kind::Segment: {
        // Equal widths across the run, 2 px apart; the last takes the remainder.
        int start = i;
        while (start > 0 && sheet_.items[start - 1].kind == Kind::Segment) --start;
        int end = i;
        while (end + 1 < sheet_.count && sheet_.items[end + 1].kind == Kind::Segment) ++end;
        const int n = end - start + 1;
        const int segGap = px(r, SEGMENT_GAP);
        const int segPad = px(r, SEGMENT_PAD);
        const int areaX = l + segPad;
        const int areaW = rowW - 2 * segPad;
        const int segW = (areaW - (n - 1) * segGap) / n;
        const int idx = i - start;
        const int x = areaX + idx * (segW + segGap);
        const int w = i == end ? areaX + areaW - x : segW;
        it.rect = box(x, y + segPad, w, px(r, SEGMENT_H));
        if (i == end) {
          y += segPad + px(r, SEGMENT_H);
          trailing = 0;
          endPad = segPad;
        }
        break;
      }
      case Kind::NumberField:
        it.rect = box(l, y, rowW, readerNumberFieldHeight(r));
        y += readerNumberFieldHeight(r);
        trailing = 0;
        endPad = 0;
        break;
      case Kind::Keypad:
        it.rect = box(l, y, rowW, readerKeypadHeight(r));
        y += readerKeypadHeight(r);
        trailing = 0;
        endPad = 0;
        break;
      case Kind::Caption:
        it.rect = box(l, y + px(r, CAPTION_GAP), rowW, px(r, CAPTION_H));
        y += px(r, CAPTION_GAP) + px(r, CAPTION_H);
        trailing = 0;
        endPad = px(r, SEGMENT_PAD);
        break;
    }
  }
  // The book's menu draws its status bar in bottomReserve itself.
  const bool menuFootShown = !sub && !overPage && !empty && sheet_.bottomReserve == 0;
  const int foot = menuFootShown ? menuFootHeight(r, sheet_.foot) : 0;
  const int total = empty ? 0 : y - trailing + endPad + std::max({bottomInset, sheet_.bottomReserve, foot});
  const ::Rect dock = UITheme::getBottomDock(r, total);
  const int sheetTop = dock.y;

  int dimTop = overPage ? 0 : stripHeaderHeight(r);
  bool quick = false;
  // Top row: the icon strip.
  if (!overPage) {
    StripTapTarget::clear();  // the strip below is the menu's own
    const int quickTop = stripHeaderHeight(r);
    // Turning a light on must not push them out.
    quick = quickTop + QuickSettings::menuMaxHeight(r) + rule <= sheetTop;
    const int room = sheetTop - quickTop - rule;
    dimTop = quickTop + (quick ? QuickSettings::menuHeight(r, room) : 0) + rule;
    readerPaper(r, ::Rect(0, 0, W, dimTop));
    themeDottedHLine(r, 0, dimTop - rule, W, rule);
    const StripRow row = stripRow(r, sheet_.here, /*withMessage=*/true, /*battery=*/quick);
    if (quick) {
      quick_.setMenuPlace(quickTop, room);
      quick_.draw();
    }
    for (int i = 0; i < sheet_.count; ++i) {
      Item& it = sheet_.items[i];
      if (it.kind != Kind::Header) continue;
      const ::Rect& rc = row.place[static_cast<int>(it.place)];
      it.rect = box(rc.x, rc.y, rc.width, rc.height);
    }
  }

  // Sheet.
  readerPaper(r, ::Rect(0, sheetTop, W, r.getScreenHeight() - sheetTop));
  if (menuFootShown) menuFoot(r, r.getScreenHeight() - foot, sheet_.foot);
  themeDottedHLine(r, 0, sheetTop, W, rule);
  if (sub) {
    const ::Rect header(l, sheetTop + subY, rowW, subH);
    readerSubHeader(r, header, sheet_.title.c_str(), sheet_.titleValue.empty() ? nullptr : sheet_.titleValue.c_str());
    const ::Rect back = readerBackRect(r, header);
    // Back chevron target: the first Back item (there is one per sub-sheet).
    for (int i = 0; i < sheet_.count; ++i) {
      if (sheet_.items[i].kind == Kind::Back) {
        sheet_.items[i].rect = box(back.x, back.y, back.width, back.height);
        break;
      }
    }
    // Tabs, in the last columns of the strip, or before a pager that is in this row.
    int tabs = 0;
    int shift = 0;
    for (int i = 0; i < sheet_.count; ++i) {
      tabs += sheet_.items[i].kind == Kind::Tab;
      if (compactPager && sheet_.items[i].kind == Kind::Pager) shift = W - sheet_.items[i].rect.x;
    }
    const int tabW = stripColumnX(r, 2) - stripColumnX(r, 1);
    for (int i = 0, tab = 0; i < sheet_.count; ++i) {
      Item& it = sheet_.items[i];
      if (it.kind != Kind::Tab) continue;
      const int middle = shift > 0 ? W - shift - tabW * (2 * (tabs - tab) - 1) / 2
                                   : stripIconX(r, navstrip::COUNT - tabs + tab);
      it.rect = box(middle - tabW / 2, header.y, std::min(tabW, W - middle + tabW / 2), back.height);
      menuIcon(r, middle, header.y + back.height / 2, *it.icon, it.on);
      ++tab;
    }
  }

  for (int i = 0; i < sheet_.count; ++i) {
    Item& it = sheet_.items[i];
    if (it.kind == Kind::Header || it.kind == Kind::Back || it.kind == Kind::Tab) continue;
    it.rect.y = static_cast<int16_t>(it.rect.y + sheetTop);
    const ::Rect rc = asRect(it.rect);
    switch (it.kind) {
      case Kind::Tile:
        if (it.label.empty() && it.icon) {
          int start = i, end = i;
          while (start > 0 && sheet_.items[start - 1].kind == Kind::Tile) --start;
          while (end + 1 < sheet_.count && sheet_.items[end + 1].kind == Kind::Tile) ++end;
          menuIcon(r, iconX(r, i - start, end - start + 1), rc.y + rc.height / 2, *it.icon, it.on);
          break;
        }
        menuCell(r, rc, it.icon, it.label.c_str(), it.on);
        break;
      case Kind::Row:
      case Kind::Toggle: {
        const bool toggle = it.kind == Kind::Toggle;
        if (it.detail && *it.detail) {
          readerDetailRow(r, rc, it.label.c_str(), it.value.c_str(), it.detail, toggle, it.on, it.divider, it.child);
          break;
        }
        readerRow(r, rc, it.label.c_str(), toggle ? nullptr : it.value.c_str(), it.divider, it.child);
        if (toggle) readerToggle(r, readerToggleRect(r, rc), it.on);
        break;
      }
      case Kind::Radio:
        readerRadioRow(r, rc, it.label.c_str(), it.value.c_str(), it.icon, it.on, it.divider);
        break;
      case Kind::Pager:
        readerPager(r, rc, it.label.c_str(), it.enabled, it.enabled2, compactPager);
        break;
      case Kind::Slider:
        readerSlider(r, rc, it.label.c_str(), it.value.c_str(), it.level, it.divider);
        break;
      case Kind::Button:
        readerButton(r, rc, it.icon, it.label.c_str());
        break;
      case Kind::Segment:
        readerSegment(r, rc, it.label.c_str(), it.on, it.icon);
        break;
      case Kind::NumberField:
        readerNumberField(r, rc, it.label.c_str(), it.on);
        break;
      case Kind::Keypad:
        readerKeypad(r, rc, it.label.c_str());
        break;
      case Kind::Caption:
        readerCaption(r, rc, it.label.c_str());
        break;
      default:
        break;
    }
  }
  // Back chevron is painted with the sub-header; Header items with the band.

  // Touch targets. The page above the sheet (below the header, if any) dismisses.
  quickShown_ = quick;
  if (sheetTop > dimTop) {
    screen.frame().hit(box(0, dimTop, W, sheetTop - dimTop), ACTION_DISMISS, 0, fui::InputTouch);
  }
  for (int i = 0; i < sheet_.count; ++i) {
    const Item& it = sheet_.items[i];
    if (it.kind == Kind::Caption || (overPage && it.kind == Kind::Header)) continue;
    if (it.kind == Kind::Pager) {
      const ::Rect prev = readerPagerPrevRect(r, asRect(it.rect), compactPager);
      const ::Rect next = readerPagerNextRect(r, asRect(it.rect), compactPager);
      screen.frame().hit(box(prev.x, prev.y, prev.width, prev.height), ACTION_ITEM, i * 4, fui::InputTouch);
      screen.frame().hit(box(next.x, next.y, next.width, next.height), ACTION_ITEM, i * 4 + 1, fui::InputTouch);
    } else if (it.kind == Kind::Slider) {
      ::Rect minus, track, plus;
      readerSliderRects(r, asRect(it.rect), minus, track, plus);
      screen.frame().hit(box(minus.x, minus.y, minus.width, minus.height), ACTION_ITEM, i * 4, fui::InputTouch);
      screen.frame().hit(box(plus.x, plus.y, plus.width, plus.height), ACTION_ITEM, i * 4 + 1, fui::InputTouch);
      screen.frame().hit(box(track.x, track.y, track.width, track.height), ACTION_ITEM, i * 4 + 2,
                         fui::InputTouch | fui::InputDrag);
    } else if (it.kind == Kind::NumberField) {
      // Only the clear button takes a tap; the field itself does nothing.
      if (it.on) {
        const ::Rect clear = readerNumberClearRect(r, asRect(it.rect));
        screen.frame().hit(box(clear.x, clear.y, clear.width, clear.height), ACTION_ITEM, i * 4, fui::InputTouch);
      }
    } else if (it.kind == Kind::Keypad) {
      for (int key = 0; key < 12; ++key) {
        const ::Rect kr = readerKeypadKeyRect(r, asRect(it.rect), key);
        screen.frame().hit(box(kr.x, kr.y, kr.width, kr.height), ACTION_KEY, i * 16 + key, fui::InputTouch);
      }
    } else {
      screen.frame().hit(it.rect, ACTION_ITEM, i * 4, fui::InputTouch);
    }
  }

  if (sheet_.cursor >= 0 && sheet_.cursor < sheet_.count) {
    const Item& it = sheet_.items[sheet_.cursor];
    readerFocus(r, asRect(it.rect));
  }
}
