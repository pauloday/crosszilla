#include "Connections.h"

#include <HalClock.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <strings.h>

namespace connections {

namespace {
constexpr char FOLDER[] = "/connections";
constexpr char STATE_FILE[] = "/.crosspoint/connections.txt";
constexpr size_t FILE_MAX = 32 * 1024;
constexpr size_t STATE_MAX = 64 * 1024;
constexpr size_t FILES_MAX = 50;
constexpr size_t STATE_FIELDS = 6;
constexpr char FILE_OFF[] = "off";

std::vector<std::string> split(const std::string& text, const char at) {
  std::vector<std::string> out;
  for (size_t start = 0; start <= text.size();) {
    const size_t end = std::min(text.find(at, start), text.size());
    out.push_back(text.substr(start, end - start));
    start = end + 1;
  }
  return out;
}

bool isIni(const std::string& name) {
  if (name.size() < 5 || name[0] == '.') return false;
  std::string end = name.substr(name.size() - 4);
  std::transform(end.begin(), end.end(), end.begin(), [](const unsigned char c) { return tolower(c); });
  return end == ".ini";
}

std::vector<std::string> names() {
  std::vector<std::string> out;
  auto dir = Storage.open(FOLDER);
  if (!dir || !dir.isDirectory()) return out;
  char name[256];
  for (auto file = dir.openNextFile(); file && out.size() < FILES_MAX; file = dir.openNextFile()) {
    const bool isFolder = file.isDirectory();
    file.getName(name, sizeof(name));
    file.close();
    if (!isFolder && isIni(name)) out.push_back(name);
  }
  std::sort(out.begin(), out.end());
  return out;
}

std::string pathOf(const std::string& name) { return std::string(FOLDER) + "/" + name; }

// Its part in a file.
std::string written(const Connection& one) {
  std::string out = "[" + one.name + "]\n";
  if (one.type == Connection::Type::Mail) {
    return out + "type = mail\naddress = " + one.address + "\npassword = " + one.password + "\n";
  }
  out += "type = server\naddress = " + one.address + "\n";
  if (!one.key.empty()) out += "key = " + one.key + "\n";
  std::string get;
  if (one.texts) get += ", texts";
  if (one.sites) get += ", sites";
  if (one.wikis) get += ", wikis";
  if (one.mail) get += ", mail";
  return get.empty() ? out : out + "get = " + get.substr(2) + "\n";
}
}  // namespace

void Connections::load() {
  files_.clear();
  all_.clear();
  states_.clear();
  kept_.clear();
  filesOff_.clear();
  std::string text;
  if (Storage.exists(STATE_FILE) && Storage.readFileToString("CONN", STATE_FILE, STATE_MAX, text)) {
    // A line for each file that is off, and one for each connection: its file and name, on, connected, tried, problem.
    for (const std::string& line : split(text, '\n')) {
      const auto fields = split(line, '\t');
      if (fields.size() == 2 && fields[1] == FILE_OFF) filesOff_.push_back(fields[0]);
      if (fields.size() != STATE_FIELDS) continue;
      Kept one{fields[0], fields[1], {}};
      one.state.on = fields[2] == "1";
      one.state.connected = strtoll(fields[3].c_str(), nullptr, 10);
      one.state.tried = strtoll(fields[4].c_str(), nullptr, 10);
      const long problem = strtol(fields[5].c_str(), nullptr, 10);
      if (problem > 0 && problem <= static_cast<long>(Problem::NoZip)) one.state.problem = static_cast<Problem>(problem);
      kept_.push_back(std::move(one));
    }
  }
  for (const std::string& name : names()) {
    File file;
    file.name = name;
    file.on = std::find(filesOff_.begin(), filesOff_.end(), name) == filesOff_.end();
    file.first = count();
    Parsed parsed;
    if (Storage.readFileToString("CONN", pathOf(name), FILE_MAX, text)) parsed = parse(text);
    file.count = static_cast<int>(parsed.all.size());
    file.mistake = parsed.mistake;
    file.line = parsed.line;
    for (Connection& one : parsed.all) {
      const auto at = std::find_if(kept_.begin(), kept_.end(), [&](const Kept& other) {
        return other.file == name && other.name == one.name;
      });
      states_.push_back(at == kept_.end() ? State{} : at->state);
      all_.push_back(std::move(one));
    }
    files_.push_back(std::move(file));
  }
}

void Connections::save() {
  for (int i = 0; i < count(); ++i) {
    const std::string& file = files_[fileOf(i)].name;
    const auto at = std::find_if(kept_.begin(), kept_.end(),
                                 [&](const Kept& one) { return one.file == file && one.name == all_[i].name; });
    if (at == kept_.end()) {
      kept_.push_back(Kept{file, all_[i].name, states_[i]});
    } else {
      at->state = states_[i];
    }
  }
  std::string text;
  for (const std::string& name : filesOff_) text += name + "\t" + FILE_OFF + "\n";
  for (const Kept& one : kept_) {
    text += one.file + "\t" + one.name + "\t" + (one.state.on ? "1" : "0") + "\t" + std::to_string(one.state.connected) +
            "\t" + std::to_string(one.state.tried) + "\t" + std::to_string(static_cast<int>(one.state.problem)) + "\n";
  }
  Storage.ensureDirectoryExists("/.crosspoint");
  if (!Storage.writeFile(STATE_FILE, text.c_str())) LOG_ERR("CONN", "Could not save %s", STATE_FILE);
}

int Connections::fileOf(const int index) const {
  int file = 0;
  while (index >= files_[file].first + files_[file].count) ++file;
  return file;
}

int Connections::find(const std::string& key) const {
  for (int i = 0; i < count(); ++i) {
    if (this->key(i) == key) return i;
  }
  return -1;
}

bool Connections::active(const int index) const { return states_[index].on && files_[fileOf(index)].on; }

void Connections::toggle(const int index) {
  states_[index].on = !states_[index].on;
  save();
}

void Connections::toggleFile(const int file) {
  File& one = files_[file];
  one.on = !one.on;
  if (one.on) {
    std::erase(filesOff_, one.name);
  } else {
    filesOff_.push_back(one.name);
  }
  save();
}

void Connections::tried(const std::string& address, const std::string& password, const Problem problem) {
  for (int i = 0; i < count(); ++i) {
    const Connection& one = all_[i];
    if (one.type != Connection::Type::Mail || one.address != address || one.password != password || !active(i)) continue;
    tried(i, problem);
  }
}

void Connections::tried(const int index, const Problem problem) {
  time_t now = 0;
  halClock.utcNow(now);
  states_[index].tried = now;
  states_[index].problem = problem;
  if (problem == Problem::None) states_[index].connected = now;
  save();
}

std::string Connections::asFileName(std::string typed) {
  std::erase_if(typed, [](const unsigned char c) { return c < ' ' || strchr("/\\:*?\"<>|", c); });
  typed.erase(0, std::min(typed.find_first_not_of(" ."), typed.size()));
  while (!typed.empty() && (typed.back() == ' ' || typed.back() == '.')) typed.pop_back();
  if (typed.empty()) return typed;
  return isIni(typed) ? typed : typed + ".ini";
}

Connections::Added Connections::add(const std::string& file, const Connection& connection) {
  const std::string path = pathOf(file);
  std::string text;
  if (Storage.exists(path.c_str()) && !Storage.readFileToString("CONN", path, FILE_MAX, text)) return Added::Card;
  if (parse(text).mistake != Mistake::None) return Added::FileMistake;
  if (!text.empty()) text += text.back() == '\n' ? "\n" : "\n\n";
  text += written(connection);
  const Parsed parsed = parse(text);
  if (parsed.mistake == Mistake::SameName) return Added::NameTaken;
  if (parsed.mistake != Mistake::None) return Added::FileMistake;
  Storage.ensureDirectoryExists(FOLDER);
  const std::string temporary = path + ".tmp";
  if (!Storage.writeFile(temporary.c_str(), text.c_str()) || !Storage.replaceFile(temporary.c_str(), path.c_str())) {
    LOG_ERR("CONN", "Could not save %s", path.c_str());
    return Added::Card;
  }
  load();
  // The card does not tell capitals in a file's name apart.
  const auto same = [&file](const File& one) { return strcasecmp(one.name.c_str(), file.c_str()) == 0; };
  const auto at = std::find_if(files_.begin(), files_.end(), same);
  if (at == files_.end()) return Added::Card;
  std::erase(filesOff_, at->name);
  at->on = true;
  states_[at->first + at->count - 1] = State{};  // not that of an older one with its name
  save();
  return Added::Yes;
}

}  // namespace connections
