#include "MailClient.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "MailText.h"

namespace mail {

namespace {
constexpr size_t LINE_MAX_BYTES = 64 * 1024;
constexpr size_t LITERAL_MAX = 1024 * 1024;

bool contains(const std::string& text, const char* what) { return text.find(what) != std::string::npos; }

bool writeAll(Connection& connection, const std::string& text) {
  // In parts: the secure connection makes a copy of each.
  constexpr size_t PART = 2048;
  for (size_t at = 0; at < text.size(); at += PART) {
    if (!connection.write(text.data() + at, std::min(PART, text.size() - at))) return false;
  }
  return true;
}
}  // namespace

// --- IMAP (RFC 3501) ---

bool Imap::byte(char& c) {
  while (used_ >= filled_) {
    used_ = 0;
    filled_ = connection_.read(buffer_, sizeof(buffer_));
    if (filled_ < 0) {
      filled_ = 0;
      return false;
    }
    if (filled_ == 0 && !connection_.wait()) return false;
  }
  c = buffer_[used_++];
  return true;
}

bool Imap::line(std::string& text, std::vector<std::string>& literals) {
  text.clear();
  literals.clear();
  char c = 0;
  while (byte(c)) {
    if (c != '\n') {
      text += c;
      if (text.size() > LINE_MAX_BYTES) return false;
      continue;
    }
    while (!text.empty() && text.back() == '\r') text.pop_back();
    // "... {123}": so many bytes follow, and then the rest of the line.
    if (text.empty() || text.back() != '}') return true;
    const size_t open = text.rfind('{');
    if (open == std::string::npos) return true;
    const size_t length = strtoul(text.c_str() + open + 1, nullptr, 10);
    if (length > LITERAL_MAX) return false;
    text.resize(open);
    std::string literal;
    literal.reserve(length);
    while (literal.size() < length) {
      if (!byte(c)) return false;
      literal += c;
      const size_t ready = std::min<size_t>(static_cast<size_t>(filled_ - used_), length - literal.size());
      literal.append(buffer_ + used_, ready);
      used_ += static_cast<int>(ready);
    }
    literals.push_back(std::move(literal));
  }
  return false;
}

Answer Imap::command(const std::string& text, const Each& each) {
  const std::string tag = "a" + std::to_string(++tag_) + " ";
  if (!writeAll(connection_, tag + text + "\r\n")) return Answer::Lost;
  std::string got;
  std::vector<std::string> literals;
  while (line(got, literals)) {
    if (got.compare(0, tag.size(), tag) == 0) {
      return got.compare(tag.size(), 2, "OK") == 0 ? Answer::Ok : Answer::Refused;
    }
    if (got.compare(0, 5, "* BYE") == 0) return Answer::Lost;
    if (each) each(got, literals);
  }
  return Answer::Lost;
}

std::string Imap::quoted(const std::string& text) {
  std::string out = "\"";
  for (const char c : text) {
    if (c == '\r' || c == '\n') continue;
    if (c == '"' || c == '\\') out += '\\';
    out += c;
  }
  return out + '"';
}

Answer Imap::greet() {
  std::string got;
  std::vector<std::string> literals;
  if (!line(got, literals)) return Answer::Lost;
  return got.compare(0, 4, "* OK") == 0 ? Answer::Ok : Answer::Refused;
}

Answer Imap::login(const std::string& user, const std::string& password) {
  return command("LOGIN " + quoted(user) + " " + quoted(password));
}

Answer Imap::openInbox(Box& box) {
  box = {};
  return command("SELECT INBOX", [&box](const std::string& text, std::vector<std::string>&) {
    const size_t validity = text.find("UIDVALIDITY ");
    if (validity != std::string::npos) box.validity = strtoul(text.c_str() + validity + 12, nullptr, 10);
    char* end = nullptr;
    const unsigned long number = text.size() > 2 ? strtoul(text.c_str() + 2, &end, 10) : 0;
    if (end && strcmp(end, " EXISTS") == 0) box.count = number;
  });
}

Answer Imap::newest(const Box& box, const uint32_t limit, std::vector<Entry>& out) {
  out.clear();
  if (box.count == 0) return Answer::Ok;
  const uint32_t first = box.count > limit ? box.count - limit + 1 : 1;
  const Answer answer = command("FETCH " + std::to_string(first) + ":* (UID FLAGS)",
                                [&out](const std::string& text, std::vector<std::string>&) {
    const size_t uid = text.find("UID ");
    if (!contains(text, " FETCH ") || uid == std::string::npos) return;
    out.push_back({static_cast<uint32_t>(strtoul(text.c_str() + uid + 4, nullptr, 10)), contains(text, "\\Seen")});
  });
  std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.uid < b.uid; });
  return answer;
}

Answer Imap::fetch(const uint32_t uid, const uint32_t limit, std::string& out) {
  out.clear();
  return command("UID FETCH " + std::to_string(uid) + " (BODY.PEEK[]<0." + std::to_string(limit) + ">)",
                 [&out](const std::string&, std::vector<std::string>& literals) {
                   if (!literals.empty() && out.empty()) out = std::move(literals.front());
                 });
}

Answer Imap::markSeen(const std::vector<uint32_t>& uids) {
  if (uids.empty()) return Answer::Ok;
  std::string list;
  for (const uint32_t uid : uids) list += (list.empty() ? "" : ",") + std::to_string(uid);
  return command("UID STORE " + list + " +FLAGS.SILENT (\\Seen)");
}

void Imap::logout() { command("LOGOUT"); }

// --- SMTP (RFC 5321) ---

namespace {
// 4..: not now, 5..: never.
bool final(const int answer) { return answer / 100 == 5; }
}  // namespace

bool Smtp::put(const std::string& text) { return writeAll(connection_, text); }

int Smtp::answer() {
  last_.clear();
  char buffer[256];
  while (true) {
    size_t end;
    while ((end = pending_.find('\n')) != std::string::npos) {
      const std::string line = pending_.substr(0, end);
      pending_.erase(0, end + 1);
      last_ += line + "\n";
      // "250-..." has more lines after it, "250 ..." is the last.
      if (line.size() < 4 || line[3] != '-') return atoi(line.c_str());
    }
    if (pending_.size() + last_.size() > LINE_MAX_BYTES) return 0;
    const int got = connection_.read(buffer, sizeof(buffer));
    if (got < 0 || (got == 0 && !connection_.wait())) return 0;
    if (got > 0) pending_.append(buffer, static_cast<size_t>(got));
  }
}

int Smtp::ask(const std::string& text) { return put(text + "\r\n") ? answer() : 0; }

Answer Smtp::greet() {
  const int hello = answer();
  if (hello != 220) return hello == 0 ? Answer::Lost : Answer::Refused;
  const int able = ask("EHLO [127.0.0.1]");
  offers_ = last_;
  return able == 250 ? Answer::Ok : able == 0 ? Answer::Lost : Answer::Refused;
}

Answer Smtp::login(const std::string& user, const std::string& password) {
  int answer;
  // Some servers only offer the older way.
  if (contains(offers_, "PLAIN") || !contains(offers_, "LOGIN")) {
    std::string both(1, '\0');
    both += user;
    both += '\0';
    both += password;
    answer = ask("AUTH PLAIN " + toBase64(both));
  } else {
    answer = ask("AUTH LOGIN");
    if (answer == 334) answer = ask(toBase64(user));
    if (answer == 334) answer = ask(toBase64(password));
  }
  return answer == 235 ? Answer::Ok : final(answer) ? Answer::Refused : Answer::Lost;
}

Answer Smtp::send(const std::string& from, const std::string& to, const std::string& message) {
  const auto result = [](const int got) { return final(got) ? Answer::Refused : Answer::Lost; };
  int got = ask("MAIL FROM:<" + from + ">");
  if (got != 250) return result(got);
  got = ask("RCPT TO:<" + to + ">");
  if (got != 250 && got != 251) {
    if (final(got)) ask("RSET");
    return result(got);
  }
  got = ask("DATA");
  if (got != 354) return result(got);
  // A line that starts with a dot gets another one: a dot alone ends the mail.
  std::string body;
  body.reserve(message.size() + 16);
  for (size_t i = 0; i < message.size(); ++i) {
    if (message[i] == '.' && (i == 0 || message[i - 1] == '\n')) body += '.';
    body += message[i];
  }
  if (body.size() < 2 || body.compare(body.size() - 2, 2, "\r\n") != 0) body += "\r\n";
  if (!put(body)) return Answer::Lost;
  got = ask(".");
  return got == 250 ? Answer::Ok : result(got);
}

void Smtp::quit() { ask("QUIT"); }

}  // namespace mail
