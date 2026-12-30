#pragma once

#include <cstdint>
#include <string>
#include <vector>

// The text file with the connections of the local internet (docs/data.md): a part for each, its name in brackets, and
// under it lines like "address = home.example".
namespace connections {

struct Connection {
  enum class Type : uint8_t { Mail, Server };
  std::string name;
  Type type = Type::Mail;
  std::string address;
  std::string password;  // of a mail address
  std::string key;       // for a server
  bool texts = false;    // what a server is asked for
  bool sites = false;
  bool wikis = false;
  bool mail = false;
};

enum class Mistake : uint8_t { None, NotUnderstood, NoType, NoAddress, NotAddress, NoPassword, NothingToGet, SameName };

struct Parsed {
  std::vector<Connection> all;  // none when there is a mistake
  Mistake mistake = Mistake::None;
  int line = 0;  // the first one with a mistake, from 1
};

Parsed parse(const std::string& text);

}  // namespace connections
