#include "CardSync.h"

// HttpDownloader.h first: see OtaUpdater.cpp.
#include "HttpDownloader.h"

#include <ArduinoJson.h>
#include <BufferedFile.h>
#include <HalStorage.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <SecureHttpClient.h>
#include <StreamingJsonParser.h>
#include <psa/crypto.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <vector>

#include "WifiPowerSaveGuard.h"
#include "util/BookCacheUtils.h"

namespace {
constexpr const char* CONFIG_PATH = "/crossguide.ini";
constexpr const char* KEY_PATH = "/.crosspoint/library_key.txt";
// "<owner/name> <commit>", then "<git hash> <size> <path>" per file, sorted by path. "-" as the commit: the last run
// did not finish. setup/install.py writes this file too.
constexpr const char* LIST_PATH = "/.crosspoint/library.txt";
constexpr const char* NEW_LIST_PATH = "/.crosspoint/library-new.txt";
constexpr const char* NEXT_LIST_PATH = "/.crosspoint/library-next.txt";
constexpr const char* FIRMWARE_FILE = "firmware.bin";

constexpr const char* ACCEPT_SHA = "application/vnd.github.sha";
constexpr const char* ACCEPT_JSON = "application/vnd.github+json";
constexpr const char* ACCEPT_RAW = "application/vnd.github.raw+json";
constexpr const char* LFS_JSON = "application/vnd.git-lfs+json";

constexpr size_t LIST_BUFFER = 4096;
constexpr size_t HASH_BUFFER = 16 * 1024;
constexpr size_t MAX_PATH_BYTES = 480;
constexpr size_t MAX_POINTER_BYTES = 1024;  // a Git LFS pointer is always shorter
// From this size on a transfer that breaks off is continued instead of started again.
constexpr size_t LARGE_FILE = 1024 * 1024;
constexpr uint32_t TIMEOUT_MS = 60000;
constexpr int TRIES = 3;
constexpr int MAX_DEPTH = 24;

std::string trimmed(const std::string_view text) {
  const auto space = [](const char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
  size_t first = 0;
  size_t last = text.size();
  while (first < last && space(text[first])) ++first;
  while (last > first && space(text[last - 1])) --last;
  return std::string(text.substr(first, last - first));
}

// "owner/name" of https://github.com/owner/name(.git) or git@github.com:owner/name(.git); empty for any other address.
std::string githubRepo(const std::string& address) {
  constexpr std::string_view HOST = "github.com";
  const size_t host = address.find(HOST);
  if (host == std::string::npos) return "";
  if (host > 0 && address[host - 1] != '/' && address[host - 1] != '@' && address[host - 1] != '.') return "";
  std::string repo = address.substr(host + HOST.size());
  if (repo.empty() || (repo[0] != '/' && repo[0] != ':')) return "";
  repo.erase(0, 1);
  while (!repo.empty() && repo.back() == '/') repo.pop_back();
  if (repo.size() > 4 && repo.compare(repo.size() - 4, 4, ".git") == 0) repo.resize(repo.size() - 4);
  const size_t slash = repo.find('/');
  if (slash == 0 || slash == std::string::npos || slash + 1 == repo.size()) return "";
  if (repo.find_first_of("/ ?#", slash + 1) != std::string::npos) return "";
  return repo;
}

// The [library] section's "git" value in crossguide.ini.
std::string configuredRepo() {
  std::string text;
  if (!Storage.exists(CONFIG_PATH) || !Storage.readFileToString("SYNC", CONFIG_PATH, 16 * 1024, text)) return "";
  bool inLibrary = false;
  for (size_t at = 0; at < text.size();) {
    const size_t end = std::min(text.find('\n', at), text.size());
    const std::string line = trimmed(std::string_view(text).substr(at, end - at));
    at = end + 1;
    if (line.empty() || line[0] == '#' || line[0] == ';') continue;
    if (line[0] == '[') {
      inLibrary = line == "[library]";
      continue;
    }
    const size_t equals = line.find('=');
    if (!inLibrary || equals == std::string::npos) continue;
    if (trimmed(std::string_view(line).substr(0, equals)) != "git") continue;
    return githubRepo(trimmed(std::string_view(line).substr(equals + 1)));
  }
  return "";
}

// Hidden files are the repository's own (.gitattributes) or the reader's state, and FAT cannot hold some names.
// setup/install.py has the same rule (on_card).
bool belongsOnCard(const std::string_view path) {
  if (path.empty() || path.size() > MAX_PATH_BYTES) return false;
  size_t start = 0;
  while (start <= path.size()) {
    const size_t end = std::min(path.find('/', start), path.size());
    const std::string_view name = path.substr(start, end - start);
    if (name.empty() || name[0] == '.' || name[0] == ' ' || name.back() == '.' || name.back() == ' ') return false;
    for (const char c : name) {
      if (static_cast<unsigned char>(c) < 0x20 || strchr("\\:*?\"<>|", c)) return false;
    }
    start = end + 1;
  }
  return true;
}

std::string hex(const uint8_t* bytes, const size_t len) {
  static constexpr char DIGITS[] = "0123456789abcdef";
  std::string out;
  out.reserve(len * 2);
  for (size_t i = 0; i < len; ++i) {
    out += DIGITS[bytes[i] >> 4];
    out += DIGITS[bytes[i] & 15];
  }
  return out;
}

class Hash {
 public:
  explicit Hash(const psa_algorithm_t algorithm) : algorithm_(algorithm) {
    psa_crypto_init();
    restart();
  }
  ~Hash() { psa_hash_abort(&operation_); }
  Hash(const Hash&) = delete;
  Hash& operator=(const Hash&) = delete;

  void restart() {
    psa_hash_abort(&operation_);
    psa_hash_setup(&operation_, algorithm_);
  }
  void add(const uint8_t* data, const size_t len) { psa_hash_update(&operation_, data, len); }
  // Empty when the hash could not be made, which matches no file.
  std::string finish() {
    uint8_t out[32];
    size_t len = 0;
    if (psa_hash_finish(&operation_, out, sizeof(out), &len) != PSA_SUCCESS) return {};
    return hex(out, len);
  }

 private:
  psa_algorithm_t algorithm_;
  psa_hash_operation_t operation_ = PSA_HASH_OPERATION_INIT;
};

// The hash git gives a file: SHA-1 over "blob <size>", a zero byte and the content.
class GitHash : public Hash {
 public:
  explicit GitHash(const size_t size) : Hash(PSA_ALG_SHA_1) { addHead(size); }
  void restart(const size_t size) {
    Hash::restart();
    addHead(size);
  }

 private:
  void addHead(const size_t size) {
    const std::string head = "blob " + std::to_string(size);
    add(reinterpret_cast<const uint8_t*>(head.c_str()), head.size() + 1);
  }
};

class Sha256 : public Hash {
 public:
  Sha256() : Hash(PSA_ALG_SHA_256) {}
};

// Whether the card's file already has this content: a run that was cut off, or a card filled on a computer.
bool fileHas(const std::string& path, const size_t size, Hash& hash, const std::string& expected) {
  if (!Storage.exists(path.c_str())) return false;
  HalFile file = Storage.open(path.c_str(), O_RDONLY);
  if (!file || file.isDirectory() || file.fileSize64() != size) return false;
  const auto buffer = makeUniqueNoThrow<uint8_t[]>(HASH_BUFFER);
  if (!buffer) return false;
  for (size_t left = size; left > 0;) {
    const int got = file.read(buffer.get(), std::min(left, HASH_BUFFER));
    if (got <= 0) return false;
    hash.add(buffer.get(), static_cast<size_t>(got));
    left -= static_cast<size_t>(got);
  }
  return hash.finish() == expected;
}

bool makeParent(const std::string& path) {
  const size_t slash = path.rfind('/');
  return slash == 0 || slash == std::string::npos || Storage.ensureDirectoryExists(path.substr(0, slash).c_str());
}

// What the rest of the firmware keeps about a file that was replaced, added or deleted.
void fileChanged(const std::string& path, const bool existed) {
  if (existed) clearBookCache(path);
  sleepImageChanged(path.c_str());
  if (library::isLibraryBookFile(path)) library::markLibraryIndexDirty();
}

CardSync::Result resultOf(const HttpDownloader::DownloadError error) {
  switch (error) {
    case HttpDownloader::OK:
      return CardSync::Result::Ok;
    case HttpDownloader::ABORTED:
      return CardSync::Result::Cancelled;
    case HttpDownloader::FILE_ERROR:
      return CardSync::Result::Card;
    case HttpDownloader::UNAUTHORIZED:
      return CardSync::Result::Limit;  // the key was good for the list a moment ago
    case HttpDownloader::HTTP_ERROR:
      break;
  }
  return HttpDownloader::lastStatus() == 429 ? CardSync::Result::Limit : CardSync::Result::Network;
}
}  // namespace

// --- the list files ---------------------------------------------------------

class CardSync::ListReader {
 public:
  bool open(const char* path) {
    if (!Storage.exists(path) || !Storage.openFileForRead("SYNC", path, file_)) return false;
    in_ = makeUniqueNoThrow<serialization::BufferedFileReader>(file_, LIST_BUFFER);
    return in_ && line(header_);
  }
  const std::string& header() const { return header_; }

  // Moves to the next file; false at the end.
  bool next() {
    std::string text;
    valid_ = false;
    while (line(text)) {
      const size_t first = text.find(' ');
      const size_t second = first == std::string::npos ? first : text.find(' ', first + 1);
      if (second == std::string::npos) continue;
      entry_.sha = text.substr(0, first);
      entry_.size = strtoul(text.c_str() + first + 1, nullptr, 10);
      entry_.path = text.substr(second + 1);
      // The list is a file on a card that people edit: a path in it is as untrusted as one from the network.
      if (!belongsOnCard(entry_.path)) continue;
      valid_ = true;
      return true;
    }
    return false;
  }
  bool valid() const { return valid_; }
  const Entry& entry() const { return entry_; }

 private:
  bool line(std::string& out) {
    out.clear();
    char c;
    bool any = false;
    while (in_->read(&c, 1) == 1) {
      any = true;
      if (c == '\n') break;
      out += c;
    }
    return any;
  }

  HalFile file_;
  std::unique_ptr<serialization::BufferedFileReader> in_;
  std::string header_;
  Entry entry_;
  bool valid_ = false;
};

class CardSync::ListWriter {
 public:
  bool open(const char* path, const std::string& header) {
    if (!Storage.openFileForWrite("SYNC", path, file_)) return false;
    out_ = makeUniqueNoThrow<serialization::BufferedFileWriter>(file_, LIST_BUFFER);
    if (!out_) return false;
    text(header + "\n");
    return true;
  }
  void add(const Entry& entry) { text(entry.sha + " " + std::to_string(entry.size) + " " + entry.path + "\n"); }
  size_t position() const { return out_->position(); }
  // Forgets everything written after `position`.
  bool rewind(const size_t position) {
    if (!out_->flush()) return false;
    out_.reset();
    if (!file_.truncate(position) || !file_.seek(position)) return false;
    out_ = makeUniqueNoThrow<serialization::BufferedFileWriter>(file_, LIST_BUFFER);
    return out_ != nullptr;
  }
  bool close() {
    const bool ok = out_->flush();
    out_.reset();
    return file_.close() && ok;
  }

 private:
  void text(const std::string& line) { out_->write(line.data(), line.size()); }

  HalFile file_;
  std::unique_ptr<serialization::BufferedFileWriter> out_;
};

// --- GitHub's list of a tree ------------------------------------------------

// {"sha": ..., "tree": [{"path", "mode", "type", "sha", "size", "url"}, ...], "truncated": false}
class CardSync::TreeParser {
 public:
  using OnEntry = std::function<void(const Entry& entry, bool folder)>;

  explicit TreeParser(OnEntry onEntry)
      : onEntry_(std::move(onEntry)),
        json_(JsonCallbacks{this, onKey, onString, onNumber, onBool, nullptr, onObjectStart, onObjectEnd, nullptr,
                            nullptr}) {}
  void reset() {
    json_.reset();
    depth_ = 0;
    key_.clear();
    truncated_ = finished_ = false;
  }
  void feed(const uint8_t* data, const size_t len) { json_.feed(reinterpret_cast<const char*>(data), len); }
  bool truncated() const { return truncated_; }
  // The whole answer was read: "truncated" comes after the files.
  bool finished() const { return finished_ && !json_.hasError(); }

 private:
  static TreeParser& self(void* ctx) { return *static_cast<TreeParser*>(ctx); }
  static void onKey(void* ctx, const char* key, const size_t len) { self(ctx).key_.assign(key, len); }
  static void onString(void* ctx, const char* value, const size_t len) {
    auto& p = self(ctx);
    if (p.depth_ != 2) return;
    if (p.key_ == "path") p.entry_.path.assign(value, len);
    if (p.key_ == "sha") p.entry_.sha.assign(value, len);
    if (p.key_ == "mode") p.mode_.assign(value, len);
  }
  static void onNumber(void* ctx, const char* value, size_t) {
    auto& p = self(ctx);
    if (p.depth_ == 2 && p.key_ == "size") p.entry_.size = strtoul(value, nullptr, 10);
  }
  static void onBool(void* ctx, const bool value) {
    auto& p = self(ctx);
    if (p.depth_ != 1 || p.key_ != "truncated") return;
    p.truncated_ = value;
    p.finished_ = true;
  }
  static void onObjectStart(void* ctx) {
    auto& p = self(ctx);
    if (++p.depth_ != 2) return;
    p.entry_ = Entry();
    p.mode_.clear();
  }
  static void onObjectEnd(void* ctx) {
    auto& p = self(ctx);
    if (p.depth_-- != 2 || p.entry_.path.empty() || p.entry_.sha.empty()) return;
    // Files and folders. Links (120000) and other repositories (160000) have no place on the card.
    const bool folder = p.mode_ == "040000";
    if (folder || p.mode_ == "100644" || p.mode_ == "100755") p.onEntry_(p.entry_, folder);
  }

  OnEntry onEntry_;
  StreamingJsonParser json_;
  std::string key_;
  std::string mode_;
  Entry entry_;
  int depth_ = 0;
  bool truncated_ = false;
  bool finished_ = false;
};

// --- transfers ---------------------------------------------------------------

CardSync::CardSync(Tick tick) : tick_(std::move(tick)), repo_(configuredRepo()) {
  std::string key;
  if (!repo_.empty() && Storage.exists(KEY_PATH) && Storage.readFileToString("SYNC", KEY_PATH, 1024, key)) {
    key_ = trimmed(key);
  }
}

CardSync::~CardSync() = default;

std::string CardSync::api(const char* what) const { return "https://api.github.com/repos/" + repo_ + "/" + what; }

bool CardSync::tick(const size_t fileBytes, const size_t fileTotal) {
  if (cancelled_) return true;
  const uint64_t part = fileTotal > 0 ? static_cast<uint64_t>(fileBytes) * 100 / fileTotal : 0;
  const int percent = total_ > 0 ? static_cast<int>((static_cast<uint64_t>(done_) * 100 + part) / total_) : 0;
  cancelled_ = tick_(done_, total_, std::min(percent, 100));
  return cancelled_;
}

// One request to GitHub's API. They all share a connection, so a small file costs one round trip. After a broken
// transfer `restart` runs and the body comes again from its first byte.
CardSync::Result CardSync::fetch(const std::string& url, const char* accept,
                                 const std::function<bool(const uint8_t*, size_t)>& write,
                                 const std::function<void()>& restart) {
  if (!http_) {
    http_ = makeUniqueNoThrow<freeink::SecureHttpClient>();
    if (!http_) return Result::Network;
    http_->setInsecure();
    http_->setTimeout(TIMEOUT_MS);
    http_->setUserAgent("Crossguide/" CROSSPOINT_VERSION);
  }
  for (int attempt = 0; attempt < TRIES; ++attempt) {
    if (attempt > 0) restart();
    if (!http_->begin(url)) return Result::Network;
    http_->addHeader("Accept", accept);
    if (!key_.empty()) http_->addHeader("Authorization", "Bearer " + key_);
    bool writeFailed = false;
    const int status = http_->GET(
        [&](const uint8_t* data, const size_t len) {
          if (http_->getStatus() != 200) return true;
          if (!write(data, len)) writeFailed = true;
          return !writeFailed;
        },
        [&] { return tick(0, 0); });
    if (cancelled_) return Result::Cancelled;
    if (writeFailed) return Result::Card;
    if (status == 200 && http_->responseComplete()) return Result::Ok;
    LOG_ERR("SYNC", "GitHub answered %d (try %d)", status, attempt + 1);
    if (status == 429 || (status == 403 && http_->getHeader("x-ratelimit-remaining") == "0")) return Result::Limit;
    if (status == 401 || status == 403 || status == 404) return Result::NoAccess;
  }
  return Result::Network;
}

CardSync::Result CardSync::fetchText(const std::string& url, const char* accept, const size_t cap, std::string& out) {
  out.clear();
  return fetch(
      url, accept,
      [&](const uint8_t* data, const size_t len) {
        if (out.size() + len > cap) return false;
        out.append(reinterpret_cast<const char*>(data), len);
        return true;
      },
      [&] { out.clear(); });
}

// Appends the files of a tree to `out`, sorted by path as git sorts them. GitHub gives a tree with all its folders in
// one answer up to 100,000 entries; a larger one is asked for folder by folder.
CardSync::Result CardSync::listTree(const std::string& sha, const std::string& prefix, ListWriter& out,
                                    const int depth) {
  if (depth > MAX_DEPTH) return Result::Network;
  const std::string url = api("git/trees/") + sha;
  const size_t start = out.position();
  const auto add = [&](const Entry& entry) {
    Entry file = entry;
    file.path = prefix + entry.path;
    if (belongsOnCard(file.path)) out.add(file);
  };
  {
    const auto parser = makeUniqueNoThrow<TreeParser>([&](const Entry& entry, const bool folder) {
      if (!folder) add(entry);
    });
    if (!parser) return Result::Network;
    bool rewound = true;
    const Result result = fetch(
        url + "?recursive=1", ACCEPT_JSON,
        [&](const uint8_t* data, const size_t len) {
          parser->feed(data, len);
          return rewound;
        },
        [&] {
          parser->reset();
          rewound = out.rewind(start);
        });
    if (result != Result::Ok) return result;
    if (!parser->finished()) return Result::Network;
    if (!parser->truncated()) return Result::Ok;
  }

  if (!out.rewind(start)) return Result::Card;
  struct Item {
    Entry entry;
    bool folder;
  };
  std::vector<Item> items;
  {
    const auto parser = makeUniqueNoThrow<TreeParser>(
        [&](const Entry& entry, const bool folder) { items.push_back(Item{entry, folder}); });
    if (!parser) return Result::Network;
    const Result result = fetch(
        url, ACCEPT_JSON,
        [&](const uint8_t* data, const size_t len) {
          parser->feed(data, len);
          return true;
        },
        [&] {
          parser->reset();
          items.clear();
        });
    if (result != Result::Ok) return result;
    if (!parser->finished() || parser->truncated()) return Result::Network;
  }
  for (const Item& item : items) {
    if (!item.folder) {
      add(item.entry);
      continue;
    }
    const std::string folder = prefix + item.entry.path;
    if (!belongsOnCard(folder)) continue;
    const Result result = listTree(item.entry.sha, folder + "/", out, depth + 1);
    if (result != Result::Ok) return result;
  }
  return Result::Ok;
}

CardSync::Result CardSync::downloadLarge(const Entry& entry, const std::string& path) {
  std::vector<HttpDownloader::Header> headers{{"Accept", ACCEPT_RAW}};
  if (!key_.empty()) headers.emplace_back("Authorization", "Bearer " + key_);
  // Its own connection: this one's record buffer would otherwise be held twice.
  http_->end();
  return resultOf(HttpDownloader::downloadToFile(
      api("git/blobs/") + entry.sha, path, [&](const size_t bytes, size_t) { tick(bytes, entry.size); }, &cancelled_,
      "", "", headers));
}

// GitHub takes no file over 100 MB. Git LFS keeps such a file elsewhere, and the repository has a pointer to it.
CardSync::Result CardSync::downloadLfs(const std::string& oid, const size_t size, const std::string& path) {
  http_->end();
  std::string answer;
  {
    freeink::SecureHttpClient http;
    http.setInsecure();
    http.setTimeout(TIMEOUT_MS);
    http.setUserAgent("Crossguide/" CROSSPOINT_VERSION);
    if (!http.begin("https://github.com/" + repo_ + ".git/info/lfs/objects/batch")) return Result::Network;
    http.addHeader("Accept", LFS_JSON);
    http.addHeader("Content-Type", LFS_JSON);
    if (!key_.empty()) http.setBasicAuth("x-access-token", key_);
    const int status = http.POST(R"({"operation":"download","transfers":["basic"],"objects":[{"oid":")" + oid +
                                 R"(","size":)" + std::to_string(size) + "}]}");
    if (status == 401 || status == 404) return Result::NoAccess;
    if (status == 403 || status == 429 || status == 509) return Result::Limit;
    if (status != 200) {
      LOG_ERR("SYNC", "Git LFS answered %d", status);
      return Result::Network;
    }
    answer = http.getString();
  }
  JsonDocument doc;
  if (deserializeJson(doc, answer)) return Result::Network;
  const JsonVariantConst link = doc["objects"][0]["actions"]["download"];
  const std::string href = link["href"] | "";
  if (href.empty()) {
    const int code = doc["objects"][0]["error"]["code"] | 0;
    LOG_ERR("SYNC", "Git LFS has no such file: %d", code);
    return Result::Network;
  }
  std::vector<HttpDownloader::Header> headers;
  for (const JsonPairConst header : link["header"].as<JsonObjectConst>()) {
    headers.emplace_back(header.key().c_str(), header.value() | "");
  }
  return resultOf(HttpDownloader::downloadToFile(
      href, path, [&](const size_t bytes, size_t) { tick(bytes, size); }, &cancelled_, "", "", headers));
}

CardSync::Result CardSync::download(const Entry& entry) {
  const std::string path = "/" + entry.path;
  {
    GitHash hash(entry.size);
    if (fileHas(path, entry.size, hash, entry.sha)) return Result::Ok;
  }
  const bool existed = Storage.exists(path.c_str());
  if (!makeParent(path)) return Result::Card;

  Result result = Result::Ok;
  if (entry.size >= LARGE_FILE) {
    result = downloadLarge(entry, path);
  } else {
    std::string content;
    content.reserve(entry.size);
    result = fetchText(api("git/blobs/") + entry.sha, ACCEPT_RAW, entry.size, content);
    if (result != Result::Ok) return result;
    GitHash hash(content.size());
    hash.add(reinterpret_cast<const uint8_t*>(content.data()), content.size());
    if (hash.finish() != entry.sha) {
      LOG_ERR("SYNC", "%s arrived damaged", entry.path.c_str());
      return Result::Network;
    }
    const size_t oid = content.find("\noid sha256:");
    const size_t size = content.find("\nsize ");
    if (entry.size < MAX_POINTER_BYTES && content.rfind("version https://git-lfs.github.com/spec/", 0) == 0 &&
        oid != std::string::npos && size != std::string::npos) {
      const std::string largeOid = content.substr(oid + 12, 64);
      const size_t largeSize = strtoul(content.c_str() + size + 6, nullptr, 10);
      Sha256 large;
      if (fileHas(path, largeSize, large, largeOid)) return Result::Ok;
      result = downloadLfs(largeOid, largeSize, path);
    } else {
      const std::string part = path + ".part";
      HalFile file;
      if (!Storage.openFileForWrite("SYNC", part, file)) return Result::Card;
      const bool written = file.write(content.data(), content.size()) == content.size();
      if (!file.close() || !written || !Storage.replaceFile(part.c_str(), path.c_str())) {
        Storage.remove(part.c_str());
        return Result::Card;
      }
    }
  }
  if (result != Result::Ok) return result;
  ++changed_;
  if (entry.path == FIRMWARE_FILE) firmwareChanged_ = true;
  fileChanged(path, existed);
  return Result::Ok;
}

// --- the update ---------------------------------------------------------------

// First pass over both lists: deletes what left the repository, and counts what there is to fetch. Deleting comes
// first for the space, and because "Book.epub" and "book.epub" are two files in git and one on the card.
CardSync::Result CardSync::removeAndCount(const bool haveOld) {
  ListReader before;
  ListReader after;
  if ((haveOld && !before.open(LIST_PATH)) || !after.open(NEW_LIST_PATH)) return Result::Card;
  if (haveOld) before.next();
  after.next();
  while (before.valid() || after.valid()) {
    const int order = !before.valid() ? 1 : !after.valid() ? -1 : before.entry().path.compare(after.entry().path);
    if (order < 0) {
      const std::string path = "/" + before.entry().path;
      if (Storage.exists(path.c_str())) {
        if (!Storage.remove(path.c_str())) return Result::Card;
        ++changed_;
        fileChanged(path, true);
        // The folders it leaves empty go too, as git does it. rmdir refuses one that is not empty.
        for (size_t slash = path.rfind('/'); slash > 0; slash = path.rfind('/', slash - 1)) {
          if (!Storage.rmdir(path.substr(0, slash).c_str())) break;
        }
      }
      before.next();
      continue;
    }
    if (order > 0 || before.entry().sha != after.entry().sha) ++total_;
    if (order == 0) before.next();
    after.next();
  }
  return Result::Ok;
}

// Second pass: fetches the changed files and writes the list of what the card has now. When a file fails, the list
// still ends up right, so the next run goes on from there.
CardSync::Result CardSync::update(const bool haveOld, const std::string& commit) {
  ListReader before;
  ListReader after;
  ListWriter now;
  if ((haveOld && !before.open(LIST_PATH)) || !after.open(NEW_LIST_PATH)) return Result::Card;
  // Written over the "-" at the end of a good run: both have to be as long.
  const std::string unfinished(commit.size(), '-');
  if (!now.open(NEXT_LIST_PATH, repo_ + " " + unfinished)) return Result::Card;
  if (haveOld) before.next();
  Result result = Result::Ok;
  while (after.next()) {
    const Entry& wanted = after.entry();
    while (before.valid() && before.entry().path < wanted.path) before.next();
    const bool known = before.valid() && before.entry().path == wanted.path;
    if (known && before.entry().sha == wanted.sha) {
      now.add(wanted);
      continue;
    }
    if (result == Result::Ok) {
      tick(0, 0);
      result = cancelled_ ? Result::Cancelled : download(wanted);
      if (result == Result::Ok) {
        ++done_;
        now.add(wanted);
        continue;
      }
      LOG_ERR("SYNC", "stopped at %s", wanted.path.c_str());
    }
    if (known) now.add(before.entry());
  }
  if (!now.close()) return Result::Card;
  if (result == Result::Ok) {
    HalFile file = Storage.open(NEXT_LIST_PATH, O_RDWR);
    if (!file || !file.seek(repo_.size() + 1) || file.write(commit.data(), commit.size()) != commit.size() ||
        !file.close()) {
      return Result::Card;
    }
  }
  if (!Storage.replaceFile(NEXT_LIST_PATH, LIST_PATH)) return Result::Card;
  return result;
}

CardSync::Result CardSync::run() {
  const WifiPowerSaveGuard powerSave;
  const HttpDownloader::PrivateAddresses hidden;  // Git LFS links are signed
  if (!Storage.ensureDirectoryExists("/.crosspoint")) return Result::Card;

  std::string commit;
  Result result = fetchText(api("commits/HEAD"), ACCEPT_SHA, 64, commit);
  if (result != Result::Ok) return result;
  commit = trimmed(commit);
  if (commit.size() != 40) return Result::Network;

  bool haveOld = false;
  {
    ListReader before;
    if (before.open(LIST_PATH)) {
      if (before.header() == repo_ + " " + commit) return Result::Ok;
      // The list of another repository says nothing about this one: its files stay.
      haveOld = before.header().rfind(repo_ + " ", 0) == 0;
    }
  }

  {
    ListWriter list;
    if (!list.open(NEW_LIST_PATH, repo_ + " " + commit)) return Result::Card;
    result = listTree(commit, "", list, 0);
    if (!list.close() && result == Result::Ok) result = Result::Card;
  }
  if (result == Result::Ok) result = removeAndCount(haveOld);
  if (result == Result::Ok) result = update(haveOld, commit);
  Storage.remove(NEW_LIST_PATH);
  LOG_INF("SYNC", "%u of %u files, result %d", static_cast<unsigned>(done_), static_cast<unsigned>(total_),
          static_cast<int>(result));
  return result;
}
