#include "MailSync.h"

#include <Arduino.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <SecureClient.h>

#include <algorithm>

#include "MailClient.h"
#include "MailRoots.h"
#include "Mailbox.h"
#include "activities/audio/AudioTransferActivity.h"
#include "components/NavStrip.h"

namespace {
constexpr uint32_t KEPT_MAX = 100;         // the newest mails of the inbox
constexpr uint32_t MAIL_BYTES = 192 * 1024;  // of one mail: its text comes before the files that were sent with it
constexpr uint32_t QUIET_MS = 30000;
constexpr uint16_t IMAPS = 993;
constexpr uint16_t SMTPS = 465;
constexpr int SAVE_EVERY = 10;

using connections::Problem;
using Run = AudioTransferActivity::Run;

class Line final : public mail::Connection {
 public:
  explicit Line(Run& run) : run_(run) {}
  bool open(const std::string& host, const uint16_t port) {
    client_.setCACert(mail::ROOTS);
    client_.setAbortCallback([this] { return run_.cancelled(); });
    heardAt_ = millis();
    if (client_.connect(host.c_str(), port)) return true;
    LOG_ERR("MAIL", "No connection to %s", host.c_str());
    return false;
  }
  void close() { client_.stop(); }
  int read(char* out, const size_t size) override {
    const int got = client_.read(reinterpret_cast<uint8_t*>(out), size);
    if (got > 0) {
      heardAt_ = millis();
      return got;
    }
    return client_.connected() ? 0 : -1;
  }
  bool write(const char* data, const size_t size) override {
    heardAt_ = millis();
    return client_.write(reinterpret_cast<const uint8_t*>(data), size) == size;
  }
  bool wait() override {
    if (run_.cancelled() || millis() - heardAt_ > QUIET_MS) return false;
    delay(5);
    return true;
  }

 private:
  Run& run_;
  freeink::SecureClient client_;
  uint32_t heardAt_ = 0;
};

// For the icon of the local internet.
struct Downloading {
  Downloading() { navstrip::setDownloading(true); }
  ~Downloading() { navstrip::setDownloading(false); }
};

// Said on the last screen; nothing when all went well.
struct Outcome {
  StrId title = StrId::STR_NONE_OPT;
  StrId text = StrId::STR_NONE_OPT;
  Problem problem = Problem::None;  // for the list of connections
  bool ok() const { return title == StrId::STR_NONE_OPT; }
};
constexpr Outcome NO_SERVER{StrId::STR_MAIL_NO_SERVER, StrId::STR_MAIL_NO_SERVER_BODY, Problem::NoAnswer};
constexpr Outcome REFUSED{StrId::STR_MAIL_REFUSED, StrId::STR_MAIL_REFUSED_BODY, Problem::Refused};
constexpr Outcome NOT_SENT{StrId::STR_MAIL_NOT_SENT, StrId::STR_MAIL_NOT_SENT_BODY, Problem::NoAnswer};
constexpr Outcome NOT_TAKEN{StrId::STR_MAIL_NOT_SENT, StrId::STR_MAIL_NOT_TAKEN_BODY, Problem::None};
constexpr Outcome NOT_POSSIBLE{StrId::STR_MAIL_NOT_POSSIBLE, StrId::STR_MAIL_NOT_POSSIBLE_BODY, Problem::NotPossible};
constexpr Outcome CARD{StrId::STR_SD_CARD_ERROR, StrId::STR_MAIL_CARD_BODY, Problem::Card};

Outcome send(Run& run, const Mailbox::Account& account) {
  std::vector<std::string> waiting;
  {
    RenderLock lock;
    waiting = Mailbox::waiting();
    std::erase_if(waiting, [&account](const std::string& path) {
      Mailbox::Waiting one;
      return !Mailbox::readWaiting(path, one) || one.from != account.address;
    });
  }
  if (waiting.empty()) return {};
  run.say(tr(STR_MAIL_SENDING), account.address.c_str());
  Line line(run);
  mail::Smtp smtp(line);
  if (!line.open(account.smtp, SMTPS) || smtp.greet() != mail::Answer::Ok) return NOT_SENT;
  const auto login = smtp.login(account.address, account.password);
  if (login == mail::Answer::Refused) return REFUSED;
  if (login != mail::Answer::Ok) return NOT_SENT;
  Outcome outcome;
  for (const std::string& path : waiting) {
    Mailbox::Waiting one;
    {
      RenderLock lock;
      if (!Mailbox::readWaiting(path, one)) continue;
    }
    const auto answer = smtp.send(account.address, one.to, one.message);
    if (answer == mail::Answer::Lost) return NOT_SENT;
    RenderLock lock;
    if (answer == mail::Answer::Refused) {
      outcome = NOT_TAKEN;
      Mailbox::setAside(path);
    } else {
      Storage.remove(path.c_str());
    }
  }
  smtp.quit();
  line.close();
  return outcome;
}

Outcome fetch(Run& run, Mailbox& box, const Mailbox::Account& account) {
  const Downloading downloading;
  run.say(tr(STR_MAIL_FETCHING), account.address.c_str());
  Line line(run);
  mail::Imap imap(line);
  if (!line.open(account.imap, IMAPS) || imap.greet() != mail::Answer::Ok) return NO_SERVER;
  const auto login = imap.login(account.address, account.password);
  if (login == mail::Answer::Refused) return REFUSED;
  mail::Imap::Box inbox;
  std::vector<mail::Imap::Entry> entries;
  if (login != mail::Answer::Ok || imap.openInbox(inbox) != mail::Answer::Ok ||
      imap.newest(inbox, KEPT_MAX, entries) != mail::Answer::Ok) {
    return NO_SERVER;
  }

  std::vector<uint32_t> readHere;
  std::vector<mail::Imap::Entry> wanted;
  {
    RenderLock lock;
    box.fetchingFor(account, inbox.validity);
    // What is no longer in the inbox, or is older than what is kept, goes, unless it was saved.
    std::vector<uint32_t> gone;
    std::vector<uint32_t> known;
    for (Mailbox::Letter& letter : box.letters()) {
      if (letter.owner != account.address) continue;
      known.push_back(letter.uid);
      const auto at = std::find_if(entries.begin(), entries.end(), [&letter](const auto& e) { return e.uid == letter.uid; });
      if (at == entries.end()) {
        if (!letter.saved) gone.push_back(letter.id);
        continue;
      }
      if (letter.tellServer) {
        if (!at->seen) readHere.push_back(letter.uid);
      } else {
        letter.read = at->seen;
      }
    }
    for (const uint32_t id : gone) box.drop(id);
    // The newest come first, so that a fetch that is stopped has those.
    for (auto at = entries.rbegin(); at != entries.rend(); ++at) {
      if (std::find(known.begin(), known.end(), at->uid) == known.end()) wanted.push_back(*at);
    }
  }
  if (imap.markSeen(readHere) == mail::Answer::Ok) {
    RenderLock lock;
    for (Mailbox::Letter& letter : box.letters()) {
      if (letter.owner == account.address) letter.tellServer = false;
    }
  }

  Outcome outcome;
  int done = 0;
  for (const auto& entry : wanted) {
    run.progress(static_cast<int>(done * 100 / wanted.size()));
    std::string raw;
    if (run.cancelled()) break;
    const auto answer = imap.fetch(entry.uid, MAIL_BYTES, raw);
    if (answer == mail::Answer::Lost) {
      outcome = NO_SERVER;
      break;
    }
    if (answer != mail::Answer::Ok || raw.empty()) continue;
    const mail::Message message = mail::parse(raw);
    raw = {};
    RenderLock lock;
    if (!box.add(account.address, entry.uid, entry.seen, message)) {
      outcome = CARD;
      break;
    }
    if (++done % SAVE_EVERY == 0) box.save();
  }
  {
    RenderLock lock;
    box.save();
  }
  if (outcome.ok() && !run.cancelled()) imap.logout();
  line.close();
  LOG_INF("MAIL", "%d new mails", done);
  return outcome;
}
}  // namespace

namespace mailsync {

std::unique_ptr<Activity> screen(GfxRenderer& renderer, MappedInputManager& mappedInput, Mailbox& mailbox,
                                 const What what, const std::string& address) {
  return makeUniqueNoThrow<AudioTransferActivity>(
      renderer, mappedInput, tr(STR_MAIL),
      [&mailbox, what, address](Run& run) {
        std::vector<Mailbox::Account> accounts;
        bool several;
        {
          RenderLock lock;
          accounts = mailbox.accounts();
          several = accounts.size() > 1;
          if (!address.empty()) std::erase_if(accounts, [&](const auto& one) { return one.address != address; });
        }
        // One that fails does not keep the others from their turn. The last screen tells of the first of them.
        bool told = false;
        for (const Mailbox::Account& account : accounts) {
          Outcome outcome = account.imap.empty() ? NOT_POSSIBLE : send(run, account);
          // What the server did not take does not keep the new ones away.
          if (what == What::All && !run.cancelled() && outcome.problem == Problem::None) {
            const Outcome fetched = fetch(run, mailbox, account);
            if (!fetched.ok()) outcome = fetched;
          }
          if (run.cancelled()) return;
          {
            RenderLock lock;
            mailbox.tried(account, outcome.problem);
          }
          if (outcome.ok() || told) continue;
          std::string text = I18N.get(outcome.text);
          if (several) text = account.address + ": " + text;
          run.end(I18N.get(outcome.title), std::move(text));
          told = true;
        }
      },
      MessageIcon::Mail);
}

}  // namespace mailsync
