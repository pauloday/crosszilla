#pragma once

#include <I18n.h>

#include <string>

#include "Connections.h"

class Mailbox;

// What the screens of the connections say.
namespace connections {

// "4 connections", or "Line 7 is missing an address".
std::string summary(const Connections::File& file);
// The address, or what a server is asked for: "Texts, sites, wikis".
std::string about(const Connection& connection);
std::string gets(const Connection& connection);
// "Today, 10:02", "27 Dec", "Never".
std::string lastConnected(const State& state);
// The problem in a few words, or "3 new".
std::string note(const Connections& all, int index, Mailbox& mailbox);
// "212 mails, 3 new"; empty when there are none.
std::string mails(const Connections& all, int index, Mailbox& mailbox);
// A problem in full.
struct Words {
  StrId title = StrId::STR_NONE_OPT;
  StrId body = StrId::STR_NONE_OPT;
};
Words words(Problem problem, Connection::Type type);

}  // namespace connections
