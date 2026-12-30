#include "ConnectionActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include "ConnectScreen.h"
#include "ConnectionText.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/wiki/LocalStrip.h"
#include "activities/wiki/WikiSources.h"
#include "components/InputFeedback.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "util/ShortDate.h"

namespace {
// Design px.
constexpr int ROW = 44;
constexpr int SIDE = 16;

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}
}  // namespace

ConnectionActivity::ConnectionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, WikiSources& sources,
                                       std::string key)
    : Activity("Connection", renderer, mappedInput),
      sources_(sources),
      connections_(sources.connections()),
      mailbox_(*sources.mailbox()),
      key_(std::move(key)) {}

void ConnectionActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

bool ConnectionActivity::canConnect() const {
  const auto& one = connections_.at(index());
  return connections_.active(index()) &&
         (one.type == connections::Connection::Type::Server || mailbox_.has(one.address));
}

Rect ConnectionActivity::onRow() const {
  const Rect content = UITheme::getContentArea(renderer);
  const Rect header = UITheme::getHeaderRect(renderer);
  return Rect(content.x, header.y + header.height, content.width, designToLogical(renderer, ROW));
}

void ConnectionActivity::toggle() {
  {
    RenderLock lock(*this);
    connections_.toggle(index());
    sources_.useConnections();
  }
  requestUpdate();
}

void ConnectionActivity::connect() {
  auto screen = connections::connectScreen(renderer, mappedInput, sources_, key_);
  if (!screen) {
    LOG_ERR("CONN", "OOM: connect");
    return;
  }
  startActivityForResult(std::move(screen), [this](const ActivityResult&) { requestUpdate(); });
}

void ConnectionActivity::loop() {
  using B = MappedInputManager::Button;
  if (mappedInput.wasReleased(B::Back)) {
    finish();
    return;
  }
  if (mappedInput.wasReleased(B::Confirm)) {
    toggle();
    return;
  }
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return;
  if (contains(onRow(), x, y)) {
    haptic_feedback::touchAction();
    toggle();
  } else if (canConnect() && contains(stripActionCell(renderer), x, y)) {
    haptic_feedback::touchAction();
    connect();
  }
}

void ConnectionActivity::render(RenderLock&&) {
  const auto D = [this](const int px) { return designToLogical(renderer, px); };
  const auto& connection = connections_.at(index());
  const auto& state = connections_.state(index());
  const bool server = connection.type == connections::Connection::Type::Server;
  renderer.clearScreen();
  GUI.drawHeader(renderer, UITheme::getHeaderRect(renderer), connection.name.c_str(), nullptr, /*backButton=*/true,
                 /*battery=*/true);
  if (canConnect()) stripAction(renderer, icon_k_refresh_cw);

  Rect row = onRow();
  const auto line = [&](const StrId title, const std::string& value) {
    Theme::ListRowSpec spec;
    spec.title = I18N.get(title);
    spec.value = value.c_str();
    spec.inkValue = true;
    GUI.drawRowListRow(renderer, row, spec, false);
    row.y += row.height;
  };
  const int box = D(CHECK_BOX);
  drawCheckBox(renderer, row.x + row.width - D(SIDE) - box, row.y + (row.height - D(1) - box) / 2, state.on);
  inputfeedback::target(renderer, row);
  line(StrId::STR_CONNECTIONS_ON, {});
  line(StrId::STR_CONNECTIONS_ADDRESS, connection.address);
  line(StrId::STR_CONNECTIONS_LAST,
       state.connected == 0 ? std::string(tr(STR_CONNECTIONS_NEVER)) : shortdate::withTime(state.connected));
  if (state.problem != connections::Problem::None) {
    line(StrId::STR_CONNECTIONS_LAST_TRY, shortdate::withTime(state.tried));
  }
  if (server) line(StrId::STR_CONNECTIONS_GETS, connections::gets(connection));
  if (const std::string mails = connections::mails(connections_, index(), mailbox_); !mails.empty()) {
    line(StrId::STR_MAIL, mails);
  }

  const connections::Words wrong = connections::words(state.problem, connection.type);
  if (wrong.title != StrId::STR_NONE_OPT) {
    const Rect content = UITheme::getContentArea(renderer);
    drawStatusMessage(renderer, Rect(row.x, row.y, row.width, content.y + content.height - row.y),
                      I18N.get(wrong.title), I18N.get(wrong.body));
  }
  renderer.displayBuffer();
}
