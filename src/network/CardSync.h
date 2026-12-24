#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace freeink {
class SecureHttpClient;
}

// Keeps the SD card the same as a git repository on GitHub, whose folders are laid out as on the card.
//
// It is a pull without a clone: no history and no git objects reach the card. GitHub lists the files of the newest
// commit with their git hashes, and /.crosspoint/library.txt has the list of the last time. Only a file whose hash
// changed is fetched, and a file that left the repository is deleted. Files that never came from the repository are
// not touched. Nothing is ever sent back.
//
// /crossguide.ini has the address ([library], git = ...) and is itself a file of the repository. The access key of a
// private repository is therefore not in it but in /.crosspoint/library_key.txt. setup/install.py writes all three.
class CardSync {
 public:
  enum class Result {
    Ok,
    NoAccess,  // wrong address, or the key is missing, wrong or expired
    Limit,     // GitHub's hourly limit, or the monthly one of Git LFS
    Network,
    Card,
    Cancelled,
  };

  // Called often while a transfer runs; true stops it. `percent` is of all changed files.
  using Tick = std::function<bool(size_t done, size_t total, int percent)>;

  explicit CardSync(Tick tick);
  ~CardSync();

  // Whether the card names a repository.
  bool configured() const { return !repo_.empty(); }
  Result run();

  size_t changedFiles() const { return changed_; }
  // A new /firmware.bin came with this run.
  bool firmwareChanged() const { return firmwareChanged_; }

 private:
  struct Entry {
    std::string sha;
    size_t size = 0;
    std::string path;  // without the leading slash
  };
  class ListReader;
  class ListWriter;
  class TreeParser;

  Result fetch(const std::string& url, const char* accept, const std::function<bool(const uint8_t*, size_t)>& write,
               const std::function<void()>& restart);
  Result fetchText(const std::string& url, const char* accept, size_t cap, std::string& out);
  Result listTree(const std::string& sha, const std::string& prefix, ListWriter& out, int depth);
  Result removeAndCount(bool haveOld);
  Result update(bool haveOld, const std::string& commit);
  Result download(const Entry& entry);
  Result downloadLarge(const Entry& entry, const std::string& path);
  Result downloadLfs(const std::string& oid, size_t size, const std::string& path);
  bool tick(size_t fileBytes, size_t fileTotal);
  std::string api(const char* what) const;

  Tick tick_;
  std::string repo_;  // "owner/name"
  std::string key_;
  std::unique_ptr<freeink::SecureHttpClient> http_;
  size_t done_ = 0;
  size_t total_ = 0;
  size_t changed_ = 0;
  bool firmwareChanged_ = false;
  bool cancelled_ = false;
};
