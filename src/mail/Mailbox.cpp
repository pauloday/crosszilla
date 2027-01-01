#include "Mailbox.h"

#include <Arduino.h>
#include <HalClock.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <esp_random.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "MailWriteActivity.h"
#include "components/NavStrip.h"
#include "util/ShortDate.h"

namespace {
constexpr char FOLDER[] = "/mail";
constexpr char INDEX_FILE[] = "/mail/index.txt";
constexpr char OUTBOX[] = "/mail/outbox";
constexpr size_t INDEX_MAX = 512 * 1024;
constexpr size_t BODY_MAX = 1024 * 1024;
constexpr size_t WAITING_MAX = 50;
constexpr int FILES_MAX = 500;  // mails that came as files, of one server

// Lines of fields with tabs between, so no field may have either.
std::string field(std::string text) {
  for (char& c : text) {
    if (static_cast<unsigned char>(c) < ' ') c = ' ';
  }
  return text;
}

std::vector<std::string> split(const std::string& text, const char at) {
  std::vector<std::string> out;
  for (size_t start = 0; start <= text.size();) {
    const size_t end = std::min(text.find(at, start), text.size());
    out.push_back(text.substr(start, end - start));
    start = end + 1;
  }
  return out;
}

bool replace(const char* path, const std::string& text) {
  const std::string temporary = std::string(path) + ".tmp";
  if (Storage.writeFile(temporary.c_str(), text.c_str()) && Storage.replaceFile(temporary.c_str(), path)) return true;
  LOG_ERR("MAIL", "Could not save %s", path);
  return false;
}
}  // namespace

void Mailbox::load() {
  letters_.clear();
  validity_.clear();
  lastId_ = 0;
  std::string text;
  if (!Storage.exists(INDEX_FILE) || !Storage.readFileToString("MAIL", INDEX_FILE, INDEX_MAX, text)) return;
  for (const std::string& line : split(text, '\n')) {
    const auto fields = split(line, '\t');
    if (fields.size() == 2 && fields[0] == "last") lastId_ = strtoul(fields[1].c_str(), nullptr, 10);
    if (fields.size() == 3 && fields[0] == "address") validity_.emplace_back(fields[1], strtoul(fields[2].c_str(), nullptr, 10));
    if (fields.size() < 9) continue;
    Letter one;
    one.id = strtoul(fields[0].c_str(), nullptr, 10);
    one.date = strtoll(fields[1].c_str(), nullptr, 10);
    one.read = fields[2].find('r') != std::string::npos;
    one.saved = fields[2].find('s') != std::string::npos;
    one.tellServer = fields[2].find('t') != std::string::npos;
    one.name = fields[3];
    one.address = fields[4];
    one.messageId = fields[5];
    one.subject = fields[6];
    one.uid = strtoull(fields[7].c_str(), nullptr, 10);
    one.owner = fields[8];
    letters_.push_back(std::move(one));
  }
}

void Mailbox::noteUnread() const {
  navstrip::setUnread(navstrip::News::Mail,
                      std::any_of(letters_.begin(), letters_.end(), [this](const Letter& one) { return !one.read && shown(one); }));
}

bool Mailbox::save() const {
  std::string text = "last\t" + std::to_string(lastId_) + "\n";
  for (const auto& [address, validity] : validity_) {
    text += "address\t" + field(address) + "\t" + std::to_string(validity) + "\n";
  }
  for (const Letter& one : letters_) {
    text += std::to_string(one.id) + "\t" + std::to_string(one.date) + "\t";
    if (one.read) text += 'r';
    if (one.saved) text += 's';
    if (one.tellServer) text += 't';
    text += "\t" + field(one.name) + "\t" + field(one.address) + "\t" + field(one.messageId) + "\t" +
            field(one.subject) + "\t" + std::to_string(one.uid) + "\t" + field(one.owner) + "\n";
  }
  noteUnread();
  Storage.ensureDirectoryExists(FOLDER);
  return replace(INDEX_FILE, text);
}

Mailbox::Letter* Mailbox::letter(const uint32_t id) {
  const auto at = std::find_if(letters_.begin(), letters_.end(), [id](const Letter& one) { return one.id == id; });
  return at == letters_.end() ? nullptr : &*at;
}

const Mailbox::Letter* Mailbox::find(const uint32_t id) const { return const_cast<Mailbox*>(this)->letter(id); }

std::string Mailbox::bodyPath(const uint32_t id) { return std::string(FOLDER) + "/" + std::to_string(id) + ".body"; }

bool Mailbox::add(const std::string& owner, const uint64_t uid, const bool read, const mail::Message& message) {
  Storage.ensureDirectoryExists(FOLDER);
  const std::string path = bodyPath(++lastId_);
  std::string body = message.body;
  // The names of the files that came with it, at its end.
  if (!message.attachments.empty()) {
    if (!body.empty()) body.back() = static_cast<char>(wiki::tok::RULE);  // in place of the mark of the end
    mail::Blocks files;
    for (const std::string& name : message.attachments) {
      files.item();
      files.text(name);
    }
    body += files.take();
  }
  if (body.empty()) body.push_back(static_cast<char>(wiki::tok::END));
  HalFile file;
  if (!Storage.openFileForWrite("MAIL", path, file) || file.write(body.data(), body.size()) != body.size()) {
    LOG_ERR("MAIL", "Could not save %s", path.c_str());
    file.close();
    Storage.remove(path.c_str());
    return false;
  }
  file.close();
  Letter one;
  one.id = lastId_;
  one.uid = uid;
  one.owner = owner;
  one.read = read;
  one.date = message.head.date;
  one.name = field(message.head.name);
  one.address = field(message.head.address);
  one.subject = field(message.head.subject);
  one.messageId = field(message.head.messageId);
  const auto at = std::find_if(letters_.begin(), letters_.end(), [&one](const Letter& other) {
    return other.date < one.date || (other.date == one.date && other.id < one.id);
  });
  letters_.insert(at, std::move(one));
  return true;
}

void Mailbox::drop(const uint32_t id) {
  const std::string path = bodyPath(id);
  if (Storage.exists(path.c_str())) Storage.remove(path.c_str());
  std::erase_if(letters_, [id](const Letter& one) { return one.id == id; });
}

uint64_t Mailbox::fileUid(const std::string& fileName, const uint32_t checksum) {
  uint32_t name = 2166136261u;  // FNV-1a
  for (const char c : fileName) name = (name ^ static_cast<uint8_t>(c)) * 16777619u;
  return static_cast<uint64_t>(name) << 32 | checksum;
}

bool Mailbox::holds(const std::string& owner, const uint64_t uid) const {
  return std::any_of(letters_.begin(), letters_.end(),
                     [&](const Letter& one) { return one.uid == uid && one.owner == owner; });
}

bool Mailbox::put(const std::string& owner, const uint64_t uid, const mail::Message& message) {
  int count = 0;
  uint32_t before = 0;
  uint32_t oldest = 0;
  int64_t oldestDate = 0;
  bool read = false;
  bool saved = false;
  for (const Letter& one : letters_) {
    if (one.owner != owner) continue;
    ++count;
    if (!one.saved) {
      oldest = one.id;  // the newest come first
      oldestDate = one.date;
    }
    if (one.uid >> 32 != uid >> 32) continue;
    before = one.id;
    read = one.read;
    saved = one.saved;
  }
  const bool full = before == 0 && oldest != 0 && count >= FILES_MAX;
  if (full && message.head.date <= oldestDate) return true;
  if (!add(owner, uid, read, message)) return false;
  letter(lastId_)->saved = saved;
  if (before != 0) drop(before);
  if (full) drop(oldest);
  return true;
}

void Mailbox::fetchingFor(const Account& account, const uint32_t validity) {
  const auto at = std::find_if(validity_.begin(), validity_.end(),
                               [&account](const auto& one) { return one.first == account.address; });
  if (at == validity_.end()) {
    validity_.emplace_back(account.address, validity);
    return;
  }
  if (at->second == validity) return;
  at->second = validity;
  std::vector<uint32_t> old;
  for (const Letter& one : letters_) {
    if (one.owner == account.address) old.push_back(one.id);
  }
  for (const uint32_t id : old) drop(id);
}

// --- the accounts ---

namespace {
void servers(const std::string& address, std::string& imap, std::string& smtp) {
  std::string domain = address.substr(address.find('@') + 1);
  std::transform(domain.begin(), domain.end(), domain.begin(), [](const unsigned char c) { return tolower(c); });
  static constexpr struct {
    const char* domains;  // each between blanks
    const char* imap;     // null: signs in on the web only
    const char* smtp;
  } KNOWN[] = {
      {" gmail.com googlemail.com ", "imap.gmail.com", "smtp.gmail.com"},
      {" yahoo.com ymail.com ", "imap.mail.yahoo.com", "smtp.mail.yahoo.com"},
      {" aol.com ", "imap.aol.com", "smtp.aol.com"},
      {" fastmail.com fastmail.fm ", "imap.fastmail.com", "smtp.fastmail.com"},
      {" icloud.com me.com mac.com ", "imap.mail.me.com", "smtp.mail.me.com"},
      {" gmx.net gmx.de ", "imap.gmx.net", "mail.gmx.net"},
      {" web.de ", "imap.web.de", "smtp.web.de"},
      {" zoho.com ", "imap.zoho.com", "smtp.zoho.com"},
      {" outlook.com hotmail.com live.com msn.com ", nullptr, nullptr},
  };
  for (const auto& one : KNOWN) {
    if (!strstr(one.domains, (" " + domain + " ").c_str())) continue;
    if (!one.imap) return;
    imap = one.imap;
    smtp = one.smtp;
    return;
  }
  imap = "imap." + domain;
  smtp = "smtp." + domain;
}
}  // namespace

bool Mailbox::has(const std::string& address) const {
  return std::any_of(accounts_.begin(), accounts_.end(),
                     [&address](const Account& one) { return one.address == address; });
}

bool Mailbox::shown(const Letter& letter) const {
  return has(letter.owner) || std::find(servers_.begin(), servers_.end(), letter.owner) != servers_.end();
}

std::vector<std::string> Mailbox::senders() const {
  std::vector<std::string> out;
  for (const Account& one : accounts_) {
    if (!one.smtp.empty()) out.push_back(one.address);
  }
  return out;
}

void Mailbox::setAccounts(const std::vector<std::pair<std::string, std::string>>& addressesAndPasswords,
                          std::vector<std::string> serverKeys, Tried tried) {
  accounts_.clear();
  servers_ = std::move(serverKeys);
  tried_ = std::move(tried);
  for (const auto& [address, password] : addressesAndPasswords) {
    if (has(address)) continue;
    Account one;
    one.address = address;
    one.password = password;
    servers(address, one.imap, one.smtp);
    accounts_.push_back(std::move(one));
  }
  noteUnread();
}

// --- mails to send ---

bool Mailbox::queue(const std::string& from, const std::string& to, const std::string& subject,
                    const std::string& text, const std::string& answers) {
  mail::Outgoing out;
  out.from = from;
  out.to = to;
  out.subject = subject;
  out.text = text;
  out.answers = answers;
  time_t now = 0;
  if (halClock.utcNow(now)) out.date = now;
  char id[24];
  snprintf(id, sizeof(id), "%08lx%08lx", static_cast<unsigned long>(esp_random()),
           static_cast<unsigned long>(esp_random()));
  out.id = id;
  Storage.ensureDirectoryExists(FOLDER);
  Storage.ensureDirectoryExists(OUTBOX);
  // Sorted by name they are in the order they were written in.
  char name[48];
  snprintf(name, sizeof(name), "%s/%010lld-%.8s.eml", OUTBOX, static_cast<long long>(out.date), id);
  return replace(name, field(from) + "\t" + field(to) + "\n" + mail::compose(out));
}

std::vector<std::string> Mailbox::waiting() {
  std::vector<std::string> out;
  auto dir = Storage.open(OUTBOX);
  if (!dir || !dir.isDirectory()) return out;
  char name[128];
  for (auto file = dir.openNextFile(); file && out.size() < WAITING_MAX; file = dir.openNextFile()) {
    file.getName(name, sizeof(name));
    file.close();
    const std::string fileName = name;
    if (fileName[0] != '.' && fileName.ends_with(".eml")) out.push_back(std::string(OUTBOX) + "/" + fileName);
  }
  std::sort(out.begin(), out.end());
  return out;
}

bool Mailbox::readWaiting(const std::string& path, Waiting& out) {
  std::string text;
  if (!Storage.readFileToString("MAIL", path, BODY_MAX, text)) return false;
  const size_t end = text.find('\n');
  if (end == std::string::npos) return false;
  const size_t tab = text.find('\t');
  if (tab > end) return false;
  out.path = path;
  out.from = text.substr(0, tab);
  out.to = text.substr(tab + 1, end - tab - 1);
  out.message = text.substr(end + 1);
  return true;
}

void Mailbox::setAside(const std::string& path) {
  Storage.rename(path.c_str(), (path.substr(0, path.size() - 4) + ".refused").c_str());
}

// --- for the article screen ---

bool Mailbox::title(const uint32_t id, std::string& out) {
  const Letter* one = letter(id);
  if (!one) return false;
  out = one->subject.empty() ? tr(STR_MAIL_NO_SUBJECT) : one->subject;
  return true;
}

bool Mailbox::readArticle(const uint32_t id, wiki::RenderSink& sink) {
  const Letter* one = letter(id);
  if (!one) return false;
  std::string subject;
  title(id, subject);
  mail::Blocks top;
  top.heading();
  top.text(subject);
  top.paragraph();
  top.style(true, false);
  top.text(one->name);
  top.style(false, false);
  if (accounts_.size() > 1 && has(one->owner)) {
    char to[160];
    snprintf(to, sizeof(to), tr(STR_MAIL_TO_FORMAT), one->owner.c_str());
    top.paragraph();
    top.text(to);
  }
  top.paragraph();
  top.text(shortdate::withTime(one->date));
  std::string stream = top.take();
  if (!stream.empty()) stream.pop_back();  // its end is not the end of the mail
  wiki::RenderDecoder decoder(sink);
  if (!decoder.feed(reinterpret_cast<const uint8_t*>(stream.data()), stream.size())) return false;
  if (!Storage.readFileToString("MAIL", bodyPath(id), BODY_MAX, stream)) return false;
  return decoder.feed(reinterpret_cast<const uint8_t*>(stream.data()), stream.size());
}

void Mailbox::opened(const uint32_t id, const std::string&, uint32_t) {
  Letter* one = letter(id);
  if (!one || one->read) return;
  one->read = true;
  one->tellServer = has(one->owner);
  save();
}

bool Mailbox::isSaved(const uint32_t id, const std::string&) {
  const Letter* one = letter(id);
  return one && one->saved;
}

void Mailbox::toggleSaved(const uint32_t id, const std::string&, uint32_t) {
  Letter* one = letter(id);
  if (!one) return;
  one->saved = !one->saved;
  save();
}

std::unique_ptr<Activity> Mailbox::answer(GfxRenderer& renderer, MappedInputManager& mappedInput, const uint32_t id) {
  const Letter* one = letter(id);
  if (!one) return nullptr;
  MailWriteActivity::Draft draft;
  // One that came from a server goes out from the first address.
  const auto from = senders();
  draft.from = has(one->owner) || from.empty() ? one->owner : from.front();
  draft.to = one->address;
  draft.name = one->name;
  draft.subject = mail::answerSubject(one->subject);
  draft.answers = one->messageId;
  return makeUniqueNoThrow<MailWriteActivity>(renderer, mappedInput, *this, std::move(draft));
}
