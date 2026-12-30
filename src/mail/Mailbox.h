#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "MailText.h"
#include "activities/wiki/Articles.h"

// The mails on the card, newest first, those that wait to be sent, and the account they come from. MailSync.h fetches
// and sends them. The article screen reads them. Hold the render lock around every call.
class Mailbox final : public Articles {
 public:
  struct Letter {
    uint32_t uid = 0;  // the server's number of it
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
    std::string imap;  // the servers
    std::string smtp;
    bool complete() const { return !address.empty() && !password.empty(); }
  };

  void load();
  bool save() const;
  std::vector<Letter>& letters() { return letters_; }
  const Letter* find(uint32_t uid) const;
  // With its text, in its place by date.
  bool add(uint32_t uid, bool read, const mail::Message& message);
  void drop(uint32_t uid);
  // The mails of another account, or after the server has numbered them anew.
  void dropAll();
  uint32_t validity() const { return validity_; }
  void setValidity(const uint32_t validity) { validity_ = validity; }

  const Account& account() const { return account_; }
  bool setAccount(const std::string& address, const std::string& password);
  // The server did not take the password: it is asked for again before the next try.
  void refused() { refused_ = true; }
  bool ready() const { return account_.complete() && !refused_; }
  // The servers of an address. False: its provider does not let a program sign in with a password.
  static bool servers(const std::string& address, std::string& imap, std::string& smtp);

  // Keeps a mail to be sent with the next refresh.
  bool queue(const std::string& to, const std::string& subject, const std::string& text, const std::string& answers);
  struct Waiting {
    std::string path;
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
  bool canAnswer() const override { return true; }
  std::unique_ptr<Activity> answer(GfxRenderer& renderer, MappedInputManager& mappedInput, uint32_t id) override;

 private:
  Letter* letter(uint32_t uid);
  static std::string bodyPath(uint32_t uid);
  void loadAccount();
  void noteUnread() const;

  std::vector<Letter> letters_;
  uint32_t validity_ = 0;
  Account account_;
  bool refused_ = false;
};
