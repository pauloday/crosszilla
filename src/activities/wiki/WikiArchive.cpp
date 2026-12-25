#include "WikiArchive.h"

#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstdio>

namespace {
constexpr char EXTENSION[] = ".pwa";
constexpr char MARKS_FOLDER[] = "/.crosspoint/wiki";
constexpr size_t ARCHIVES_MAX = 100;
constexpr size_t MARKS_FILE_MAX = 128 * 1024;

uint32_t lastTurn = 0;  // of all archives (wiki::Mark::turn)
}  // namespace

uint32_t WikiArchive::File::size() {
  return static_cast<uint32_t>(std::min<uint64_t>(handle.fileSize64(), UINT32_MAX));
}

bool WikiArchive::File::read(const uint32_t offset, void* out, const size_t length) {
  return handle.seekSet(offset) && handle.read(out, length) == static_cast<int>(length);
}

std::vector<std::string> WikiArchive::list() {
  std::vector<std::string> paths;
  auto dir = Storage.open(FOLDER);
  if (!dir || !dir.isDirectory()) return paths;
  char name[256];
  for (auto file = dir.openNextFile(); file && paths.size() < ARCHIVES_MAX; file = dir.openNextFile()) {
    const bool folder = file.isDirectory();
    file.getName(name, sizeof(name));
    file.close();
    const std::string fileName = name;
    // macOS leaves ._name.pwa beside every file it copies.
    if (folder || fileName[0] == '.' || !fileName.ends_with(EXTENSION)) continue;
    paths.push_back(std::string(FOLDER) + "/" + fileName);
  }
  std::sort(paths.begin(), paths.end());
  return paths;
}

std::string WikiArchive::fileTitle(const std::string& path) {
  const size_t start = path.find_last_of('/') + 1;
  return path.substr(start, path.size() - start - (sizeof(EXTENSION) - 1));
}

std::shared_ptr<WikiArchive> WikiArchive::open(const std::string& path) {
  std::shared_ptr<WikiArchive> archive = makeUniqueNoThrow<WikiArchive>();
  if (!archive) {
    LOG_ERR("WIKI", "OOM: archive");
    return nullptr;
  }
  archive->path_ = path;
  if (!Storage.openFileForRead("WIKI", path, archive->file_.handle)) return nullptr;
  if (!archive->reader_.open()) {
    LOG_ERR("WIKI", "Not a PocketWiki archive: %s", path.c_str());
    return nullptr;
  }
  std::string text;
  const std::string marks = archive->marksPath();
  if (Storage.exists(marks.c_str()) && Storage.readFileToString("WIKI", marks, MARKS_FILE_MAX, text)) {
    archive->marks_.parse(text);
    lastTurn = std::max(lastTurn, archive->marks_.lastTurn());
  }
  return archive;
}

std::string WikiArchive::name() const { return reader_.name().empty() ? fileTitle(path_) : reader_.name(); }

void WikiArchive::read(const uint32_t articleId, const std::string& title, const uint32_t position) {
  marks_.read(articleId, title, position, ++lastTurn);
}

std::string WikiArchive::marksPath() const { return std::string(MARKS_FOLDER) + "/" + fileTitle(path_) + ".txt"; }

bool WikiArchive::locate(const wiki::Mark& mark, uint32_t& articleId) {
  std::string title;
  if (reader_.title(mark.articleId, title) && title == mark.title) {
    articleId = mark.articleId;
    return true;
  }
  return reader_.find(mark.title, articleId);
}

void WikiArchive::saveMarks() const {
  Storage.ensureDirectoryExists(MARKS_FOLDER);
  const std::string path = marksPath();
  const std::string temporary = path + ".tmp";
  if (!Storage.writeFile(temporary.c_str(), marks_.serialize().c_str()) ||
      !Storage.replaceFile(temporary.c_str(), path.c_str())) {
    LOG_ERR("WIKI", "Could not save %s", path.c_str());
  }
}
