#include "ConnectionActivity.h"

#include <GfxRenderer.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include "ConnectionText.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "activities/wiki/LocalStrip.h"
#include "components/InputFeedback.h"
#include "components/StatusMessage.h"
#include "components/UITheme.h"
#include "components/icons/uiIcons.h"
#include "mail/MailSync.h"
#include "mail/Mailbox.h"
#include "util/ShortDate.h"

namespace {
// Design px.
constexpr int ROW = 44;
constexpr int SIDE = 16;

bool contains(const Rect& r, const int x, const int y) {
  return x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height;
}
}  // namespace

void ConnectionActivity::onEnter() {
  Activity::onEnter();
  requestUpdate();
}

bool ConnectionActivity::canConnect() const {
  const auto& one = connections_.at(index());
  return one.type == connections::Connection::Type::Mail && connections_.active(index()) && mailbox_.has(one.address);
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
    changed_();
  }
  requestUpdate();
}

void ConnectionActivity::connect() {
  auto screen = mailsync::screen(renderer, mappedInput, mailbox_, mailsync::What::All, connections_.at(index()).address);
  if (!screen) {
    LOG_ERR("CONN", "OOM: mail");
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
  if (server) {
    line(StrId::STR_CONNECTIONS_GETS, connections::gets(connection));
  } else if (const std::string mails = connections::mails(connection, mailbox_); !mails.empty()) {
    line(StrId::STR_MAIL, mails);
  }

  StrId title = StrId::STR_NONE_OPT;
  StrId body = StrId::STR_NONE_OPT;
  switch (state.problem) {
    case connections::Problem::NoAnswer:
      title = StrId::STR_MAIL_NO_SERVER;
      body = StrId::STR_MAIL_NO_SERVER_BODY;
      break;
    case connections::Problem::Refused:
      title = StrId::STR_MAIL_REFUSED;
      body = StrId::STR_MAIL_REFUSED_BODY;
      break;
    case connections::Problem::NotPossible:
      title = StrId::STR_MAIL_NOT_POSSIBLE;
      body = StrId::STR_MAIL_NOT_POSSIBLE_BODY;
      break;
    case connections::Problem::Card:
      title = StrId::STR_SD_CARD_ERROR;
      body = StrId::STR_MAIL_CARD_BODY;
      break;
    case connections::Problem::None:
      if (server) {
        title = StrId::STR_CONNECTIONS_NO_SERVERS;
        body = StrId::STR_CONNECTIONS_NO_SERVERS_BODY;
      }
      break;
  }
  if (title != StrId::STR_NONE_OPT) {
    const Rect content = UITheme::getContentArea(renderer);
    drawStatusMessage(renderer, Rect(row.x, row.y, row.width, content.y + content.height - row.y), I18N.get(title),
                      I18N.get(body));
  }
  renderer.displayBuffer();
}
