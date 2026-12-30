#include "ConnectionText.h"

#include <algorithm>
#include <cstdio>

#include "mail/Mailbox.h"
#include "util/ShortDate.h"

namespace connections {

namespace {
std::string counted(const int count, const StrId one, const StrId format) {
  if (count == 1) return I18N.get(one);
  char text[64];
  snprintf(text, sizeof(text), I18N.get(format), std::to_string(count).c_str());
  return text;
}

int unread(const std::string& owner, Mailbox& mailbox) {
  const auto& letters = mailbox.letters();
  return static_cast<int>(std::count_if(letters.begin(), letters.end(),
                                        [&owner](const auto& one) { return !one.read && one.owner == owner; }));
}

std::string fresh(const int count) {
  char text[32];
  snprintf(text, sizeof(text), tr(STR_CONNECTIONS_NEW_FORMAT), count);
  return text;
}
}  // namespace

std::string summary(const Connections::File& file) {
  StrId id = StrId::STR_NONE_OPT;
  switch (file.mistake) {
    case Mistake::None:
      return counted(file.count, StrId::STR_CONNECTIONS_ONE, StrId::STR_CONNECTIONS_COUNT_FORMAT);
    case Mistake::NotUnderstood:
      id = StrId::STR_CONNECTIONS_LINE_UNCLEAR;
      break;
    case Mistake::NoType:
      id = StrId::STR_CONNECTIONS_LINE_TYPE;
      break;
    case Mistake::NoAddress:
      id = StrId::STR_CONNECTIONS_LINE_ADDRESS;
      break;
    case Mistake::NotAddress:
      id = StrId::STR_CONNECTIONS_LINE_NOT_ADDRESS;
      break;
    case Mistake::NoPassword:
      id = StrId::STR_CONNECTIONS_LINE_PASSWORD;
      break;
    case Mistake::NothingToGet:
      id = StrId::STR_CONNECTIONS_LINE_GET;
      break;
    case Mistake::SameName:
      id = StrId::STR_CONNECTIONS_LINE_NAME;
      break;
  }
  char text[96];
  snprintf(text, sizeof(text), I18N.get(id), file.line);
  return text;
}

std::string gets(const Connection& connection) {
  std::string out;
  const auto add = [&out](const bool wanted, const char* word) {
    if (!wanted) return;
    if (!out.empty()) out += ", ";
    out += word;
  };
  add(connection.texts, tr(STR_TEXTS));
  add(connection.sites, tr(STR_SITES));
  add(connection.wikis, tr(STR_CONNECTIONS_WIKIS));
  add(connection.mail, tr(STR_MAIL));
  // Only the first word has a capital.
  for (size_t i = 1; i < out.size(); ++i) {
    if (out[i] >= 'A' && out[i] <= 'Z') out[i] = static_cast<char>(out[i] - 'A' + 'a');
  }
  return out;
}

std::string about(const Connection& connection) {
  return connection.type == Connection::Type::Mail ? connection.address : gets(connection);
}

std::string lastConnected(const State& state) {
  if (state.connected == 0) return tr(STR_CONNECTIONS_NEVER);
  const std::string time = shortdate::of(state.connected);
  // Only a time of today has no day.
  return time.find(':') == std::string::npos ? time : shortdate::withTime(state.connected);
}

std::string note(const Connections& all, const int index, Mailbox& mailbox) {
  switch (all.state(index).problem) {
    case Problem::NoAnswer:
      return tr(STR_MAIL_NO_SERVER);
    case Problem::Refused:
      return all.at(index).type == Connection::Type::Server ? tr(STR_CONNECTIONS_WRONG_KEY)
                                                            : tr(STR_CONNECTIONS_REFUSED);
    case Problem::NotPossible:
      return tr(STR_CONNECTIONS_NOT_POSSIBLE);
    case Problem::Card:
      return tr(STR_SD_CARD_ERROR);
    case Problem::NoZip:
      return tr(STR_CONNECTIONS_NO_ZIP);
    case Problem::None:
      break;
  }
  const int count = unread(all.owner(index), mailbox);
  return count > 0 ? fresh(count) : std::string();
}

std::string mails(const Connections& all, const int index, Mailbox& mailbox) {
  const std::string owner = all.owner(index);
  const auto& letters = mailbox.letters();
  const auto its = std::count_if(letters.begin(), letters.end(), [&owner](const auto& one) { return one.owner == owner; });
  if (its == 0) return {};
  std::string out = counted(static_cast<int>(its), StrId::STR_MAIL_ONE, StrId::STR_MAIL_COUNT_FORMAT);
  const int count = unread(owner, mailbox);
  if (count > 0) out += ", " + fresh(count);
  return out;
}

Words words(const Problem problem, const Connection::Type type) {
  const bool server = type == Connection::Type::Server;
  switch (problem) {
    case Problem::NoAnswer:
      return {StrId::STR_MAIL_NO_SERVER, server ? StrId::STR_CONNECTIONS_NO_ANSWER_BODY : StrId::STR_MAIL_NO_SERVER_BODY};
    case Problem::Refused:
      if (server) return {StrId::STR_CONNECTIONS_WRONG_KEY, StrId::STR_CONNECTIONS_WRONG_KEY_BODY};
      return {StrId::STR_MAIL_REFUSED, StrId::STR_MAIL_REFUSED_BODY};
    case Problem::NotPossible:
      return {StrId::STR_MAIL_NOT_POSSIBLE, StrId::STR_MAIL_NOT_POSSIBLE_BODY};
    case Problem::Card:
      return {StrId::STR_SD_CARD_ERROR, server ? StrId::STR_CONNECTIONS_CARD_BODY : StrId::STR_MAIL_CARD_BODY};
    case Problem::NoZip:
      return {StrId::STR_CONNECTIONS_NO_ZIP, StrId::STR_CONNECTIONS_NO_ZIP_BODY};
    case Problem::None:
      break;
  }
  return {};
}

}  // namespace connections
