#include "ContentMenu.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>

#include "MappedInputManager.h"
#include "UiFontIds.h"
#include "activities/ActivityManager.h"
#include "activities/RenderLock.h"
#include "fontIds.h"

namespace {
constexpr int ID_PLACE = 1;  // + navstrip::Place
constexpr int ID_PREVIOUS = ID_PLACE + navstrip::COUNT;
constexpr int ID_NEXT = ID_PREVIOUS + 1;
constexpr int ID_BACK = ID_NEXT + 1;
constexpr int ID_TILE = ID_BACK + 1;  // + tile
constexpr int ID_ROW = ID_TILE + 10;  // + row

constexpr int CAPTION_HEIGHT = 52;         // design px, with the space around it
constexpr int LABEL_FONT = UI_10_FONT_ID;  // of kaftReaderRow
constexpr int VALUE_FONT = UI_VALUE_FONT_ID;
constexpr int ROW_PAD = 16;

int rowTextWidth(const GfxRenderer& r) {
  int top = 0, right = 0, bottom = 0, left = 0;
  r.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  return r.getScreenWidth() - left - right - 2 * designToLogical(r, ROW_PAD);
}

bool fitsBeside(const GfxRenderer& r, const std::string& label, const std::string& value) {
  return r.getTextWidth(LABEL_FONT, label.c_str(), EpdFontFamily::BOLD) + designToLogical(r, ROW_PAD) +
             r.getTextWidth(VALUE_FONT, value.c_str(), EpdFontFamily::BOLD) <=
         rowTextWidth(r);
}
}  // namespace

int ContentMenu::rowsPerPage() const {
  const int count = static_cast<int>(sheet_.rows.size());
  const int rowHeight = ReaderToolbarUi::rowHeight(renderer_, ReaderToolbarUi::Item{});
  const int caption = sheet_.caption.empty() ? 0 : designToLogical(renderer_, CAPTION_HEIGHT);
  const int rest = caption + (sheet_.tiles.empty() ? 0 : ReaderToolbarUi::tileRowHeight(renderer_));
  if (count * rowHeight <= ReaderToolbarUi::bandRowBudget(renderer_, false) - rest) return std::max(1, count);
  // The fewest pages, filled evenly.
  constexpr int ITEMS = ReaderToolbarUi::kMaxItems - navstrip::COUNT - 3;  // back, pager, caption
  const int fit = std::clamp((ReaderToolbarUi::bandRowBudget(renderer_, true) - rest) / rowHeight, 1, ITEMS);
  const int pages = (count + fit - 1) / fit;
  return (count + pages - 1) / pages;
}

ReaderToolbarUi::Item ContentMenu::itemOf(const Row& row) const {
  ReaderToolbarUi::Item item;
  item.label = row.label;
  item.child = row.child;
  if (sheet_.overContent && !fitsBeside(renderer_, row.label, row.value)) {
    item.detail = row.value.c_str();  // sheet_ keeps it
  } else {
    item.value = row.value;
  }
  return item;
}

// A row holds three lines below its label. What is left goes on in rows with the same label.
void ContentMenu::wrapRows() {
  constexpr size_t LINES = 3;
  constexpr int MAX_LINES = 100;
  std::vector<Row> rows;
  for (Row& row : sheet_.rows) {
    if (fitsBeside(renderer_, row.label, row.value)) {
      rows.push_back(std::move(row));
      continue;
    }
    const auto lines = renderer_.wrappedText(LABEL_FONT, row.value.c_str(), rowTextWidth(renderer_), MAX_LINES);
    for (size_t i = 0; i < lines.size(); i += LINES) {
      Row part = row;
      part.value.clear();
      for (size_t j = i; j < std::min(i + LINES, lines.size()); ++j) {
        if (j > i) part.value += ' ';
        part.value += lines[j];
      }
      rows.push_back(std::move(part));
    }
  }
  sheet_.rows = std::move(rows);
}

// Where each page starts, and after the last one the number of rows.
void ContentMenu::layOut() {
  const int count = static_cast<int>(sheet_.rows.size());
  pageStarts_.assign(1, 0);
  top_ = 0;
  if (!sheet_.overContent) {
    const int each = rowsPerPage();
    for (int at = each; at < count; at += each) pageStarts_.push_back(at);
    pageStarts_.push_back(count);
    return;
  }
  wrapRows();
  const int all = static_cast<int>(sheet_.rows.size());
  std::vector<int> heights;
  int total = 0;
  for (const Row& row : sheet_.rows) {
    heights.push_back(ReaderToolbarUi::rowHeight(renderer_, itemOf(row)));
    total += heights.back();
  }
  const int room = ReaderToolbarUi::rowBudget(renderer_, false);
  const bool paged = total > room;
  const int pager = paged ? ReaderToolbarUi::rowHeight(renderer_, ReaderToolbarUi::Item{}) : 0;
  int used = 0;
  int tallest = 0;
  for (int i = 0; i < all; ++i) {
    if (paged && i > pageStarts_.back() && used + heights[i] > room - pager) {
      pageStarts_.push_back(i);
      used = 0;
    }
    used += heights[i];
    tallest = std::max(tallest, used);
  }
  pageStarts_.push_back(all);
  int top = 0, right = 0, bottom = 0, left = 0;
  renderer_.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  top_ = renderer_.getScreenHeight() - tallest - pager - std::max(0, bottom);
}

void ContentMenu::open(Sheet sheet) {
  auto ui = makeUniqueNoThrow<ReaderToolbarUi>(renderer_);
  if (!ui) {
    LOG_ERR("MENU", "OOM: menu");
    return;
  }
  ui->begin();
  RenderLock lock;
  sheet_ = std::move(sheet);
  layOut();
  page_ = 0;
  while (page_ + 1 < pages() && pageStarts_[page_ + 1] <= sheet_.current) ++page_;
  ui_ = std::move(ui);
}

void ContentMenu::close() {
  RenderLock lock;
  ui_.reset();
  sheet_ = Sheet();
}

void ContentMenu::setTileOn(const size_t tile, const bool on) {
  RenderLock lock;
  if (tile < sheet_.tiles.size()) sheet_.tiles[tile].on = on;
}

void ContentMenu::saveView(const JsonObject out) const {
  out["page"] = page_;
  if (ui_) out["cursor"] = ui_->sheet().cursor;
}

void ContentMenu::restoreView(const JsonObjectConst in) {
  if (!isOpen()) return;
  RenderLock lock;
  page_ = std::clamp(in["page"] | 0, 0, pages() - 1);
  ui_->sheet().cursor = in["cursor"] | -1;
}

void ContentMenu::release() {
  if (kept_) renderer_.discardStoredBwBuffer();
  kept_ = clean_ = false;
}

void ContentMenu::turn(const int delta) {
  RenderLock lock;
  page_ = std::clamp(page_ + delta, 0, pages() - 1);
  ui_->sheet().cursor = -1;
}

ContentMenu::Choice ContentMenu::handleInput(Activity& host, MappedInputManager& input) {
  using B = MappedInputManager::Button;
  Choice choice;
  if (!isOpen()) return choice;
  choice.handled = true;

  const auto routed = ui_->route(input);
  if (routed.quick != QuickSettings::Result::None) {
    choice.handled = routed.quick != QuickSettings::Result::Used;
    if (QuickSettings::opensScreen(routed.quick)) {
      {
        RenderLock lock;
        release();
      }
      QuickSettings::openScreen(host, routed.quick, renderer_, input);
    }
    return choice;
  }
  int id = routed.id;
  if (!routed.routed && input.wasReleased(B::Back)) id = sheet_.title.empty() ? ReaderToolbarUi::kDismiss : ID_BACK;
  if (id == ReaderToolbarUi::kDismiss || input.wasSwipe() == MappedInputManager::SwipeDir::Down) {
    close();
    return choice;
  }
  if (id == 0) {
    if (routed.routed) {
      choice.handled = false;  // a finger landed or left; the gray of a press is not the host's to draw
      return choice;
    }
    const bool next = input.wasReleased(B::NavNext);
    if (next || input.wasReleased(B::NavPrevious)) {
      RenderLock lock;
      ui_->moveCursor(next ? 1 : -1);
      return choice;
    }
    if (input.wasReleased(B::Confirm)) id = ui_->cursorId();
  }
  if (id >= ID_ROW) {
    const int row = id - ID_ROW;
    choice.row = sheet_.rows[row].id >= 0 ? sheet_.rows[row].id : row;
  } else if (id >= ID_TILE) {
    choice.tile = id - ID_TILE;
  } else if (id == ID_BACK) {
    choice.back = true;
  } else if (id == ID_NEXT || id == ID_PREVIOUS) {
    turn(id == ID_NEXT ? 1 : -1);
  } else if (id >= ID_PLACE) {
    choice.toPlace = true;
    choice.place = static_cast<navstrip::Place>(id - ID_PLACE);
  } else {
    choice.handled = false;  // nothing to redraw for
  }
  return choice;
}

void ContentMenu::leaveFor(const navstrip::Place place) {
  {
    RenderLock lock;
    release();  // the next screen paints the framebuffer
  }
  activityManager.goToPlace(place);
}

bool ContentMenu::pageReady(const bool unchanged) {
  const bool inFrame = clean_ && isOpen() && cleanVisit_ == activityManager.visit();
  clean_ = false;
  erased_ = false;
  if (!unchanged) {
    release();
    return false;
  }
  if (!kept_) return inFrame;
  // No resync: the glass still shows the menu, and the next refresh has to erase it.
  renderer_.restoreBwBuffer(/*resyncPanelBaseline=*/false);
  kept_ = false;
  erased_ = true;
  return true;
}

void ContentMenu::finishFrame() {
  if (!isOpen()) {
    clean_ = true;
    cleanVisit_ = activityManager.visit();
    return;
  }
  kept_ = renderer_.storeBwBuffer();
  buildSheet();
  ui_->render();
}

void ContentMenu::show() {
  if (isOpen() || erased_) {
    renderer_.displayMenu();
  } else {
    renderer_.displayBuffer();
  }
}

void ContentMenu::buildSheet() {
  using Kind = ReaderToolbarUi::Kind;
  auto& sheet = ui_->sheet();
  sheet.clear();
  sheet.overPage = sheet_.overContent;
  if (!sheet.overPage) sheet.addStrip(here_, ID_PLACE);
  sheet.foot = sheet_.foot;
  sheet.footRight = sheet_.footRight;
  sheet.titleFoot = sheet_.titleFoot;
  if (!sheet_.title.empty()) {
    sheet.sub = true;
    sheet.title = sheet_.title;
    sheet.backId = ID_BACK;
    sheet.add(Kind::Back, ID_BACK);
  }
  for (size_t i = 0; i < sheet_.tiles.size(); ++i) {
    auto& tile = sheet.add(Kind::Tile, ID_TILE + static_cast<int>(i));
    tile.icon = sheet_.tiles[i].icon;
    tile.label = sheet_.tiles[i].label;
    tile.on = sheet_.tiles[i].on;
  }
  for (int i = pageStarts_[page_]; i < pageStarts_[page_ + 1]; ++i) {
    auto& row = sheet.add(Kind::Row, ID_ROW + i);
    row = itemOf(sheet_.rows[i]);
    row.id = ID_ROW + i;
  }
  if (pages() > 1) {
    auto& pager = sheet.add(Kind::Pager, ID_PREVIOUS);
    pager.id2 = ID_NEXT;
    char text[32];
    snprintf(text, sizeof(text), tr(STR_PAGE_OF), page_ + 1, pages());
    pager.label = text;
    pager.enabled = page_ > 0;
    pager.enabled2 = page_ + 1 < pages();
  }
  if (!sheet_.caption.empty()) sheet.add(Kind::Caption, 0).label = sheet_.caption;
}
