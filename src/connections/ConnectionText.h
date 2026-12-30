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
std::string note(const Connection& connection, const State& state, Mailbox& mailbox);
// "212 mails, 3 new"; empty for mails of another address.
std::string mails(const Connection& connection, Mailbox& mailbox);

}  // namespace connections
