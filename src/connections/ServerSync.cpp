#include "ServerSync.h"

#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <ZipFile.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string_view>
#include <vector>

#include "activities/wiki/WikiSources.h"
#include "components/NavStrip.h"

namespace connections {

namespace {
using Run = AudioTransferActivity::Run;

const std::string ZIP = "/.crosspoint/server.zip";
constexpr size_t CHUNK = 16 * 1024;
constexpr size_t MAIL_BYTES = 192 * 1024;  // of one mail: its text comes before the files that were sent with it
constexpr int SAVE_EVERY = 50;

enum class Kind : uint8_t { Text, Site, Wiki, Mail };

struct Entry {
  std::string path;  // in the zip
  std::string name;  // of the file
  Kind kind = Kind::Text;
  uint32_t checksum = 0;
  uint32_t size = 0;  // packed
};

// The folders of the zip. Those of the card have the first names.
constexpr struct {
  const char* folder;
  Kind kind;
} FOLDERS[] = {{"texts", Kind::Text},       {"sites", Kind::Site}, {"pocketwiki", Kind::Wiki}, {"wiki", Kind::Wiki},
               {"wikis", Kind::Wiki},       {"mail", Kind::Mail},  {"mails", Kind::Mail},      {"email", Kind::Mail},
               {"emails", Kind::Mail}};

const char* extension(const Kind kind) { return kind == Kind::Text ? ".txt" : kind == Kind::Mail ? ".eml" : ".pwa"; }

bool wanted(const Connection& connection, const Kind kind) {
  switch (kind) {
    case Kind::Text:
      return connection.texts;
    case Kind::Site:
      return connection.sites;
    case Kind::Wiki:
      return connection.wikis;
    case Kind::Mail:
      return connection.mail;
  }
  return false;
}

// Whether it is a file in one of the folders, which may be in another one. Only these two names of its path are used, so
// that nothing can be put anywhere else on the card.
bool known(const std::string_view path, Entry& out) {
  const size_t slash = path.rfind('/');
  if (slash == std::string_view::npos || slash == 0) return false;
  const size_t before = path.rfind('/', slash - 1);
  std::string folder(path.substr(before == std::string_view::npos ? 0 : before + 1,
                                 slash - (before == std::string_view::npos ? 0 : before + 1)));
  std::transform(folder.begin(), folder.end(), folder.begin(), [](const unsigned char c) { return tolower(c); });
  const auto* at = std::find_if(std::begin(FOLDERS), std::end(FOLDERS),
                                [&folder](const auto& one) { return folder == one.folder; });
  if (at == std::end(FOLDERS)) return false;
  out.path = std::string(path);
  out.name = out.path.substr(slash + 1);
  out.kind = at->kind;
  const char* const end = extension(out.kind);
  // macOS puts ._name beside every file.
  return out.name.size() > strlen(end) && out.name.ends_with(end) && out.name[0] != '.' &&
         std::none_of(out.name.begin(), out.name.end(),
                      [](const unsigned char c) { return c < ' ' || strchr("\\:*?\"<>|", c); });
}

// Takes what is unpacked, and shows how far it is. Stops when it is cancelled.
class Unpacked : public Print {
 public:
  Unpacked(Run& run, const uint64_t before, const uint64_t all, const Entry& entry, const size_t size)
      : run_(run), before_(before), all_(all), packed_(entry.size), size_(size) {}
  size_t write(const uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, const size_t length) override {
    done_ += length;
    const uint64_t at = before_ + (size_ > 0 ? static_cast<uint64_t>(packed_) * std::min(done_, size_) / size_ : 0);
    run_.progress(all_ > 0 ? static_cast<int>(at * 100 / all_) : -1);
    if (run_.cancelled()) return 0;
    return take(data, length);
  }

 private:
  virtual size_t take(const uint8_t* data, size_t length) = 0;
  Run& run_;
  const uint64_t before_;
  const uint64_t all_;
  const uint32_t packed_;
  const size_t size_;
  size_t done_ = 0;
};

class ToFile final : public Unpacked {
 public:
  using Unpacked::Unpacked;
  HalFile file;
  bool full = false;  // the card did not take it

 private:
  size_t take(const uint8_t* data, const size_t length) override {
    const size_t taken = file.write(data, length);
    if (taken != length) full = true;
    return taken;
  }
};

class ToText final : public Unpacked {
 public:
  using Unpacked::Unpacked;
  std::string text;

 private:
  size_t take(const uint8_t* data, const size_t length) override {
    const size_t more = std::min(length, MAIL_BYTES - text.size());
    text.append(reinterpret_cast<const char*>(data), more);
    return more;
  }
};

Problem unpackFile(ZipFile& zip, const Entry& entry, ToFile& out) {
  const std::string folder = entry.kind == Kind::Text   ? "/texts"
                             : entry.kind == Kind::Site ? WikiArchive::SITES
                                                        : WikiArchive::WIKIS;
  const std::string path = folder + "/" + entry.name;
  const std::string temporary = path + ".tmp";
  Storage.ensureDirectoryExists(folder.c_str());
  if (!Storage.openFileForWrite("CONN", temporary, out.file)) return Problem::Card;
  const bool whole = zip.readFileToStream(entry.path.c_str(), out, CHUNK);
  const bool closed = out.file.close();
  Problem problem = Problem::None;
  if (!whole || !closed) {
    problem = out.full || !closed ? Problem::Card : Problem::NoZip;
  } else if (!(entry.kind == Kind::Text
                   ? TextStore::replace(entry.name.substr(0, entry.name.size() - strlen(extension(Kind::Text))), temporary)
                   : Storage.replaceFile(temporary.c_str(), path.c_str()))) {
    problem = Problem::Card;
  }
  if (problem != Problem::None) Storage.remove(temporary.c_str());
  return problem;
}

Problem unpack(Run& run, WikiSources& sources, const Connection& connection, const std::string& key) {
  ZipFile zip(ZIP);
  if (!zip.open()) return Problem::NoZip;
  std::vector<Entry> entries;
  bool any = false;
  uint64_t all = 0;
  const bool read = zip.enumerateFileEntries([&](const std::string_view path, const uint32_t checksum, const uint32_t size) {
    Entry one;
    if (!known(path, one)) return;
    any = true;
    if (!wanted(connection, one.kind)) return;
    one.checksum = checksum;
    one.size = size;
    all += size;
    entries.push_back(std::move(one));
  });
  if (!read || !any) return Problem::NoZip;

  Mailbox& mailbox = *sources.mailbox();
  Problem problem = Problem::None;
  uint64_t before = 0;
  int mails = 0;
  for (const Entry& entry : entries) {
    if (run.cancelled()) break;
    const uint64_t uid = Mailbox::fileUid(entry.name, entry.checksum);
    bool there = false;
    if (entry.kind == Kind::Mail) {
      RenderLock lock;
      there = mailbox.holds(key, uid);
    }
    size_t size = 0;
    if (!there && !zip.getInflatedFileSize(entry.path.c_str(), &size)) problem = Problem::NoZip;
    if (!there && problem == Problem::None && entry.kind != Kind::Mail) {
      ToFile out(run, before, all, entry, size);
      problem = unpackFile(zip, entry, out);
    } else if (!there && problem == Problem::None) {
      ToText out(run, before, all, entry, size);
      if (!zip.readFileToStream(entry.path.c_str(), out, CHUNK, /*allowEarlyStop=*/true)) problem = Problem::NoZip;
      if (run.cancelled()) break;
      if (problem == Problem::None) {
        const mail::Message message = mail::parse(out.text);
        RenderLock lock;
        if (!mailbox.put(key, uid, message)) problem = Problem::Card;
        if (++mails % SAVE_EVERY == 0) mailbox.save();
      }
    }
    if (problem != Problem::None) {
      LOG_ERR("CONN", "Could not unpack %s", entry.path.c_str());
      break;
    }
    before += entry.size;
  }
  if (mails > 0) {
    RenderLock lock;
    if (!mailbox.save() && problem == Problem::None) problem = Problem::Card;
  }
  LOG_INF("CONN", "%u files in the zip", static_cast<unsigned>(entries.size()));
  return problem;
}
}  // namespace

Problem getFromServer(Run& run, WikiSources& sources, const Connection& connection, const std::string& key) {
  const navstrip::Downloading downloading;
  run.say(tr(STR_DOWNLOADING), connection.name.c_str());
  std::string url = connection.address;
  if (url.find("://") == std::string::npos) url = "http://" + url;
  std::vector<HttpDownloader::Header> headers;
  if (!connection.key.empty()) headers.emplace_back("Authorization", "Bearer " + connection.key);
  Storage.ensureDirectoryExists("/.crosspoint");
  HttpDownloader::DownloadError result;
  {
    const HttpDownloader::PrivateAddresses hidden;
    result = run.save(url, ZIP, false, 0, 100, headers);
  }
  switch (result) {
    case HttpDownloader::OK:
      break;
    case HttpDownloader::UNAUTHORIZED:
      return Problem::Refused;
    case HttpDownloader::FILE_ERROR:
      return Problem::Card;
    default:
      // An error page is an answer, but not the one that is needed.
      return HttpDownloader::lastStatus() >= 300 ? Problem::NoZip : Problem::NoAnswer;
  }
  run.say(tr(STR_CONNECTIONS_UNPACKING), connection.name.c_str());
  {
    // The wikis and sites that are open cannot be replaced.
    RenderLock lock;
    sources.closeFiles();
  }
  const Problem problem = unpack(run, sources, connection, key);
  Storage.remove(ZIP.c_str());
  RenderLock lock;
  sources.openFiles();
  return problem;
}

}  // namespace connections
