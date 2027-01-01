#include "SavedTrips.h"

#include <ArduinoJson.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>
#include <PersistableStore.h>

#include <algorithm>

#include "btfiles/FileName.h"

namespace directions {

namespace {
constexpr char FOLDER[] = "/directions";
constexpr char EXTENSION[] = ".route";
constexpr char PROGRESS[] = "/.crosspoint/directions.json";
constexpr size_t MAX_FILE = 1024 * 1024;
constexpr size_t MAX_TRIPS = 200;

// How far a trip is followed, the last one opened first.
struct Progress {
  std::string file;
  uint32_t sum = 0;  // of the contents
  int done = 0;
};

std::string pathOf(const std::string& file) { return std::string(FOLDER) + "/" + file; }

uint32_t sumOf(const std::string& text) {
  uint32_t sum = 2166136261u;
  for (const char c : text) sum = (sum ^ static_cast<uint8_t>(c)) * 16777619u;
  return sum;
}

std::vector<Progress> readProgress() {
  std::vector<Progress> all;
  JsonDocument doc;
  if (!Storage.exists(PROGRESS) || !PersistableStoreBase::readDocFromFile(PROGRESS, doc)) return all;
  for (const JsonObjectConst one : doc["trips"].as<JsonArrayConst>()) {
    all.push_back({one["file"] | "", one["sum"] | 0u, one["done"] | 0});
  }
  return all;
}

void writeProgress(const std::vector<Progress>& all) {
  JsonDocument doc;
  const JsonArray trips = doc["trips"].to<JsonArray>();
  for (const Progress& one : all) {
    const JsonObject out = trips.add<JsonObject>();
    out["file"] = one.file;
    out["sum"] = one.sum;
    out["done"] = one.done;
  }
  if (!PersistableStoreBase::writeDocToFile(PROGRESS, doc)) LOG_ERR("DIR", "Could not save how far a trip is");
}

auto find(std::vector<Progress>& all, const std::string& file) {
  return std::find_if(all.begin(), all.end(), [&file](const Progress& one) { return one.file == file; });
}

std::vector<std::string> routeFiles(const char* folder, const char* extension = EXTENSION) {
  std::vector<std::string> names;
  auto dir = Storage.open(folder);
  if (!dir || !dir.isDirectory()) return names;
  char name[256];
  for (auto file = dir.openNextFile(); file && names.size() < MAX_TRIPS; file = dir.openNextFile()) {
    if (file.isDirectory()) continue;
    file.getName(name, sizeof(name));
    if (name[0] != '.' && FsHelpers::checkFileExtension(std::string_view(name), extension)) names.emplace_back(name);
  }
  return names;
}

void collect() {
  std::vector<std::string> arrived = routeFiles("/");
  // A phone may send only kinds of files that it knows over Bluetooth, and a text is one.
  for (std::string& name : routeFiles("/", ".route.txt")) arrived.push_back(std::move(name));
  if (arrived.empty() || !Storage.ensureDirectoryExists(FOLDER)) return;
  for (const std::string& name : arrived) {
    for (int n = 1; n < 100; ++n) {
      // Without the .txt.
      const size_t end = name.size() - (FsHelpers::checkFileExtension(std::string_view(name), EXTENSION) ? 0 : 4);
      const std::string kept = name.substr(0, end);
      const std::string to = pathOf(btfiles::numbered(kept, n));
      if (Storage.exists(to.c_str())) continue;
      if (!Storage.rename(("/" + name).c_str(), to.c_str())) LOG_ERR("DIR", "Could not move %s", name.c_str());
      break;
    }
  }
}

bool read(const std::string& file, Trip& trip, uint32_t& sum) {
  std::string text;
  if (!Storage.readFileToString("DIR", pathOf(file), MAX_FILE, text)) return false;
  sum = sumOf(text);
  return parse(text, trip);
}

std::string nameOf(const std::string& file, const Trip& trip) {
  if (!trip.name.empty()) return trip.name;
  return trip.to.empty() ? file.substr(0, file.rfind('.')) : trip.to;
}
}  // namespace

std::vector<Saved> list() {
  collect();
  std::vector<Progress> progress = readProgress();
  std::vector<std::string> files = routeFiles(FOLDER);
  const auto place = [&progress](const std::string& file) { return find(progress, file) - progress.begin(); };
  const auto known = static_cast<std::ptrdiff_t>(progress.size());
  std::sort(files.begin(), files.end(), [&](const std::string& a, const std::string& b) {
    // One that is not in the list has the place behind its end, and goes first.
    const auto x = place(a);
    const auto y = place(b);
    if (x == y) return a < b;
    return x == known || (y != known && x < y);
  });
  std::vector<Saved> all;
  for (const std::string& file : files) {
    Saved saved;
    saved.file = file;
    Trip trip;
    uint32_t sum = 0;
    saved.good = read(file, trip, sum);
    saved.name = nameOf(file, trip);
    saved.mode = trip.mode;
    saved.steps = static_cast<int>(trip.steps.size());
    saved.metres = trip.metres;
    saved.seconds = trip.seconds;
    saved.rides = trip.rides;
    const auto at = find(progress, file);
    if (at != progress.end() && at->sum == sum) saved.done = std::clamp(at->done, 0, saved.steps);
    // The way one is on goes before the new ones.
    const bool followed = at == progress.begin() && saved.done > 0 && saved.done < saved.steps;
    all.insert(followed ? all.begin() : all.end(), std::move(saved));
  }
  return all;
}

bool open(const std::string& file, Trip& trip, int& done) {
  uint32_t sum = 0;
  if (!read(file, trip, sum)) return false;
  trip.name = nameOf(file, trip);
  std::vector<Progress> all = readProgress();
  Progress one{file, sum, 0};
  if (const auto at = find(all, file); at != all.end()) {
    if (at->sum == sum) one.done = std::clamp(at->done, 0, static_cast<int>(trip.steps.size()));
    if (at == all.begin() && at->sum == sum) {
      done = one.done;
      return true;
    }
    all.erase(at);
  }
  done = one.done;
  all.insert(all.begin(), std::move(one));
  // Those whose file is gone.
  std::erase_if(all, [](const Progress& other) { return !Storage.exists(pathOf(other.file).c_str()); });
  writeProgress(all);
  return true;
}

void setDone(const int done) {
  std::vector<Progress> all = readProgress();
  if (all.empty() || all[0].done == done) return;
  all[0].done = done;
  writeProgress(all);
}

bool remove(const std::string& file) { return Storage.remove(pathOf(file).c_str()); }

}  // namespace directions
