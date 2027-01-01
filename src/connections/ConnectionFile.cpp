#include "ConnectionFile.h"

#include <algorithm>
#include <cctype>

#include "mail/MailText.h"

namespace connections {

namespace {
std::string trimmed(const std::string& text) {
  size_t start = 0;
  size_t end = text.size();
  const auto blank = [&text](const size_t at) { return static_cast<unsigned char>(text[at]) <= ' '; };
  while (start < end && blank(start)) ++start;
  while (end > start && blank(end - 1)) --end;
  return text.substr(start, end - start);
}

std::string lower(std::string text) {
  std::transform(text.begin(), text.end(), text.begin(), [](const unsigned char c) { return tolower(c); });
  return text;
}

// The words between commas.
std::vector<std::string> words(const std::string& text) {
  std::vector<std::string> out;
  for (size_t start = 0; start <= text.size();) {
    const size_t end = std::min(text.find(',', start), text.size());
    out.push_back(lower(trimmed(text.substr(start, end - start))));
    start = end + 1;
  }
  return out;
}

// A connection while its lines are read.
struct Part {
  Connection connection;
  int line = 0;  // of its name
  int addressLine = 0;
  bool typed = false;
};

Mistake whatIsMissing(const Part& part, int& line) {
  const Connection& one = part.connection;
  line = part.line;
  if (!part.typed) return Mistake::NoType;
  if (one.address.empty()) return Mistake::NoAddress;
  if (one.type == Connection::Type::Server) {
    return one.texts || one.sites || one.wikis || one.mail ? Mistake::None : Mistake::NothingToGet;
  }
  if (!mail::isAddress(one.address)) {
    line = part.addressLine;
    return Mistake::NotAddress;
  }
  return one.password.empty() ? Mistake::NoPassword : Mistake::None;
}

bool take(Part& part, const std::string& key, const std::string& value, const int line) {
  Connection& one = part.connection;
  if (key == "type") {
    const std::string type = lower(value);
    if (type != "mail" && type != "server") return false;
    one.type = type == "mail" ? Connection::Type::Mail : Connection::Type::Server;
    part.typed = true;
  } else if (key == "address") {
    one.address = value;
    part.addressLine = line;
  } else if (key == "password") {
    // The blanks that some show an app password with are no part of it.
    one.password = value;
    std::erase(one.password, ' ');
  } else if (key == "key") {
    one.key = value;
  } else if (key == "get") {
    for (const std::string& word : words(value)) {
      bool* const what = word == "texts"   ? &one.texts
                         : word == "sites" ? &one.sites
                         : word == "wikis" ? &one.wikis
                         : word == "mail"  ? &one.mail
                                           : nullptr;
      if (!what) return false;
      *what = true;
    }
  } else {
    return false;
  }
  return true;
}
}  // namespace

Parsed parse(const std::string& text) {
  Parsed out;
  std::vector<Part> parts;
  const auto wrong = [&out](const Mistake mistake, const int line) {
    out.mistake = mistake;
    out.line = line;
    return out;
  };
  int number = 0;
  // Some editors on Windows put a mark before the text.
  for (size_t start = text.starts_with("\xEF\xBB\xBF") ? 3 : 0; start < text.size();) {
    const size_t end = std::min(text.find('\n', start), text.size());
    const std::string line = trimmed(text.substr(start, end - start));
    start = end + 1;
    ++number;
    if (line.empty() || line[0] == '#' || line[0] == ';') continue;
    if (line[0] == '[') {
      Part part;
      part.line = number;
      if (line.back() == ']') part.connection.name = trimmed(line.substr(1, line.size() - 2));
      if (part.connection.name.empty()) return wrong(Mistake::NotUnderstood, number);
      if (std::any_of(parts.begin(), parts.end(),
                      [&part](const Part& other) { return other.connection.name == part.connection.name; })) {
        return wrong(Mistake::SameName, number);
      }
      parts.push_back(std::move(part));
      continue;
    }
    const size_t equals = line.find('=');
    if (parts.empty() || equals == std::string::npos ||
        !take(parts.back(), lower(trimmed(line.substr(0, equals))), trimmed(line.substr(equals + 1)), number)) {
      return wrong(Mistake::NotUnderstood, number);
    }
  }
  for (const Part& part : parts) {
    int line = 0;
    const Mistake mistake = whatIsMissing(part, line);
    if (mistake != Mistake::None) return wrong(mistake, line);
  }
  for (Part& part : parts) out.all.push_back(std::move(part.connection));
  return out;
}

}  // namespace connections
