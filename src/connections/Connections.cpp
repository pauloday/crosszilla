#include "Connections.h"

#include <HalClock.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstdlib>

namespace connections {

namespace {
constexpr char FOLDER[] = "/connections";
constexpr char STATE_FILE[] = "/.crosspoint/connections.txt";
constexpr size_t FILE_MAX = 32 * 1024;
constexpr size_t STATE_MAX = 64 * 1024;
constexpr size_t FILES_MAX = 50;
constexpr size_t STATE_FIELDS = 6;

std::vector<std::string> split(const std::string& text, const char at) {
  std::vector<std::string> out;
  for (size_t start = 0; start <= text.size();) {
    const size_t end = std::min(text.find(at, start), text.size());
    out.push_back(text.substr(start, end - start));
    start = end + 1;
  }
  return out;
}
}  // namespace

Connections::File Connections::read(const std::string& name, std::vector<Connection>* const all) {
  File out;
  out.name = name;
  const std::string path = std::string(FOLDER) + "/" + name;
  {
    HalFile file;
    if (Storage.openFileForRead("CONN", path, file)) out.changed = file.modificationTime();
  }
  std::string text;
  if (!Storage.readFileToString("CONN", path, FILE_MAX, text)) return out;
  Parsed parsed = parse(text);
  out.count = static_cast<int>(parsed.all.size());
  out.mistake = parsed.mistake;
  out.line = parsed.line;
  if (all) *all = std::move(parsed.all);
  return out;
}

std::vector<Connections::File> Connections::files() {
  std::vector<std::string> names;
  auto dir = Storage.open(FOLDER);
  if (!dir || !dir.isDirectory()) return {};
  char name[256];
  for (auto file = dir.openNextFile(); file && names.size() < FILES_MAX; file = dir.openNextFile()) {
    const bool isFolder = file.isDirectory();
    file.getName(name, sizeof(name));
    file.close();
    const std::string fileName = name;
    if (!isFolder && fileName[0] != '.' && fileName.ends_with(".ini")) names.push_back(fileName);
  }
  std::sort(names.begin(), names.end());
  std::vector<File> out;
  for (const std::string& one : names) out.push_back(read(one, nullptr));
  return out;
}

void Connections::load() {
  file_ = {};
  kept_.clear();
  std::string chosen;
  std::string text;
  if (Storage.exists(STATE_FILE) && Storage.readFileToString("CONN", STATE_FILE, STATE_MAX, text)) {
    // The file that is used, then a line for each connection: its file and name, on, connected, tried, problem.
    const auto lines = split(text, '\n');
    chosen = lines[0];
    for (size_t i = 1; i < lines.size(); ++i) {
      const auto fields = split(lines[i], '\t');
      if (fields.size() != STATE_FIELDS) continue;
      Kept one{fields[0], fields[1], {}};
      one.state.on = fields[2] == "1";
      one.state.connected = strtoll(fields[3].c_str(), nullptr, 10);
      one.state.tried = strtoll(fields[4].c_str(), nullptr, 10);
      const long problem = strtol(fields[5].c_str(), nullptr, 10);
      if (problem > 0 && problem <= static_cast<long>(Problem::Card)) one.state.problem = static_cast<Problem>(problem);
      kept_.push_back(std::move(one));
    }
  }
  const auto all = files();
  auto use = std::find_if(all.begin(), all.end(), [&chosen](const File& one) { return one.name == chosen; });
  if (use == all.end()) {
    use = std::find_if(all.begin(), all.end(), [](const File& one) { return one.mistake == Mistake::None; });
  }
  if (use == all.end()) use = all.begin();
  if (use != all.end()) file_.name = use->name;
  loadStates();
}

void Connections::choose(const std::string& name) {
  save();
  file_.name = name;
  loadStates();
  save();
}

// Reads the chosen file, and takes what is kept about its connections out of the rest.
void Connections::loadStates() {
  all_.clear();
  states_.clear();
  if (file_.name.empty()) return;
  file_ = read(file_.name, &all_);
  bool mailOn = false;
  for (const Connection& one : all_) {
    const auto at = std::find_if(kept_.begin(), kept_.end(), [this, &one](const Kept& other) {
      return other.file == file_.name && other.name == one.name;
    });
    State state = at == kept_.end() ? State{} : at->state;
    if (one.type == Connection::Type::Mail) {
      state.on = state.on && !mailOn;
      mailOn |= state.on;
    }
    states_.push_back(state);
  }
}

void Connections::save() {
  for (int i = 0; i < count(); ++i) {
    const auto at = std::find_if(kept_.begin(), kept_.end(), [this, i](const Kept& one) {
      return one.file == file_.name && one.name == all_[i].name;
    });
    if (at == kept_.end()) {
      kept_.push_back(Kept{file_.name, all_[i].name, states_[i]});
    } else {
      at->state = states_[i];
    }
  }
  std::string text = file_.name + "\n";
  for (const Kept& one : kept_) {
    text += one.file + "\t" + one.name + "\t" + (one.state.on ? "1" : "0") + "\t" + std::to_string(one.state.connected) +
            "\t" + std::to_string(one.state.tried) + "\t" + std::to_string(static_cast<int>(one.state.problem)) + "\n";
  }
  Storage.ensureDirectoryExists("/.crosspoint");
  if (!Storage.writeFile(STATE_FILE, text.c_str())) LOG_ERR("CONN", "Could not save %s", STATE_FILE);
}

int Connections::find(const std::string& name) const {
  for (int i = 0; i < count(); ++i) {
    if (all_[i].name == name) return i;
  }
  return -1;
}

int Connections::mail() const {
  for (int i = 0; i < count(); ++i) {
    if (states_[i].on && all_[i].type == Connection::Type::Mail) return i;
  }
  return -1;
}

void Connections::toggle(const int index) {
  const int before = mail();
  states_[index].on = !states_[index].on;
  if (states_[index].on && all_[index].type == Connection::Type::Mail && before >= 0) states_[before].on = false;
  save();
}

void Connections::tried(const int index, const Problem problem) {
  State& state = states_[index];
  time_t now = 0;
  halClock.utcNow(now);
  state.tried = now;
  state.problem = problem;
  if (problem == Problem::None) state.connected = now;
  save();
}

}  // namespace connections
