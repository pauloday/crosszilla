#include "Mailbox.h"

#include <Arduino.h>
#include <HalClock.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>
#include <ObfuscationUtils.h>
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
constexpr char ACCOUNT_FILE[] = "/.crosspoint/mail.txt";
constexpr size_t INDEX_MAX = 512 * 1024;
constexpr size_t BODY_MAX = 1024 * 1024;
constexpr size_t WAITING_MAX = 50;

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
  validity_ = 0;
  loadAccount();
  refused_ = false;
  std::string text;
  if (!Storage.exists(INDEX_FILE) || !Storage.readFileToString("MAIL", INDEX_FILE, INDEX_MAX, text)) {
    noteUnread();
    return;
  }
  for (const std::string& line : split(text, '\n')) {
    const auto fields = split(line, '\t');
    if (fields.size() == 2 && fields[0] == "validity") validity_ = strtoul(fields[1].c_str(), nullptr, 10);
    if (fields.size() < 7) continue;
    Letter one;
    one.uid = strtoul(fields[0].c_str(), nullptr, 10);
    one.date = strtoll(fields[1].c_str(), nullptr, 10);
    one.read = fields[2].find('r') != std::string::npos;
    one.saved = fields[2].find('s') != std::string::npos;
    one.tellServer = fields[2].find('t') != std::string::npos;
    one.name = fields[3];
    one.address = fields[4];
    one.messageId = fields[5];
    one.subject = fields[6];
    letters_.push_back(std::move(one));
  }
  noteUnread();
}

void Mailbox::noteUnread() const {
  navstrip::setUnread(navstrip::News::Mail,
                      std::any_of(letters_.begin(), letters_.end(), [](const Letter& one) { return !one.read; }));
}

bool Mailbox::save() const {
  std::string text = "validity\t" + std::to_string(validity_) + "\n";
  for (const Letter& one : letters_) {
    text += std::to_string(one.uid) + "\t" + std::to_string(one.date) + "\t";
    if (one.read) text += 'r';
    if (one.saved) text += 's';
    if (one.tellServer) text += 't';
    text += "\t" + field(one.name) + "\t" + field(one.address) + "\t" + field(one.messageId) + "\t" +
            field(one.subject) + "\n";
  }
  noteUnread();
  Storage.ensureDirectoryExists(FOLDER);
  return replace(INDEX_FILE, text);
}

Mailbox::Letter* Mailbox::letter(const uint32_t uid) {
  const auto at = std::find_if(letters_.begin(), letters_.end(), [uid](const Letter& one) { return one.uid == uid; });
  return at == letters_.end() ? nullptr : &*at;
}

const Mailbox::Letter* Mailbox::find(const uint32_t uid) const { return const_cast<Mailbox*>(this)->letter(uid); }

std::string Mailbox::bodyPath(const uint32_t uid) { return std::string(FOLDER) + "/" + std::to_string(uid) + ".body"; }

bool Mailbox::add(const uint32_t uid, const bool read, const mail::Message& message) {
  Storage.ensureDirectoryExists(FOLDER);
  const std::string path = bodyPath(uid);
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
  one.uid = uid;
  one.read = read;
  one.date = message.head.date;
  one.name = field(message.head.name);
  one.address = field(message.head.address);
  one.subject = field(message.head.subject);
  one.messageId = field(message.head.messageId);
  const auto at = std::find_if(letters_.begin(), letters_.end(), [&one](const Letter& other) {
    return other.date < one.date || (other.date == one.date && other.uid < one.uid);
  });
  letters_.insert(at, std::move(one));
  return true;
}

void Mailbox::drop(const uint32_t uid) {
  const std::string path = bodyPath(uid);
  if (Storage.exists(path.c_str())) Storage.remove(path.c_str());
  std::erase_if(letters_, [uid](const Letter& one) { return one.uid == uid; });
}

void Mailbox::dropAll() {
  while (!letters_.empty()) drop(letters_.back().uid);
}

// --- the account ---

bool Mailbox::servers(const std::string& address, std::string& imap, std::string& smtp) {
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
    if (!one.imap) return false;
    imap = one.imap;
    smtp = one.smtp;
    return true;
  }
  imap = "imap." + domain;
  smtp = "smtp." + domain;
  return true;
}

void Mailbox::loadAccount() {
  account_ = {};
  std::string text;
  if (!Storage.exists(ACCOUNT_FILE) || !Storage.readFileToString("MAIL", ACCOUNT_FILE, 4096, text)) return;
  // The address, and the password as the Wi-Fi ones are kept.
  const auto lines = split(text, '\n');
  bool ok = true;
  account_.address = lines[0];
  if (lines.size() > 1 && !lines[1].empty()) account_.password = obfuscation::deobfuscateFromBase64(lines[1].c_str(), &ok);
  if (!ok) account_.password.clear();
  servers(account_.address, account_.imap, account_.smtp);
}

bool Mailbox::setAccount(const std::string& address, const std::string& password) {
  if (address != account_.address) {
    dropAll();
    validity_ = 0;
    save();
  }
  const std::string hidden = password.empty() ? "" : obfuscation::obfuscateToBase64(password).c_str();
  Storage.ensureDirectoryExists("/.crosspoint");
  const bool saved = replace(ACCOUNT_FILE, field(address) + "\n" + hidden + "\n");
  account_.address = address;
  account_.password = password;
  refused_ = false;
  servers(address, account_.imap, account_.smtp);
  return saved;
}

// --- mails to send ---

bool Mailbox::queue(const std::string& to, const std::string& subject, const std::string& text,
                    const std::string& answers) {
  mail::Outgoing out;
  out.from = account_.address;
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
  return replace(name, field(to) + "\n" + mail::compose(out));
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
  out.path = path;
  out.to = text.substr(0, end);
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
  top.paragraph();
  top.style(false, false);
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
  one->read = one->tellServer = true;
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
  draft.to = one->address;
  draft.name = one->name;
  draft.subject = mail::answerSubject(one->subject);
  draft.answers = one->messageId;
  return makeUniqueNoThrow<MailWriteActivity>(renderer, mappedInput, *this, std::move(draft));
}
