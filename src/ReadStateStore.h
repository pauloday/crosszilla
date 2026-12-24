#pragma once
#include <ArduinoJson.h>
#include <PersistableStore.h>

#include <string>
#include <vector>

// Books the reader has finished, by card path. A book is Reading while it is in
// RecentBooksStore and not here, Finished while it is here, and Unread
// otherwise, so a new book is Unread without any stored state.
class ReadStateStore : public PersistableStore<ReadStateStore> {
 public:
  // Bounds the file and the in-memory list; the oldest entry is dropped first.
  static constexpr int MAX_FINISHED_BOOKS = 200;

 private:
  std::vector<std::string> finished;  // oldest first

  ReadStateStore() = default;
  ~ReadStateStore() = default;

  friend class PersistableStore<ReadStateStore>;

 public:
  static const char* getFilePath() { return "/.crosspoint/finished.json"; }
  void toJson(JsonDocument& doc) const;
  bool fromJson(JsonVariantConst doc);

  bool isFinished(const std::string& path) const;
  // Both persist on change (best effort; a failed save is logged).
  void markFinished(const std::string& path);
  void markUnread(const std::string& path);
  // After a book file moves on the card.
  void updatePath(const std::string& oldPath, const std::string& newPath);

  const std::vector<std::string>& getBooks() const { return finished; }
};

#define READ_STATE ReadStateStore::getInstance()
