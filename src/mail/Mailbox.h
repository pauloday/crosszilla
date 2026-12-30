#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "MailText.h"
#include "activities/wiki/Articles.h"
#include "connections/Connections.h"

// The mails on the card, newest first, those that wait to be sent, and the accounts they come from. MailSync.h fetches
// and sends them. The article screen reads them. Hold the render lock around every call.
class Mailbox final : public Articles {
 public:
  struct Letter {
    uint32_t id = 0;   // its number on the card
    uint64_t uid = 0;  // the server's number of it, or put()'s
    std::string owner;  // the address it came to, or the server connection it came with
    int64_t date = 0;
    bool read = false;
    bool saved = false;
    bool tellServer = false;  // read here, and the server does not know yet
    std::string name;
    std::string address;
    std::string subject;
    std::string messageId;
  };
  struct Account {
    std::string address;
    std::string password;
    std::string imap;  // the servers; empty where the provider does not let a program sign in with a password
    std::string smtp;
  };

  void load();
  bool save() const;
  std::vector<Letter>& letters() { return letters_; }
  const Letter* find(uint32_t id) const;
  // With its text, in its place by date.
  bool add(const std::string& owner, uint64_t uid, bool read, const mail::Message& message);
  void drop(uint32_t id);
  // A mail that came as a file: it takes the place of the one that came with the same file name before. holds() is true
  // when it is there already. Only the newest are kept, and those that were saved.
  static uint64_t fileUid(const std::string& fileName, uint32_t checksum);
  bool holds(const std::string& owner, uint64_t uid) const;
  bool put(const std::string& owner, uint64_t uid, const mail::Message& message);
  // Before a fetch from `account`: drops its mails from before the server has numbered them anew.
  void fetchingFor(const Account& account, uint32_t validity);

  // Those of the mail connections that are on, one for each address. The mails of the others stay on the card, and are
  // not shown. `tried` is told how each fetch or send went.
  using Tried = std::function<void(const Account&, connections::Problem)>;
  // `serverKeys`: those of the server connections that are on.
  void setAccounts(const std::vector<std::pair<std::string, std::string>>& addressesAndPasswords,
                   std::vector<std::string> serverKeys, Tried tried);
  const std::vector<Account>& accounts() const { return accounts_; }
  bool has(const std::string& address) const;
  // The addresses whose provider lets a program send.
  std::vector<std::string> senders() const;
  bool shown(const Letter& letter) const;
  void tried(const Account& account, const connections::Problem problem) const {
    if (tried_) tried_(account, problem);
  }

  // Keeps a mail to be sent with the next refresh.
  bool queue(const std::string& from, const std::string& to, const std::string& subject, const std::string& text,
             const std::string& answers);
  struct Waiting {
    std::string path;
    std::string from;
    std::string to;
    std::string message;
  };
  static std::vector<std::string> waiting();
  static bool readWaiting(const std::string& path, Waiting& out);
  // Its server will never take it: it stays on the card, and is not sent again.
  static void setAside(const std::string& path);

  bool title(uint32_t id, std::string& out) override;
  bool readArticle(uint32_t id, wiki::RenderSink& sink) override;
  void opened(uint32_t id, const std::string& title, uint32_t position) override;
  void left(uint32_t, const std::string&, uint32_t) override {}
  bool isSaved(uint32_t id, const std::string& title) override;
  void toggleSaved(uint32_t id, const std::string& title, uint32_t position) override;
  bool canAnswer() const override { return !senders().empty(); }
  std::unique_ptr<Activity> answer(GfxRenderer& renderer, MappedInputManager& mappedInput, uint32_t id) override;

 private:
  Letter* letter(uint32_t id);
  static std::string bodyPath(uint32_t id);
  void noteUnread() const;

  std::vector<Letter> letters_;
  uint32_t lastId_ = 0;
  // Of each address: what its server's numbers are good for.
  std::vector<std::pair<std::string, uint32_t>> validity_;
  std::vector<Account> accounts_;
  std::vector<std::string> servers_;
  Tried tried_;
};
