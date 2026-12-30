#include "TextStore.h"

#include <HalClock.h>
#include <HalStorage.h>
#include <Logging.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "components/NavStrip.h"

namespace {
constexpr char FOLDER[] = "/texts";
constexpr char READ_FILE[] = "/.crosspoint/texts.txt";
constexpr char EXTENSION[] = ".txt";
constexpr char ME[] = "me";
constexpr char ME_WAITING[] = "me?";
constexpr size_t FILE_MAX = 512 * 1024;
constexpr size_t CONVERSATIONS_MAX = 200;
constexpr size_t MESSAGES_MAX = 300;  // the newest of each
constexpr size_t NAME_MAX_BYTES = 60;

std::string pathOf(const std::string& name) { return std::string(FOLDER) + "/" + name + EXTENSION; }

// A line break in a message is \n in the file, and a backslash two of them.
std::string unescape(const std::string& text) {
  std::string out;
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '\\' && i + 1 < text.size()) {
      ++i;
      out += text[i] == 'n' ? '\n' : text[i];
    } else {
      out += text[i];
    }
  }
  return out;
}

std::string escape(const std::string& text) {
  std::string out;
  for (const char c : text) {
    if (c == '\\') out += '\\';
    if (c == '\n') {
      out += "\\n";
    } else {
      out += c;
    }
  }
  return out;
}

template <typename Each>
void lines(const std::string& text, const Each& each) {
  for (size_t start = 0; start < text.size();) {
    const size_t end = std::min(text.find('\n', start), text.size());
    std::string line = text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    each(line);
    start = end + 1;
  }
}

int64_t newest(const TextStore::Conversation& one) { return one.messages.empty() ? 0 : one.messages.back().date; }
}  // namespace

std::string TextStore::asName(const std::string& text) {
  std::string out;
  for (const char c : text) {
    if (static_cast<unsigned char>(c) < ' ' || strchr("/\\:*?\"<>|", c)) continue;
    if ((c == ' ' || c == '.') && out.empty()) continue;
    out += c;
  }
  size_t length = std::min(out.size(), NAME_MAX_BYTES);
  while (length > 0 && length < out.size() && (static_cast<unsigned char>(out[length]) & 0xC0) == 0x80) --length;
  out.resize(length);
  while (!out.empty() && (out.back() == ' ' || out.back() == '.')) out.pop_back();
  return out;
}

bool TextStore::replace(const std::string& name, const std::string& temporary) {
  const std::string path = pathOf(name);
  std::string before;
  std::vector<std::string> waiting;
  if (Storage.exists(path.c_str()) && Storage.readFileToString("TEXT", path, FILE_MAX, before)) {
    const std::string mark = std::string("\t") + ME_WAITING + "\t";
    lines(before, [&](const std::string& line) {
      const size_t tab = line.find('\t');
      if (tab != std::string::npos && line.compare(tab, mark.size(), mark) == 0) waiting.push_back(line);
    });
  }
  if (!waiting.empty()) {
    std::string text;
    if (!Storage.readFileToString("TEXT", temporary, FILE_MAX, text)) return false;
    // Those that were sent are in the new file.
    lines(text, [&waiting](const std::string& line) {
      std::erase_if(waiting, [&line](const std::string& one) {
        std::string sent = one;
        sent.erase(sent.find('?'), 1);
        return line == one || line == sent;
      });
    });
    if (!text.empty() && text.back() != '\n') text += '\n';
    for (const std::string& one : waiting) text += one + "\n";
    if (!Storage.writeFile(temporary.c_str(), text.c_str())) return false;
  }
  return Storage.replaceFile(temporary.c_str(), path.c_str());
}

void TextStore::load() {
  all_.clear();
  read_.clear();
  std::string text;
  if (Storage.exists(READ_FILE) && Storage.readFileToString("TEXT", READ_FILE, FILE_MAX, text)) {
    lines(text, [this](const std::string& line) {
      const size_t tab = line.find('\t');
      if (tab != std::string::npos) read_.push_back({line.substr(tab + 1), strtoll(line.c_str(), nullptr, 10)});
    });
  }
  auto dir = Storage.open(FOLDER);
  if (!dir || !dir.isDirectory()) {
    noteUnread();
    return;
  }
  std::vector<std::string> names;
  char name[256];
  for (auto file = dir.openNextFile(); file && names.size() < CONVERSATIONS_MAX; file = dir.openNextFile()) {
    const bool folder = file.isDirectory();
    file.getName(name, sizeof(name));
    file.close();
    const std::string fileName = name;
    if (folder || fileName[0] == '.' || !fileName.ends_with(EXTENSION)) continue;
    names.push_back(fileName.substr(0, fileName.size() - (sizeof(EXTENSION) - 1)));
  }
  for (const std::string& each : names) {
    Conversation one;
    one.name = each;
    if (!Storage.readFileToString("TEXT", pathOf(each), FILE_MAX, text)) continue;
    // The time, who wrote it and the text, with tabs between.
    lines(text, [&one](const std::string& line) {
      const size_t first = line.find('\t');
      const size_t second = first == std::string::npos ? first : line.find('\t', first + 1);
      if (second == std::string::npos) return;
      Message message;
      message.date = strtoll(line.c_str(), nullptr, 10);
      message.from = line.substr(first + 1, second - first - 1);
      message.waiting = message.from == ME_WAITING;
      if (message.waiting || message.from == ME) {
        message.from.clear();
      } else if (message.from.empty()) {
        message.from = one.name;
      }
      message.text = unescape(line.substr(second + 1));
      one.messages.push_back(std::move(message));
    });
    if (one.messages.empty()) continue;
    std::stable_sort(one.messages.begin(), one.messages.end(),
                     [](const Message& a, const Message& b) { return a.date < b.date; });
    if (one.messages.size() > MESSAGES_MAX) {
      one.messages.erase(one.messages.begin(), one.messages.end() - static_cast<std::ptrdiff_t>(MESSAGES_MAX));
    }
    const auto read = std::find_if(read_.begin(), read_.end(), [&each](const Read& r) { return r.name == each; });
    const int64_t until = read == read_.end() ? 0 : read->until;
    // Whoever answered last has read the rest.
    one.unread = !one.messages.back().mine() && one.messages.back().date > until;
    all_.push_back(std::move(one));
  }
  sort();
  noteUnread();
}

void TextStore::noteUnread() const {
  navstrip::setUnread(navstrip::News::Texts,
                      std::any_of(all_.begin(), all_.end(), [](const Conversation& one) { return one.unread; }));
}

void TextStore::sort() {
  std::stable_sort(all_.begin(), all_.end(),
                   [](const Conversation& a, const Conversation& b) { return newest(a) > newest(b); });
}

const TextStore::Conversation* TextStore::find(const std::string& name) const {
  const auto at = std::find_if(all_.begin(), all_.end(), [&name](const Conversation& one) { return one.name == name; });
  return at == all_.end() ? nullptr : &*at;
}

void TextStore::markRead(const std::string& name) {
  for (Conversation& one : all_) {
    if (one.name != name || !one.unread) continue;
    one.unread = false;
    std::erase_if(read_, [&name](const Read& r) { return r.name == name; });
    read_.push_back({name, newest(one)});
    saveRead();
    noteUnread();
  }
}

void TextStore::saveRead() const {
  std::string text;
  for (const Read& read : read_) text += std::to_string(read.until) + "\t" + read.name + "\n";
  Storage.ensureDirectoryExists("/.crosspoint");
  if (!Storage.writeFile(READ_FILE, text.c_str())) LOG_ERR("TEXT", "Could not save %s", READ_FILE);
}

bool TextStore::write(const std::string& name, const std::string& text) {
  Message message;
  time_t now = 0;
  if (halClock.utcNow(now)) message.date = now;
  const Conversation* known = find(name);
  // Without a clock it still comes last.
  if (known) message.date = std::max(message.date, newest(*known));
  message.waiting = true;
  message.text = text;
  Storage.ensureDirectoryExists(FOLDER);
  HalFile file = Storage.open(pathOf(name).c_str(), O_RDWR | O_CREAT);
  if (!file.isOpen()) return false;
  const size_t size = file.fileSize();
  std::string line;
  // The file may not end with a whole line.
  char last = '\n';
  if (size > 0 && file.seekSet(size - 1)) file.read(&last, 1);
  if (last != '\n') line = "\n";
  line += std::to_string(message.date) + "\t" + ME_WAITING + "\t" + escape(text) + "\n";
  if (!file.seekSet(size) || file.write(line.data(), line.size()) != line.size()) return false;
  file.close();
  if (!known) {
    all_.push_back(Conversation{name, false, {}});
    known = &all_.back();
  }
  const_cast<Conversation*>(known)->messages.push_back(std::move(message));
  sort();
  return true;
}
