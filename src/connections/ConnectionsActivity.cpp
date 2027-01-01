#include "ConnectionsActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "ConnectScreen.h"
#include "ConnectionActivity.h"
#include "ConnectionText.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "NewConnectionActivity.h"
#include "activities/wiki/WikiSources.h"
#include "components/FocusVisibility.h"
#include "components/InputFeedback.h"
#include "components/UITheme.h"
#include "components/icons/controlCenterIcons.h"
#include "components/icons/uiIcons.h"

namespace {
// Design px.
constexpr int ROW = 57;
constexpr int FILE_ROW = 44;
constexpr int DOUBLE_LINE = 3;  // above a file, from one dotted line to the other
constexpr int SIDE = 16;
constexpr int CHECK_TAP = 46;  // from the side of the screen

constexpr int STEP_NEW = 1;
constexpr int STEP_DETAILS = 2;

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}
}  // namespace

ConnectionsActivity::ConnectionsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, WikiSources& sources,
                                         std::function<void(localstrip::Button)> leave)
    : Activity("Connections", renderer, mappedInput),
      sources_(sources),
      connections_(sources.connections()),
      mailbox_(*sources.mailbox()),
      leave_(std::move(leave)) {}

void ConnectionsActivity::onEnter() {
  Activity::onEnter();
  {
    RenderLock lock(*this);
    listRows();
  }
  requestUpdate();
}

void ConnectionsActivity::listRows() {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  rows_.clear();
  const auto& files = connections_.files();
  for (int f = 0; f < static_cast<int>(files.size()); ++f) {
    Row row;
    row.file = f;
    row.gap = !rows_.empty() && rows_.back().connection >= 0;
    row.height = D(files[f].mistake == connections::Mistake::None ? FILE_ROW : ROW) + (row.gap ? D(DOUBLE_LINE) : 0);
    rows_.push_back(row);
    if (!files[f].on) continue;
    for (int i = 0; i < files[f].count; ++i) {
      Row one;
      one.file = f;
      one.connection = files[f].first + i;
      one.height = D(ROW);
      rows_.push_back(one);
    }
  }
  cursor_ = std::clamp(cursor_, 0, std::max(0, static_cast<int>(rows_.size()) - 1));
}

ConnectionsActivity::Layout ConnectionsActivity::layout() const {
  Layout at;
  const Rect content = UITheme::getContentArea(renderer);
  const Rect header = UITheme::getHeaderRect(renderer);
  int bottom = content.y + content.height;
  if (renderer.getScreenHeight() > renderer.getScreenWidth()) {
    const int height = localstrip::height(renderer);
    bottom = renderer.getScreenHeight() - height;
    at.strip = Rect(0, bottom, renderer.getScreenWidth(), height);
  }
  const int top = header.y + header.height;
  at.list = Rect(content.x, top, content.width, std::max(1, bottom - top));
  const int count = static_cast<int>(rows_.size());
  const auto heightOf = [this](const int from, const int to) {
    int height = 0;
    for (int i = from; i < to; ++i) height += rows_[i].height;
    return height;
  };
  if (heightOf(0, count) <= at.list.height) {
    at.pages = ListPages::from(count, {0});
    return at;
  }
  // A file stays on one page with its connections where they fit on one.
  at.list.height = std::max(1, at.list.height - localstrip::pagerHeight(renderer));
  std::vector<int> starts = {0};
  for (int i = 0; i < count;) {
    int end = i + 1;
    while (end < count && rows_[end].connection >= 0) ++end;
    if (i > starts.back() && heightOf(starts.back(), end) > at.list.height) starts.push_back(i);
    for (int k = i + 1; k < end; ++k) {
      if (heightOf(starts.back(), k + 1) > at.list.height) starts.push_back(k);
    }
    i = end;
  }
  at.pages = ListPages::from(count, std::move(starts));
  return at;
}

void ConnectionsActivity::openNew() {
  auto screen = makeUniqueNoThrow<NewConnectionActivity>(renderer, mappedInput, connections_,
                                                         [this] { sources_.useConnections(); });
  if (!screen) {
    LOG_ERR("CONN", "OOM: new connection");
    return;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_NEW, {}});
  startActivityForResult(std::move(screen), [this](const ActivityResult& result) {
    {
      RenderLock lock(*this);
      listRows();
      // To the new one.
      const auto* made = std::get_if<KeyboardResult>(&result.data);
      const int index = result.isCancelled || !made ? -1 : connections_.find(made->text);
      for (int i = 0; index >= 0 && i < static_cast<int>(rows_.size()); ++i) {
        if (rows_[i].connection != index) continue;
        cursor_ = i;
        page_ = layout().pages.of(i);
      }
    }
    requestUpdate();
  });
}

bool ConnectionsActivity::openDetails(const std::string& key) {
  if (connections_.find(key) < 0) return false;
  auto screen = makeUniqueNoThrow<ConnectionActivity>(renderer, mappedInput, sources_, key);
  if (!screen) {
    LOG_ERR("CONN", "OOM: details");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_DETAILS, key});
  startActivityForResult(std::move(screen), [this](const ActivityResult&) { requestUpdate(); });
  return true;
}

bool ConnectionsActivity::repeat(const screenstate::Step& step, const std::string&) {
  if (step.kind != screenstate::Step::Kind::Action) return false;
  if (step.index == STEP_DETAILS) return openDetails(step.what);
  if (step.index != STEP_NEW) return false;
  openNew();
  return true;
}

void ConnectionsActivity::connect() {
  auto screen = connections::connectScreen(renderer, mappedInput, sources_);
  if (!screen) {
    LOG_ERR("CONN", "OOM: connect");
    return;
  }
  startActivityForResult(std::move(screen), [this](const ActivityResult&) { requestUpdate(); });
}

void ConnectionsActivity::toggle(const Row& row) {
  {
    RenderLock lock(*this);
    if (row.connection >= 0) {
      connections_.toggle(row.connection);
    } else {
      connections_.toggleFile(row.file);
    }
    sources_.useConnections();
    listRows();
    page_ = std::min(page_, layout().pages.count() - 1);
  }
  requestUpdate();
}

void ConnectionsActivity::turn(const int pages) {
  {
    RenderLock lock(*this);
    const ListPages all = layout().pages;
    const int to = page_ + pages;
    if (to < 0 || to >= all.count()) return;
    page_ = to;
    cursor_ = all.start(to);
  }
  requestUpdate();
}

void ConnectionsActivity::handleTap(const int x, const int y) {
  Layout at;
  bool canConnect;
  {
    RenderLock lock(*this);
    at = layout();
    canConnect = sources_.canConnect();
  }
  if (contains(stripActionCell(renderer, canConnect ? 2 : 1), x, y)) {
    haptic_feedback::touchAction();
    openNew();
  } else if (canConnect && contains(stripActionCell(renderer), x, y)) {
    haptic_feedback::touchAction();
    connect();
  } else if (contains(at.strip, x, y)) {
    haptic_feedback::touchAction();
    const auto button = localstrip::at(at.strip, x);
    if (button != localstrip::Button::Connections) leave_(button);
    finish();
  } else if (contains(at.list, x, y) && !rows_.empty()) {
    int bottom = at.list.y;
    for (int i = at.pages.start(page_); i < at.pages.end(page_); ++i) {
      bottom += rows_[i].height;
      if (y >= bottom) continue;
      const Row row = rows_[i];
      const int check = designToLogical(renderer, CHECK_TAP);
      if (row.connection >= 0) {
        haptic_feedback::touchAction();
        if (x < at.list.x + check) {
          toggle(row);
        } else {
          openDetails(connections_.key(row.connection));
        }
      } else if (connections_.files()[row.file].mistake == connections::Mistake::None &&
                 x >= at.list.x + at.list.width - check) {
        haptic_feedback::touchAction();
        toggle(row);
      }
      return;
    }
  }
}

void ConnectionsActivity::loop() {
  using B = MappedInputManager::Button;
  using Dir = MappedInputManager::SwipeDir;
  int row = 0;
  const auto touch = pager_.handle(renderer, mappedInput, row);
  if (touch != ListPager::Touch::None) {
    if (touch == ListPager::Touch::Turn) {
      RenderLock lock(*this);
      cursor_ = row;
      page_ = layout().pages.of(row);
    }
    if (touch != ListPager::Touch::Taken) requestUpdate();
    return;
  }
  if (mappedInput.wasReleased(B::Back)) {
    finish();
    return;
  }
  int x = 0;
  int y = 0;
  if (mappedInput.wasScreenTapped(x, y)) {
    handleTap(x, y);
    return;
  }
  const Dir swipe = mappedInput.wasSwipe();
  if (swipe != Dir::None) {
    turn(swipe == Dir::Left || swipe == Dir::Up ? 1 : -1);
    return;
  }
  if (rows_.empty()) return;
  const bool next = mappedInput.wasPressed(B::NavNext);
  if (next || mappedInput.wasPressed(B::NavPrevious)) {
    {
      RenderLock lock(*this);
      cursor_ = std::clamp(cursor_ + (next ? 1 : -1), 0, static_cast<int>(rows_.size()) - 1);
      page_ = layout().pages.of(cursor_);
    }
    requestUpdate();
    return;
  }
  if (!mappedInput.wasReleased(B::Confirm)) return;
  const Row chosen = rows_[cursor_];
  if (chosen.connection >= 0) {
    openDetails(connections_.key(chosen.connection));
  } else if (connections_.files()[chosen.file].mistake == connections::Mistake::None) {
    toggle(chosen);
  }
}

void ConnectionsActivity::drawFile(const Row& row, const Rect& cell, const bool cursor) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const auto& file = connections_.files()[row.file];
  const bool mistake = file.mistake != connections::Mistake::None;
  const std::string about = mistake || !file.on ? connections::summary(file) : std::string();
  Theme::ListRowSpec spec;
  spec.title = file.name.c_str();
  spec.markColumn = true;
  spec.inkValue = true;
  spec.divider = false;
  if (mistake) {
    spec.description = about.c_str();
    spec.descriptionLines = 1;
    spec.compact = true;
  } else {
    spec.value = about.c_str();
  }
  const int check = mistake ? 0 : D(CHECK_TAP);
  const int middle = cell.y + (cell.height - D(1) - D(CHECK_BOX)) / 2;
  GUI.drawRowListRow(renderer, Rect(cell.x, cell.y, cell.width - (check > 0 ? check - D(SIDE) + D(6) : 0), cell.height),
                     spec, cursor);
  themeDottedHLine(renderer, cell.x, cell.y + cell.height - D(1), cell.width, D(1));
  drawMaskArt(renderer, icon_k_file_text, UI_ICON_SRC, cell.x + D(SIDE), middle, D(CHECK_BOX), true);
  if (mistake) return;
  drawCheckBox(renderer, cell.x + cell.width - D(SIDE) - D(CHECK_BOX), middle, file.on);
  inputfeedback::target(renderer, Rect(cell.x + cell.width - check, cell.y, check, cell.height));
}

void ConnectionsActivity::drawConnection(const Row& row, const Rect& cell, const bool cursor) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const auto& connection = connections_.at(row.connection);
  const auto& state = connections_.state(row.connection);
  const std::string address = connections::about(connection);
  const std::string last = connections::lastConnected(state);
  const std::string note = connections::note(connections_, row.connection, mailbox_);
  Theme::ListRowSpec spec;
  spec.title = connection.name.c_str();
  spec.description = address.c_str();
  spec.descriptionLines = 1;
  spec.value = last.c_str();
  spec.inkValue = true;
  spec.note = note.c_str();
  spec.noteBold = state.problem != connections::Problem::None;
  spec.compact = true;
  spec.markColumn = true;
  GUI.drawRowListRow(renderer, cell, spec, cursor);
  drawCheckBox(renderer, cell.x + D(SIDE), cell.y + (cell.height - D(1) - D(CHECK_BOX)) / 2, state.on);
  const int check = D(CHECK_TAP);
  inputfeedback::target(renderer, Rect(cell.x, cell.y, check, cell.height));
  inputfeedback::target(renderer, Rect(cell.x + check, cell.y, cell.width - check, cell.height));
}

void ConnectionsActivity::render(RenderLock&&) {
  const Layout at = layout();
  renderer.clearScreen();
  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer), tr(STR_CONNECTIONS), nullptr, /*backButton=*/false,
                 /*battery=*/true);
  stripAction(renderer, icon_cc_plus, sources_.canConnect() ? 2 : 1);
  if (sources_.canConnect()) stripAction(renderer, icon_k_refresh_cw);
  if (at.strip.width > 0) localstrip::draw(renderer, at.strip, localstrip::Button::Connections);
  pager_.hide();
  if (rows_.empty()) {
    GUI.drawEmptyState(renderer, at.list, Theme::EmptyIcon::SdCard, tr(STR_CONNECTIONS_NONE),
                       tr(STR_CONNECTIONS_NONE_BODY));
    renderer.displayBuffer();
    return;
  }

  int y = at.list.y;
  for (int i = at.pages.start(page_); i < at.pages.end(page_); ++i) {
    const Row& row = rows_[i];
    const int gap = row.gap ? designToLogical(renderer, DOUBLE_LINE) : 0;
    if (gap > 0 && y > at.list.y) {
      themeDottedHLine(renderer, at.list.x, y + gap - designToLogical(renderer, 1), at.list.width,
                       designToLogical(renderer, 1));
    }
    const Rect cell(at.list.x, y + gap, at.list.width, row.height - gap);
    const bool cursor = cursor_ == i && !focusvis::hidden();
    if (row.connection >= 0) {
      drawConnection(row, cell, cursor);
    } else {
      drawFile(row, cell, cursor);
    }
    y += row.height;
  }
  if (at.pages.count() > 1) {
    const int line = localstrip::pagerHeight(renderer);
    pager_.setLineHeight(line);
    pager_.setNumbers(false);
    pager_.setPages(at.pages);
    pager_.draw(renderer, Rect(at.list.x, at.list.y, at.list.width, at.list.height + line), page_);
  }
  renderer.displayBuffer();
}
