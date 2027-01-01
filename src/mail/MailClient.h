#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Talks to a mail server: IMAP to fetch, SMTP to send. The connection itself comes from outside, so that this can be
// tried against a server on a computer.
namespace mail {

class Connection {
 public:
  virtual ~Connection() = default;
  // What has arrived, up to `size` bytes: 0 when nothing has yet, below 0 when the connection is gone.
  virtual int read(char* out, size_t size) = 0;
  virtual bool write(const char* data, size_t size) = 0;
  // Called while nothing arrives. False gives up: it took too long, or someone cancelled.
  virtual bool wait() = 0;
};

enum class Answer : uint8_t {
  Ok,
  Refused,  // the server said no
  Lost,     // no connection, "not now", or an answer that makes no sense
};

class Imap {
 public:
  explicit Imap(Connection& connection) : connection_(connection) {}

  Answer greet();
  Answer login(const std::string& user, const std::string& password);
  struct Box {
    uint32_t validity = 0;  // another one: all numbers of mails have changed
    uint32_t count = 0;
  };
  Answer openInbox(Box& box);
  struct Entry {
    uint32_t uid = 0;
    bool seen = false;
  };
  // The newest `limit` mails of the inbox, oldest first.
  Answer newest(const Box& box, uint32_t limit, std::vector<Entry>& out);
  // At most `limit` bytes of one, without marking it as read. Empty when it is gone.
  Answer fetch(uint32_t uid, uint32_t limit, std::string& out);
  Answer markSeen(const std::vector<uint32_t>& uids);
  void logout();

 private:
  // One answer line without its literals, which come beside it.
  bool line(std::string& text, std::vector<std::string>& literals);
  bool byte(char& c);
  using Each = std::function<void(const std::string& text, std::vector<std::string>& literals)>;
  Answer command(const std::string& text, const Each& each = nullptr);
  static std::string quoted(const std::string& text);

  Connection& connection_;
  unsigned tag_ = 0;
  char buffer_[1024];
  int filled_ = 0;
  int used_ = 0;
};

class Smtp {
 public:
  explicit Smtp(Connection& connection) : connection_(connection) {}

  Answer greet();
  Answer login(const std::string& user, const std::string& password);
  // `message` as mail::compose() makes it.
  Answer send(const std::string& from, const std::string& to, const std::string& message);
  void quit();

 private:
  // Sends a line and reads the answer to it. Its number, 0 when the connection is gone.
  int ask(const std::string& text);
  int answer();
  bool put(const std::string& text);

  Connection& connection_;
  std::string offers_;  // what the server can do
  std::string pending_;
  std::string last_;
};

}  // namespace mail
