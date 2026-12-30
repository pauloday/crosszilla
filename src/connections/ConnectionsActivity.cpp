#include "ConnectionsActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "ConnectionActivity.h"
#include "ConnectionFilesActivity.h"
#include "ConnectionText.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "components/FocusVisibility.h"
#include "components/InputFeedback.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "mail/MailSync.h"
#include "mail/Mailbox.h"

namespace {
// Design px.
constexpr int ROW = 57;
constexpr int DOUBLE_LINE = 3;  // under the file, from one dotted line to the other
constexpr int SIDE = 16;
constexpr int CHECK_TAP = 46;  // from the side of the screen

constexpr int STEP_FILES = 1;
constexpr int STEP_DETAILS = 2;

bool contains(const Rect& r, const int x, const int y) {
  return r.width > 0 && x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}
}  // namespace

void ConnectionsActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

ConnectionsActivity::Layout ConnectionsActivity::layout() const {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  Layout at;
  const Rect content = UITheme::getContentArea(renderer);
  const Rect header = UITheme::getHeaderRect(renderer);
  int bottom = content.y + content.height;
  if (renderer.getScreenHeight() > renderer.getScreenWidth()) {
    const int height = localstrip::height(renderer);
    bottom = renderer.getScreenHeight() - height;
    at.strip = Rect(0, bottom, renderer.getScreenWidth(), height);
  }
  at.rowHeight = D(ROW);
  at.file = Rect(content.x, header.y + header.height, content.width, at.rowHeight);
  const int top = at.file.y + at.file.height + D(DOUBLE_LINE);
  at.list = Rect(content.x, top, content.width, std::max(1, bottom - top));
  at.rows = std::max(1, at.list.height / at.rowHeight);
  if (connections_.count() > at.rows) {
    at.paged = true;
    at.list.height -= ListPager::height(renderer);
    at.rows = std::max(1, at.list.height / at.rowHeight);
    at.rowHeight = at.list.height / at.rows;
  }
  return at;
}

bool ConnectionsActivity::canConnect() const { return connections_.mail() >= 0; }

void ConnectionsActivity::openFiles() {
  auto screen = makeUniqueNoThrow<ConnectionFilesActivity>(renderer, mappedInput, connections_);
  if (!screen) {
    LOG_ERR("CONN", "OOM: files");
    return;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_FILES, {}});
  startActivityForResult(std::move(screen), [this](const ActivityResult& result) {
    if (!result.isCancelled) {
      RenderLock lock(*this);
      changed_();
      top_ = cursor_ = 0;
    }
    requestUpdate();
  });
}

bool ConnectionsActivity::openDetails(const std::string& name) {
  if (connections_.find(name) < 0) return false;
  auto screen = makeUniqueNoThrow<ConnectionActivity>(renderer, mappedInput, connections_, mailbox_, name, changed_);
  if (!screen) {
    LOG_ERR("CONN", "OOM: details");
    return false;
  }
  noteStep({screenstate::Step::Kind::Action, STEP_DETAILS, name});
  startActivityForResult(std::move(screen), [this](const ActivityResult&) { requestUpdate(); });
  return true;
}

bool ConnectionsActivity::repeat(const screenstate::Step& step, const std::string&) {
  if (step.kind != screenstate::Step::Kind::Action) return false;
  if (step.index == STEP_DETAILS) return openDetails(step.what);
  if (step.index != STEP_FILES) return false;
  openFiles();
  return true;
}

void ConnectionsActivity::connect() {
  auto screen = mailsync::screen(renderer, mappedInput, mailbox_, mailsync::What::All);
  if (!screen) {
    LOG_ERR("CONN", "OOM: mail");
    return;
  }
  startActivityForResult(std::move(screen), [this](const ActivityResult&) { requestUpdate(); });
}

void ConnectionsActivity::toggle(const int index) {
  {
    RenderLock lock(*this);
    connections_.toggle(index);
    changed_();
  }
  requestUpdate();
}

void ConnectionsActivity::turn(const int pages) {
  const Layout at = layout();
  {
    RenderLock lock(*this);
    const int to = top_ + pages * at.rows;
    if (to < 0 || to >= connections_.count()) return;
    top_ = to;
    cursor_ = top_ + 1;
  }
  requestUpdate();
}

void ConnectionsActivity::handleTap(const int x, const int y) {
  const Layout at = layout();
  if (canConnect() && contains(stripActionCell(renderer), x, y)) {
    haptic_feedback::touchAction();
    connect();
  } else if (contains(at.strip, x, y)) {
    haptic_feedback::touchAction();
    const auto button = localstrip::at(at.strip, x);
    if (button != localstrip::Button::Connections) leave_(button);
    finish();
  } else if (contains(at.file, x, y)) {
    if (connections_.file().name.empty()) return;
    haptic_feedback::touchAction();
    openFiles();
  } else if (contains(at.list, x, y)) {
    const int row = top_ + (y - at.list.y) / at.rowHeight;
    if (row >= std::min(connections_.count(), top_ + at.rows)) return;
    haptic_feedback::touchAction();
    if (x < at.list.x + designToLogical(renderer, CHECK_TAP)) {
      toggle(row);
    } else {
      openDetails(connections_.at(row).name);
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
      top_ = row;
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
  const bool next = mappedInput.wasPressed(B::NavNext);
  if (next || mappedInput.wasPressed(B::NavPrevious)) {
    {
      const int rows = layout().rows;
      RenderLock lock(*this);
      cursor_ = std::clamp(cursor_ + (next ? 1 : -1), 0, connections_.count());
      top_ = std::max(0, cursor_ - 1) / rows * rows;
    }
    requestUpdate();
    return;
  }
  if (!mappedInput.wasReleased(B::Confirm)) return;
  if (cursor_ == 0 && !connections_.file().name.empty()) {
    openFiles();
  } else if (cursor_ > 0 && cursor_ <= connections_.count()) {
    openDetails(connections_.at(cursor_ - 1).name);
  }
}

void ConnectionsActivity::render(RenderLock&&) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const Layout at = layout();
  const auto& file = connections_.file();
  const bool cursor = !focusvis::hidden();
  renderer.clearScreen();
  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer), tr(STR_CONNECTIONS), nullptr, /*backButton=*/false,
                 /*battery=*/true);
  if (canConnect()) stripAction(renderer, icon_k_refresh_cw);
  if (at.strip.width > 0) localstrip::draw(renderer, at.strip, localstrip::Button::Connections);
  pager_.hide();
  if (file.name.empty()) {
    GUI.drawEmptyState(renderer, Rect(at.file.x, at.file.y, at.file.width, at.list.y + at.list.height - at.file.y),
                       Theme::EmptyIcon::SdCard, tr(STR_CONNECTIONS_NONE), tr(STR_CONNECTIONS_NONE_BODY));
    renderer.displayBuffer();
    return;
  }

  const std::string about = connections::summary(file);
  Theme::ListRowSpec row;
  row.title = file.name.c_str();
  row.description = about.c_str();
  row.descriptionLines = 1;
  row.compact = true;
  row.markColumn = true;
  row.trailingIcon = UIIcon::Next;
  GUI.drawRowListRow(renderer, at.file, row, cursor && cursor_ == 0);
  const auto middle = [&](const Rect& cell) { return cell.y + (cell.height - D(1) - D(CHECK_BOX)) / 2; };
  drawMaskArt(renderer, icon_k_file_text, UI_ICON_SRC, at.file.x + D(SIDE), middle(at.file), D(CHECK_BOX), true);
  themeDottedHLine(renderer, at.file.x, at.list.y - D(1), at.file.width, D(1));
  inputfeedback::target(renderer, at.file);

  std::vector<int> tops;
  for (int i = top_; i < std::min(connections_.count(), top_ + at.rows); ++i) {
    const Rect cell(at.list.x, at.list.y + (i - top_) * at.rowHeight, at.list.width, at.rowHeight);
    tops.push_back(cell.y);
    const auto& state = connections_.state(i);
    const std::string address = connections::about(connections_.at(i));
    const std::string last = connections::lastConnected(state);
    const std::string note = connections::note(connections_.at(i), state, mailbox_);
    Theme::ListRowSpec spec;
    spec.title = connections_.at(i).name.c_str();
    spec.description = address.c_str();
    spec.descriptionLines = 1;
    spec.value = last.c_str();
    spec.inkValue = true;
    spec.note = note.c_str();
    spec.noteBold = state.problem != connections::Problem::None;
    spec.compact = true;
    spec.markColumn = true;
    GUI.drawRowListRow(renderer, cell, spec, cursor && cursor_ == i + 1);
    drawCheckBox(renderer, cell.x + D(SIDE), middle(cell), state.on);
    const int check = D(CHECK_TAP);
    inputfeedback::target(renderer, Rect(cell.x, cell.y, check, cell.height));
    inputfeedback::target(renderer, Rect(cell.x + check, cell.y, cell.width - check, cell.height));
  }
  if (at.paged) {
    pager_.setRowTops(std::move(tops));
    pager_.setPages(ListPages::even(connections_.count(), at.rows));
    pager_.draw(renderer,
                Rect(at.list.x, at.list.y, at.list.width, at.list.height + ListPager::height(renderer)),
                top_ / at.rows);
  }
  renderer.displayBuffer();
}
