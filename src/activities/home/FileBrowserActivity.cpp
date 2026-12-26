#include "FileBrowserActivity.h"

#include <Epub.h>
#include <FsHelpers.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Memory.h>
#include <Utf8.h>

#include <algorithm>
#include <functional>
#include <iterator>
#include <utility>

#include "ClippingStore.h"
#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "HapticFeedback.h"
#include "MappedInputManager.h"
#include "ReadStateStore.h"
#include "RecentBooksStore.h"
#include "activities/ActivityManager.h"
#include "activities/audio/AudioFindActivity.h"
#include "activities/audio/AudioUi.h"
#include "activities/util/ConfirmationActivity.h"
#include "activities/util/KeyboardEntryActivity.h"
#include "components/UITheme.h"
#include "components/UiAppHelpers.h"
#include "components/InputFeedback.h"
#include "components/StatusLine.h"
#include "components/icons/uiIcons.h"
#include "components/theme/Theme.h"
#include "fontIds.h"
#include "sync/SyncEngine.h"
#include "util/BookCacheUtils.h"
#include "util/BookmarkUtil.h"

namespace fui = freeink::ui;

namespace {
constexpr unsigned long GO_HOME_MS = 1000;
constexpr size_t NAME_BUFFER_SIZE = 500;

std::string getBookCachePath(const std::string& path) {
  return FsHelpers::hasReflowableBookExtension(path) ? Epub::findCachePath(path, "/.crosspoint") : std::string();
}

bool moveStatePath(const std::string& oldPath, const std::string& newPath, bool& moved) {
  moved = false;
  if (oldPath.empty() || !Storage.exists(oldPath.c_str())) return true;
  if (Storage.exists(newPath.c_str())) {
    LOG_ERR("FileBrowser", "Rename state target already exists: %s", newPath.c_str());
    return false;
  }
  moved = Storage.rename(oldPath.c_str(), newPath.c_str());
  if (!moved) LOG_ERR("FileBrowser", "Failed to move rename state: %s -> %s", oldPath.c_str(), newPath.c_str());
  return moved;
}

void rollBackStatePath(const std::string& oldPath, const std::string& newPath, const bool moved) {
  if (moved && !Storage.rename(newPath.c_str(), oldPath.c_str())) {
    LOG_ERR("FileBrowser", "Failed to roll back rename state: %s -> %s", newPath.c_str(), oldPath.c_str());
  }
}
}  // namespace

std::string getFileExtension(const std::string& filename);

void formatFileName(const std::string& filename, char* buffer, const size_t bufferSize) {
  if (filename.empty()) {
    buffer[0] = '\0';
    return;
  }
  const bool isDirectory = filename.back() == '/';
  const size_t dot = isDirectory ? filename.size() - 1 : filename.rfind('.');
  const int length = static_cast<int>(dot == std::string::npos ? filename.size() : dot);
  snprintf(buffer, bufferSize, "%.*s", length, filename.c_str());
  // Compose only the display copy; filesystem lookup needs the raw entry bytes.
  utf8ComposeNfcInPlace(buffer);
}

void formatFileExtension(const std::string& filename, char* buffer, const size_t bufferSize) {
  buffer[0] = '\0';
  if (filename.empty() || filename.back() == '/') return;
  if (const char* extension = strrchr(filename.c_str(), '.')) snprintf(buffer, bufferSize, "%s", extension);
}

FileBrowserActivity::FileBrowserActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                         std::string initialPath, const Mode mode)
    : UiListActivity("FileBrowser", renderer, mappedInput, /*wantsTouchLongPress=*/true),
      mode(mode),
      basepath(initialPath.empty() ? "/" : std::move(initialPath)) {}

void FileBrowserActivity::loadFiles() {
  files.clear();
  letters.clear();
  prewarmedStart = -1;  // new folder contents: re-prewarm the visible window

  auto root = Storage.open(basepath.c_str());
  if (!root || !root.isDirectory()) {
    return;
  }

  root.rewindDirectory();

  if (!fileNameBuffer) {
    LOG_ERR("FileBrowser", "fileNameBuffer not allocated");
    root.close();
    return;
  }

  // Size `files` once before the fill loop: doubling growth on a large folder
  // holds the old and new string blocks live across the final realloc. The
  // count-only pass reads no names, so filtered-out entries just over-reserve
  // by a few slots.
  size_t entryCount = 0;
  for (auto file = root.openNextFile(); file; file = root.openNextFile()) ++entryCount;
  root.rewindDirectory();
  files.reserve(entryCount);

  for (auto file = root.openNextFile(); file; file = root.openNextFile()) {
    file.getName(fileNameBuffer.get(), NAME_BUFFER_SIZE);
    const bool isDirectory = file.isDirectory();
    if (strcmp(fileNameBuffer.get(), "System Volume Information") == 0) {
      continue;
    }

    if (isDirectory) {
      files.emplace_back(std::string(fileNameBuffer.get()) + "/");
    } else {
      std::string_view filename{fileNameBuffer.get()};
      if (mode == Mode::PickFirmware) {
        // Firmware picker: only show .bin files.
        if (FsHelpers::checkFileExtension(filename, ".bin")) {
          files.emplace_back(filename);
        }
      } else if (FsHelpers::hasReflowableBookExtension(filename) || FsHelpers::hasImageExtension(filename)) {
        files.emplace_back(filename);
      }
    }
  }
  root.close();
  FsHelpers::sortFileList(files);

  // Folders come before files, so with both the letters would go from A to Z twice.
  letters.clear();
  if (files.empty() || (files.front().back() == '/') != (files.back().back() == '/')) return;
  for (size_t i = 0; i < files.size(); ++i) ListScrollbar::addLetter(letters, static_cast<int>(i), files[i]);
}

// fui::ListProps::rowProvider — formats row `index` from files[index] into the
// activity's scratch buffers on demand. Runs on the render task only for the
// rows the list actually lays out, so nothing per-file is materialized beyond
// `files` itself. The label/value pointers stay valid until the next call,
// which is all the provider contract requires.
void FileBrowserActivity::provideRow(void* ctx, const uint16_t index, fui::ListItem& item) {
  auto* self = static_cast<FileBrowserActivity*>(ctx);
  if (index >= self->files.size()) return;
  const std::string& entry = self->files[index];
  formatFileName(entry, self->rowNameBuf, sizeof(self->rowNameBuf));
  item.label = self->rowNameBuf;
  formatFileExtension(entry, self->rowExtBuf, sizeof(self->rowExtBuf));
  if (self->rowExtBuf[0] != '\0') {
    item.value = self->rowExtBuf;
  }
  item.actionValue = static_cast<int16_t>(index);
}

// Batch-prewarm the CJK fallback glyphs for a bounded window of display names
// starting at the viewport top — one SD pass per list page (the reader TOC's
// refreshTocWindow pattern) instead of one unbounded pass over the whole
// folder. Getter form: no concatenated copy (a bare-new string append aborts
// under heap pressure). The last index covers the header: basepath
// (possibly a CJK folder name) draws in the same small font, so it must live
// in the same batch or it would evict the rows' glyphs when the heap gate
// disables union merging. (prewarmFallbackText appends the truncation
// ellipsis.)
void FileBrowserActivity::prewarmRowGlyphs(const int start) {
  const int total = static_cast<int>(files.size());
  int clamped = start;
  if (clamped > total - PREWARM_WINDOW) clamped = total - PREWARM_WINDOW;
  if (clamped < 0) clamped = 0;
  if (clamped == prewarmedStart) return;
  prewarmedStart = clamped;
  const int count = total - clamped < PREWARM_WINDOW ? total - clamped : PREWARM_WINDOW;

  struct PrewarmCtx {
    FileBrowserActivity* self;
    int first;
    int count;
  } prewarmCtx{this, clamped, count};
  renderer.prewarmFallbackText(
      UI_10_FONT_ID,
      [](const void* ctx, uint32_t i) -> const char* {
        auto* c = const_cast<PrewarmCtx*>(static_cast<const PrewarmCtx*>(ctx));
        if (i < static_cast<uint32_t>(c->count)) {
          formatFileName(c->self->files[c->first + i], c->self->rowNameBuf, sizeof(c->self->rowNameBuf));
          return c->self->rowNameBuf;
        }
        return c->self->basepath.c_str();
      },
      &prewarmCtx, static_cast<uint32_t>(count) + 1);
}

void FileBrowserActivity::onEnter() {
  UiListActivity::onEnter();

  fileNameBuffer = makeUniqueNoThrow<char[]>(NAME_BUFFER_SIZE);
  if (!fileNameBuffer) {
    LOG_ERR("FileBrowser", "malloc failed for name buffer");
    return;
  }

  auto root = Storage.open(basepath.c_str());
  if (!root) {
    basepath = "/";
    loadFiles();
  } else if (!root.isDirectory()) {
    const std::string oldPath = basepath;
    basepath = FsHelpers::extractFolderPath(basepath);
    loadFiles();

    const auto pos = oldPath.find_last_of('/');
    const std::string fileName = oldPath.substr(pos + 1);
    // The first screen build pulls the viewport to it (ListNav follow-on-build).
    nav.selected = static_cast<int>(findEntry(fileName));
  } else {
    loadFiles();
  }
}

void FileBrowserActivity::saveState(const JsonObject state) const {
  UiListActivity::saveState(state);
  state["path"] = basepath;
}

void FileBrowserActivity::onExit() {
  Activity::onExit();
  files.clear();
  fileNameBuffer.reset();
}

// To avoid traversing directories twice (once for cache clearing, once for deletion),
// we do both in one pass here, instead of using Storage.removeDir
bool FileBrowserActivity::removeDirFile(const std::string& fullPath) {
  auto file = Storage.open(fullPath.c_str());
  if (!file) {
    LOG_ERR("FileBrowser", "Failed to open for metadata clearing: %s", fullPath.c_str());
    return false;
  }

  if (!file.isDirectory()) {
    file.close();
    return removeBookFile(fullPath);
  }
  file.close();

  if (!fileNameBuffer) {
    LOG_ERR("FileBrowser", "fileNameBuffer not allocated");
    return false;
  }

  // Stack of (dirPath, postOrder): postOrder=true means rmdir this path after children are processed.
  std::vector<std::pair<std::string, bool>> stack;
  stack.reserve(16);
  stack.push_back({fullPath, false});

  while (!stack.empty()) {
    auto [currentPath, postOrder] = std::move(stack.back());
    stack.pop_back();

    if (postOrder) {
      if (!Storage.rmdir(currentPath.c_str())) {
        LOG_ERR("FileBrowser", "Failed to rmdir: %s", currentPath.c_str());
        return false;
      }
      continue;
    }

    auto dir = Storage.open(currentPath.c_str());
    if (!dir) {
      LOG_ERR("FileBrowser", "Failed to open dir: %s", currentPath.c_str());
      return false;
    }
    if (!dir.isDirectory()) {
      LOG_ERR("FileBrowser", "Not a directory: %s", currentPath.c_str());
      return false;
    }

    // Push this dir for post-order rmdir (after all children are processed).
    stack.push_back({currentPath, true});

    dir.rewindDirectory();
    for (auto entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      entry.getName(fileNameBuffer.get(), NAME_BUFFER_SIZE);
      if (strcmp(fileNameBuffer.get(), ".") == 0 || strcmp(fileNameBuffer.get(), "..") == 0) {
        continue;
      }
      std::string entryPath = currentPath;
      if (entryPath.back() != '/') {
        entryPath += "/";
      }
      entryPath += fileNameBuffer.get();

      const bool isDir = entry.isDirectory();
      entry.close();

      if (isDir) {
        stack.push_back({std::move(entryPath), false});
      } else {
        if (!removeBookFile(entryPath)) {
          LOG_ERR("FileBrowser", "Failed to remove file: %s", entryPath.c_str());
          return false;
        }
      }
    }
  }

  return true;
}

void FileBrowserActivity::activateIndex(const int index) {
  (void)index;  // base already synced nav.selected to the tapped row
  // Activation navigates or opens; a lingering flash would gray an unrelated
  // row on the next list.
  app.clearTapFlash();
  activateSelected();
}

void FileBrowserActivity::onRowLongPress(const int index) {
  (void)index;  // base already synced nav.selected to the pressed row
  app.clearTapFlash();
  if (mode == Mode::Books) {
    showEntryActions();
  } else {
    activateSelected();
  }
}

void FileBrowserActivity::activateSelected() {
  if (files.empty()) return;
  // A touch activation can carry a row index captured before a delete/reload
  // shrank the list; the next render re-registers the rows.
  if (nav.selected < 0 || nav.selected >= listCount()) return;

  const std::string& entry = files[nav.selected];
  bool isDirectory = (entry.back() == '/');

  // Firmware picker: select file -> return path; navigate into directories normally.
  if (mode == Mode::PickFirmware && !isDirectory) {
    std::string cleanBasePath = basepath;
    if (cleanBasePath.back() != '/') cleanBasePath += "/";
    ActivityResult res{FilePathResult{cleanBasePath + entry}};
    res.isCancelled = false;
    setResult(std::move(res));
    finish();
    return;
  }

  // buildScreen() runs on the render task and reads basepath plus `files`
  // through the row provider; mutate only under the render lock.
  RenderLock lock(*this);
  // A file open can fail and leave this screen up, so only a directory change edits basepath.
  std::string dir = basepath;
  if (dir.back() != '/') dir += "/";

  if (isDirectory) {
    basepath = dir + entry.substr(0, entry.length() - 1);
    loadFiles();
    nav.selected = 0;
    nav.top = 0;
    lock.unlock();
    requestUpdate();
  } else {
    const std::string fullPath = dir + entry;
    lock.unlock();  // onSelectBook launches an activity; don't hold the lock across it
    onSelectBook(fullPath);
  }
}

void FileBrowserActivity::showEntryActions() {
  if (mode != Mode::Books || files.empty() || optionPopup.isActive() || nav.selected < 0 ||
      nav.selected >= listCount()) {
    return;
  }

  const std::string& entry = files[nav.selected];
  const bool isDirectory = entry.back() == '/';
  const int nameLength = static_cast<int>(isDirectory ? entry.size() - 1 : entry.size());
  snprintf(fileNameBuffer.get(), NAME_BUFFER_SIZE, "%.*s", nameLength, entry.c_str());
  utf8ComposeNfcInPlace(fileNameBuffer.get());

  const char* fileActionOptions[] = {tr(STR_OPEN), tr(STR_DELETE), tr(STR_RENAME)};
  RenderLock lock(*this);
  optionPopup.show("", fileNameBuffer.get(), fileActionOptions, 3, /*currentIndex=*/0,
                   [this](const int index) {
                     if (index == 0) {
                       activateSelected();
                     } else if (index == 1) {
                       deleteSelected();
                     } else if (index == 2) {
                       startRename();
                     }
                   });
  lock.unlock();
  requestUpdate();
}

void FileBrowserActivity::deleteSelected() {
  if (files.empty() || nav.selected < 0 || nav.selected >= listCount()) return;

  std::string cleanBasePath = basepath;
  if (cleanBasePath.back() != '/') cleanBasePath += "/";
  const std::string entry = files[nav.selected];
  const std::string fullPath = cleanBasePath + entry;

  auto handler = [this, fullPath](const ActivityResult& res) {
    if (res.isCancelled) {
      LOG_DBG("FileBrowser", "Delete cancelled by user");
      return;
    }

    LOG_DBG("FileBrowser", "Attempting to delete: %s", fullPath.c_str());
    if (!removeDirFile(fullPath)) {
      LOG_ERR("FileBrowser", "Failed to delete: %s", fullPath.c_str());
      return;
    }

    LOG_DBG("FileBrowser", "Deleted successfully");
    {
      RenderLock lock(*this);
      loadFiles();
      if (files.empty()) {
        nav.selected = 0;
      } else if (nav.selected >= listCount()) {
        nav.selected = listCount() - 1;
      }
      nav.follow(listCount());
    }
    requestUpdate(true);
  };

  // A file is deleted at once. A folder asks in a second sheet, because
  // everything inside goes with it.
  if (entry.back() != '/') {
    handler(ActivityResult{});
    return;
  }
    const std::string name = utf8ComposeNfc(entry.substr(0, entry.size() - 1));
    const char* const options[] = {tr(STR_DELETE)};
    {
      RenderLock lock(*this);
      optionPopup.showMessage(tr(STR_DELETE_FOLDER), name.c_str(), tr(STR_DELETE_FOLDER_WARNING), options, 1,
                              /*currentIndex=*/-1,
                              [handler = std::move(handler)](int) { handler(ActivityResult{}); });
      redrawSheetBackground = true;
    }
    requestUpdate();
}

void FileBrowserActivity::startRename() {
  if (files.empty() || nav.selected < 0 || nav.selected >= listCount()) return;

  const std::string oldEntry = files[nav.selected];
  const bool isDirectory = oldEntry.back() == '/';

  std::string cleanBasePath = basepath;
  if (cleanBasePath.back() != '/') cleanBasePath += "/";
  const std::string oldPath = cleanBasePath + (isDirectory ? oldEntry.substr(0, oldEntry.size() - 1) : oldEntry);
  // A folder has no extension; its whole name is the field's text.
  const std::string extension = isDirectory ? std::string() : getFileExtension(oldEntry);
  const std::string nameOnly = isDirectory ? oldEntry.substr(0, oldEntry.size() - 1) : oldEntry;
  const std::string initialStem = utf8ComposeNfc(nameOnly.substr(0, nameOnly.size() - extension.size()));
  const size_t maxStemLength = NAME_BUFFER_SIZE - extension.size() - 1;
  auto keyboard = makeUniqueNoThrow<KeyboardEntryActivity>(renderer, mappedInput, tr(STR_RENAME), initialStem,
                                                           maxStemLength, InputType::Text);
  if (!keyboard) {
    LOG_ERR("FileBrowser", "OOM: rename keyboard");
    return;
  }
  // Figma "Rename": the current name, quoted, at the right of the header.
  keyboard->setHeaderValue("\xe2\x80\x9c" + initialStem + "\xe2\x80\x9d");
  startActivityForResult(std::move(keyboard),
                         [this, oldPath, oldEntry, extension, isDirectory](const ActivityResult& result) {
                           if (result.isCancelled) return;
                           const std::string& text = std::get<KeyboardResult>(result.data).text;
                           if (isDirectory) {
                             renameSelectedFolder(oldPath, oldEntry, text);
                           } else {
                             renameSelectedFile(oldPath, oldEntry, text, extension);
                           }
                         });
}

void FileBrowserActivity::renameSelectedFile(const std::string& oldPath, const std::string& oldEntry,
                                             const std::string& newStem, const std::string& extension) {
  const std::string newEntry = newStem + extension;
  if (newStem.empty() || newEntry.size() >= NAME_BUFFER_SIZE || !FsHelpers::isSafePathComponent(newEntry)) {
    LOG_ERR("FileBrowser", "Invalid rename target: %s", newEntry.c_str());
    return;
  }
  if (newEntry == utf8ComposeNfc(oldEntry)) return;

  const std::string parentPath = FsHelpers::extractFolderPath(oldPath);
  const std::string newPath = (parentPath == "/" ? parentPath : parentPath + "/") + newEntry;
  if (Storage.exists(newPath.c_str())) {
    LOG_ERR("FileBrowser", "Rename target already exists: %s", newPath.c_str());
    return;
  }

  const std::string oldCachePath = getBookCachePath(oldPath);
  // Key only: an old path-only cache for newPath belongs to a different book.
  const std::string newCachePath = FsHelpers::hasReflowableBookExtension(newPath)
                                       ? Epub::makeCachePath(newPath, "/.crosspoint", oldPath)
                                       : getBookCachePath(newPath);
  const bool hasBookmarks = FsHelpers::hasReflowableBookExtension(oldPath);
  const std::string oldBookmarkPath = hasBookmarks ? BookmarkUtil::getBookmarkPath(oldPath) : "";
  const std::string newBookmarkPath = hasBookmarks ? BookmarkUtil::getBookmarkPath(newPath) : "";
  bool cacheMoved = false;
  bool bookmarksMoved = false;
  if (!moveStatePath(oldCachePath, newCachePath, cacheMoved)) return;
  if (!moveStatePath(oldBookmarkPath, newBookmarkPath, bookmarksMoved)) {
    rollBackStatePath(oldCachePath, newCachePath, cacheMoved);
    return;
  }
  // Sidecars travel with the book: a protected book separated from its key no
  // longer opens.
  static constexpr const char* SIDECARS[] = {".key", ".rights"};
  bool sidecarMoved[std::size(SIDECARS)] = {};
  bool sidecarsOk = true;
  for (size_t i = 0; sidecarsOk && i < std::size(SIDECARS); i++) {
    sidecarsOk = moveStatePath(oldPath + SIDECARS[i], newPath + SIDECARS[i], sidecarMoved[i]);
  }
  if (!sidecarsOk || !ClippingStore::moveBook(oldPath, newPath)) {
    LOG_ERR("FileBrowser", "Failed to rename file: %s -> %s", oldPath.c_str(), newPath.c_str());
    for (size_t i = 0; i < std::size(SIDECARS); i++) {
      rollBackStatePath(oldPath + SIDECARS[i], newPath + SIDECARS[i], sidecarMoved[i]);
    }
    rollBackStatePath(oldBookmarkPath, newBookmarkPath, bookmarksMoved);
    rollBackStatePath(oldCachePath, newCachePath, cacheMoved);
    return;
  }

  sleepImageChanged(newPath.c_str());
  RECENT_BOOKS.updatePath(oldPath, newPath, oldCachePath, newCachePath);
  READ_STATE.updatePath(oldPath, newPath);
  syncEngine::sleepBookMoved(oldPath, newPath);
  if (APP_STATE.openEpubPath == oldPath) {
    APP_STATE.openEpubPath = newPath;
    if (!APP_STATE.saveToFile()) LOG_ERR("FileBrowser", "Failed to save renamed open-book path");
  }

  {
    RenderLock lock(*this);
    loadFiles();
    nav.selected = static_cast<int>(findEntry(newEntry));
    nav.follow(listCount());
  }
  requestUpdate(true);
}

namespace {
// Files below `dir` whose state lives outside the folder (books, images), as paths relative to `dir`.
// Depth is capped like ClippingStore's folder move. `name` is a scratch buffer of `nameSize` bytes.
void collectStatefulFiles(const std::string& dir, const std::string& rel, std::vector<std::string>& out, char* name,
                          const size_t nameSize, const size_t depth) {
  if (depth > 32) return;
  HalFile root = Storage.open(dir.c_str());
  if (!root || !root.isDirectory()) return;
  for (HalFile entry = root.openNextFile(); entry; entry = root.openNextFile()) {
    if (entry.getName(name, nameSize) == 0) continue;
    const std::string entryName = name;
    if (entryName == "." || entryName == "..") continue;
    const std::string entryRel = rel.empty() ? entryName : rel + "/" + entryName;
    if (entry.isDirectory()) {
      entry.close();
      collectStatefulFiles(dir + "/" + entryName, entryRel, out, name, nameSize, depth + 1);
    } else if (!getBookCachePath(entryName).empty() || FsHelpers::hasImageExtension(entryName)) {
      out.push_back(entryRel);
    }
  }
}

// A book moved with its folder: its cache, bookmarks, recents entry, finished mark and the book the
// device would sync at sleep follow the new path. Not fatal when one fails: the book is already in
// place, and a cache that stays behind is rebuilt on the next open.
void moveBookState(const std::string& oldPath, const std::string& newPath) {
  if (FsHelpers::hasImageExtension(oldPath)) {
    sleepImageChanged(oldPath.c_str());
    sleepImageChanged(newPath.c_str());
    return;
  }
  const std::string oldCachePath = getBookCachePath(oldPath);
  const std::string newCachePath = getBookCachePath(newPath);
  bool cacheMoved = false;
  if (!moveStatePath(oldCachePath, newCachePath, cacheMoved)) LOG_ERR("FileBrowser", "Cache stays at old path");
  if (FsHelpers::hasReflowableBookExtension(oldPath)) {
    bool bookmarksMoved = false;
    moveStatePath(BookmarkUtil::getBookmarkPath(oldPath), BookmarkUtil::getBookmarkPath(newPath), bookmarksMoved);
  }
  RECENT_BOOKS.updatePath(oldPath, newPath, oldCachePath, cacheMoved ? newCachePath : oldCachePath);
  READ_STATE.updatePath(oldPath, newPath);
  syncEngine::sleepBookMoved(oldPath, newPath);
  if (APP_STATE.openEpubPath == oldPath) {
    APP_STATE.openEpubPath = newPath;
    if (!APP_STATE.saveToFile()) LOG_ERR("FileBrowser", "Failed to save renamed open-book path");
  }
}
}  // namespace

void FileBrowserActivity::renameSelectedFolder(const std::string& oldPath, const std::string& oldEntry,
                                               const std::string& newName) {
  if (newName.empty() || newName.size() >= NAME_BUFFER_SIZE || !FsHelpers::isSafePathComponent(newName)) {
    LOG_ERR("FileBrowser", "Invalid folder rename target: %s", newName.c_str());
    return;
  }
  if (newName == utf8ComposeNfc(oldEntry.substr(0, oldEntry.size() - 1))) return;

  const std::string parentPath = FsHelpers::extractFolderPath(oldPath);
  const std::string newPath = (parentPath == "/" ? parentPath : parentPath + "/") + newName;
  if (Storage.exists(newPath.c_str())) {
    LOG_ERR("FileBrowser", "Rename target already exists: %s", newPath.c_str());
    return;
  }

  // One list of relative paths, built once for this rename and freed on return.
  std::vector<std::string> inside;
  if (fileNameBuffer) collectStatefulFiles(oldPath, "", inside, fileNameBuffer.get(), NAME_BUFFER_SIZE, 0);

  // Renames the folder and moves the clippings of every book inside (rolled back together on failure).
  if (!ClippingStore::moveBook(oldPath, newPath)) {
    LOG_ERR("FileBrowser", "Failed to rename folder: %s -> %s", oldPath.c_str(), newPath.c_str());
    return;
  }
  for (const std::string& rel : inside) moveBookState(oldPath + "/" + rel, newPath + "/" + rel);

  {
    RenderLock lock(*this);
    loadFiles();
    nav.selected = static_cast<int>(findEntry(newName + "/"));
    nav.follow(listCount());
  }
  requestUpdate(true);
}

void FileBrowserActivity::showFolder(const std::string& path) {
  // A revealed delete cell belongs to a row of the old folder.
  {
    // buildScreen() runs on the render task and reads basepath plus `files`
    // through the row provider; mutate only under the render lock.
    RenderLock lock(*this);
    const std::string oldPath = basepath;
    basepath = path;
    loadFiles();

    nav.selected = 0;
    const std::string prefix = path == "/" ? path : path + "/";
    if (oldPath.size() > prefix.size() && oldPath.compare(0, prefix.size(), prefix) == 0) {
      const size_t end = oldPath.find('/', prefix.size());
      nav.selected = static_cast<int>(findEntry(oldPath.substr(prefix.size(), end - prefix.size()) + "/"));
    }
    nav.top = 0;
    nav.follow(listCount());
  }
  requestUpdate();
}

// Rows (Figma "SD card" / "Examples"): folder, book, image, font or any other file.
UIIcon FileBrowserActivity::rowIcon(const int index) const {
  const std::string& name = files[index];
  if (name.empty()) return UIIcon::FileOther;
  if (name.back() == '/') return UIIcon::FileFolder;
  if (FsHelpers::hasEpubExtension(name) || FsHelpers::hasTxtExtension(name) || FsHelpers::hasMarkdownExtension(name)) {
    return UIIcon::FileBook;
  }
  if (FsHelpers::hasImageExtension(name)) return UIIcon::FileImage;
  if (FsHelpers::checkFileExtension(name, ".ttf") || FsHelpers::checkFileExtension(name, ".otf")) {
    return UIIcon::FileFont;
  }
  return UIIcon::FileOther;
}

bool FileBrowserActivity::handleTileTap() {
  int x = 0;
  int y = 0;
  if (!mappedInput.wasScreenTapped(x, y)) return false;
  int tile = 0;
  {
    RenderLock lock(*this);
    while (tile < TILES && !audioui::contains(tiles[tile], x, y)) ++tile;
  }
  if (tile == TILES) return false;
  haptic_feedback::touchAction();
  app.clearTapFlash();
  switch (tile) {
    case USB:
      activityManager.goToUsbDrive();
      break;
    case WIFI:
      activityManager.goToFileTransfer();
      break;
    default:
      openFinder(tile);
      break;
  }
  return true;
}

void FileBrowserActivity::openFinder(const int tile) {
  noteStep({screenstate::Step::Kind::Action, tile, {}});
  auto screen = makeUniqueNoThrow<AudioFindActivity>(
      renderer, mappedInput,
      tile == PODCASTS ? AudioFindActivity::What::Podcasts : AudioFindActivity::What::Audiobooks);
  if (!screen) {
    LOG_ERR("FileBrowser", "OOM: audio finder");
    return;
  }
  startActivityForResult(std::move(screen), [this](const ActivityResult&) {
    {
      // It can have made folders.
      RenderLock lock(*this);
      loadFiles();
      nav.follow(listCount());
    }
    requestUpdate();
  });
}

bool FileBrowserActivity::repeat(const screenstate::Step& step, const std::string& child) {
  if (step.kind != screenstate::Step::Kind::Action || (step.index != PODCASTS && step.index != AUDIOBOOKS)) {
    return UiListActivity::repeat(step, child);
  }
  openFinder(step.index);
  return true;
}

bool FileBrowserActivity::handleCustomInput() {
  if (optionPopup.handleInput(mappedInput, [this] { requestUpdate(); })) return true;
  if (handleTileTap()) return true;

  // Long press BACK (1s+) goes to root folder (Books mode only).
  // In firmware-pick mode we keep navigation simple: short Back = up dir / cancel.
  if (mode == Mode::Books && mappedInput.wasReleased(MappedInputManager::Button::Back) &&
      mappedInput.getHeldTime() >= GO_HOME_MS && basepath != "/") {
    {
      // buildScreen() runs on the render task and reads basepath plus `files`
      // through the row provider; mutate only under the render lock.
      RenderLock lock(*this);
      basepath = "/";
      loadFiles();
      nav.selected = 0;
      nav.top = 0;
    }
    requestUpdate();
    return true;
  }

  return false;
}

bool FileBrowserActivity::handleButtons() {
  if (mode == Mode::Books && mappedInput.wasLongPressed(MappedInputManager::Button::Confirm, GO_HOME_MS)) {
    if (nav.selected >= 0 && nav.selected < listCount()) longPressRow(nav.selected);
    return true;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    activateSelected();
    return true;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    // Short press: go up one directory, or go home if at root
    if (mappedInput.getHeldTime() < GO_HOME_MS) {
      if (basepath != "/") {
        showFolder(basepath.substr(0, std::max<size_t>(1, basepath.rfind('/'))));
      } else if (mode == Mode::PickFirmware) {
        // Firmware picker at root: cancel back to caller instead of going home.
        ActivityResult res;
        res.isCancelled = true;
        setResult(std::move(res));
        finish();
      } else {
        onGoHome();
      }
    }
    return true;
  }

  return false;
}

void FileBrowserActivity::render(RenderLock&& lock) {
  // A sheet opened from a sheet: redraw the list, or the first one shows behind it.
  if (std::exchange(redrawSheetBackground, false) && optionPopup.isActive()) {
    renderer.clearScreen();
    drawChrome();
    renderUi();
  }
  if (optionPopup.processRender(renderer, mappedInput)) return;
  UiListActivity::render(std::move(lock));
}

std::string getFileExtension(const std::string& filename) {
  if (filename.back() == '/') {
    return "";
  }
  const auto pos = filename.rfind('.');
  return filename.substr(pos);
}

void FileBrowserActivity::buildScreen(UiScreen& screen) {
  const auto& metrics = UITheme::getMetrics();
  const Rect content = UITheme::getContentArea(renderer);
  const int bottomInset = renderer.getScreenHeight() - content.y - content.height;
  screen.setContentMarginFromScreen(fui::Insets{static_cast<int16_t>(metrics.topPadding + metrics.headerHeight), 0,
                                                static_cast<int16_t>(bottomInset), 0});
  fui::ListProps props;
  prepareThemedRows(props);

  if (files.empty()) {
    return;
  }

  props.rowProvider = &FileBrowserActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(files.size());
  props.action = ACTION_ROW;
  // Tap opens/navigates; long-press shows entry actions (physical buttons stay in loop()).
  props.inputMask = fui::InputTouch | fui::InputLongPress;
  props.valueInset = 8;  // air between the extension and the row edge
  // Names use up to two small-font lines; shared list layout sizes each row.
  fui::TextStyle label = screen.theme().smallText;
  label.maxLines = 2;
  props.labelText = label;

  // The trailing value here is just the short extension: skip the balanced
  // 60%-band wrap cap and let both name lines run the full width before it.
  props.balanceWrappedLabelWithValue = false;
  syncListViewport(screen, props);
  // Prewarm the window at the final viewport (syncListViewport just applied
  // follow/clamping to nav.top) before the list resolves rows through the
  // provider.
  prewarmRowGlyphs(nav.top);
  drawRows(screen, props);
}

void FileBrowserActivity::drawChrome() {
  const auto& metrics = UITheme::getMetrics();
  const Rect band{0, metrics.topPadding, renderer.getScreenWidth(), metrics.headerHeight};
  const std::string name = atTop()            ? std::string()
                           : basepath == "/" ? std::string(tr(STR_SD_CARD))
                                             : basepath.substr(basepath.rfind('/') + 1);
  GUI.drawHeader(renderer, band, name.c_str(), nullptr, /*backButton=*/!atTop(), /*battery=*/mode == Mode::Books);
  drawAddRow();

  if (files.empty()) {
    const Rect content = UITheme::getContentArea(renderer);
    const int top = metrics.topPadding + metrics.headerHeight;
    GUI.drawEmptyState(renderer, Rect{content.x, top, content.width, content.y + content.height - top},
                       Theme::EmptyIcon::File, mode == Mode::PickFirmware ? tr(STR_NO_BIN_FILES) : tr(STR_NO_FILES_FOUND),
                       nullptr);
  }
}

// The ways to put something on the card, each under an icon of the strip. A folder has its name there.
void FileBrowserActivity::drawAddRow() {
  std::fill(std::begin(tiles), std::end(tiles), Rect{});
  // A status line message takes the row while it lasts.
  if (!atTop() || statusline::text()) return;
  const Rect row = stripActionCell(renderer);
  constexpr int FONT = UI_12_FONT_ID;  // as the name of a folder in its place
  renderer.drawText(FONT, designToLogical(renderer, 16), row.y + (row.height - renderer.getLineHeight(FONT)) / 2,
                    tr(STR_ADD), true, EpdFontFamily::BOLD);
  const MaskArt* const icons[TILES] = {&icon_k_usb, &icon_k_wifi, &icon_k_podcast, &icon_k_audiobook};
  for (int i = 0; i < TILES; ++i) {
    tiles[i] = stripActionCell(renderer, TILES - i);
    stripAction(renderer, *icons[i], TILES - i);
  }
}

size_t FileBrowserActivity::findEntry(const std::string& name) const {
  const auto entry = std::find(files.begin(), files.end(), name);
  return entry != files.end() ? static_cast<size_t>(entry - files.begin()) : 0;
}
