#include "ReadStateStore.h"

#include <Logging.h>

#include <algorithm>

void ReadStateStore::toJson(JsonDocument& doc) const {
  JsonArray arr = doc["books"].to<JsonArray>();
  for (const auto& path : finished) {
    arr.add(path);
  }
}

bool ReadStateStore::fromJson(JsonVariantConst doc) {
  // Tolerate a missing/invalid 'books' key (treat as empty list). A null JsonArray iterates zero times.
  finished.clear();
  JsonArrayConst arr = doc["books"].as<JsonArrayConst>();
  finished.reserve(std::min(arr.size(), static_cast<size_t>(MAX_FINISHED_BOOKS)));
  for (JsonVariantConst item : arr) {
    if (static_cast<int>(finished.size()) >= MAX_FINISHED_BOOKS) break;
    const char* path = item | "";
    if (path[0] == '\0') continue;
    finished.push_back(path);
  }

  LOG_DBG("RSS", "Read state loaded from file (%d finished)", static_cast<int>(finished.size()));
  return true;
}

bool ReadStateStore::isFinished(const std::string& path) const {
  return std::find(finished.begin(), finished.end(), path) != finished.end();
}

void ReadStateStore::markFinished(const std::string& path) {
  if (isFinished(path)) return;
  finished.push_back(path);
  // Only one entry can be over the cap, and it is the oldest.
  if (static_cast<int>(finished.size()) > MAX_FINISHED_BOOKS) finished.erase(finished.begin());
  if (!saveToFile()) {
    LOG_ERR("RSS", "Failed to persist finished book: %s", path.c_str());
  }
}

void ReadStateStore::markUnread(const std::string& path) {
  auto it = std::find(finished.begin(), finished.end(), path);
  if (it == finished.end()) return;
  finished.erase(it);
  if (!saveToFile()) {
    LOG_ERR("RSS", "Failed to persist unread state: %s", path.c_str());
  }
}

void ReadStateStore::updatePath(const std::string& oldPath, const std::string& newPath) {
  auto it = std::find(finished.begin(), finished.end(), oldPath);
  if (it == finished.end()) return;
  *it = newPath;
  if (!saveToFile()) {
    LOG_ERR("RSS", "Failed to persist moved finished book: %s", newPath.c_str());
  }
}
