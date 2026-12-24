#pragma once

#include <memory>
#include <string>
#include <vector>

#include "activities/UiListActivity.h"
#include "components/FloatingButton.h"
#include "components/OptionPopup.h"
#include "components/UITheme.h"

class FileBrowserActivity final : public UiListActivity {
 public:
  // Books = standard reader browser; PickFirmware = filter to .bin only and return path via ActivityResult.
  enum class Mode { Books, PickFirmware };

 private:
  // File actions
  bool removeDirFile(const std::string& fullPath);
  void showEntryActions();
  void startRename();
  void renameSelectedFile(const std::string& oldPath, const std::string& oldEntry, const std::string& newStem,
                          const std::string& extension);
  // Renames a folder; the state of every book inside (caches, bookmarks, recents, finished marks) follows.
  void renameSelectedFolder(const std::string& oldPath, const std::string& oldEntry, const std::string& newName);
  void deleteSelected();

  Mode mode = Mode::Books;

  // Files state
  std::string basepath = "/";
  std::vector<std::string> files;
  std::unique_ptr<char[]> fileNameBuffer;
  OptionPopup optionPopup;
  bool redrawSheetBackground = false;  // guarded by the render lock

  // Pull-based rows: the SDK list resolves each drawn row on demand through
  // provideRow() (fui::ListProps::rowProvider), so the only per-file
  // residency is `files` itself — no full-length rowNames/rowExtensions/
  // rowItems arrays (a 1000-file folder used to pin ~100KB of vectors plus a
  // heap copy of every display name, which aborted under -fno-exceptions
  // when the contiguous blocks no longer fit). The label/value strings for
  // the row being laid out live in these scratch buffers; the provider
  // contract only needs them valid until the next provideRow() call.
  static constexpr size_t ROW_NAME_BUF_SIZE = 512;  // NAME_BUFFER_SIZE + "[]" + terminator slack
  char rowNameBuf[ROW_NAME_BUF_SIZE]{};
  char rowExtBuf[16]{};
  static void provideRow(void* ctx, uint16_t index, freeink::ui::ListItem& item);

  // CJK fallback glyphs are prewarmed for a bounded window of rows around the
  // viewport (one SD pass per list page, like the reader TOC) instead of the
  // whole folder. -1 = nothing prewarmed; reset by loadFiles().
  static constexpr int PREWARM_WINDOW = 24;
  int prewarmedStart = -1;
  void prewarmRowGlyphs(int start);

  int listCount() const override { return static_cast<int>(files.size()); }
  UIIcon rowIcon(int index) const override;
  UIIcon rowTrailingIcon(int index) const override;
  // Figma "Examples": the extension is label/medium.
  bool rowValueMedium(int) const override { return true; }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
#if FREEINK_CAP_TOUCH
  bool canSwipeDelete(int index) const override { return mode == Mode::Books && index >= 0 && index < listCount(); }
  void swipeDelete(int index) override;
#endif
  // Long-press BACK goes to root; short Back goes up a directory (home/cancel at
  // root), and Confirm activates on release while a hold opens file actions.
  bool handleCustomInput() override;
  bool handleButtons() override;
  std::string rowKey(int index) const override { return files[index]; }
  // The top folder has the icon strip; the folders in it, and the firmware picker, have a title and a back arrow.
  bool hasStrip() const { return mode == Mode::Books && basepath == "/" && GUI.hasLibraryHeader(); }
  int headerHeight() const;
  // Header shows the current folder name (battery indicator via GUI.drawHeader);
  // footer labels depend on path depth and picker mode.
  void drawChrome() override;
  void drawFooter() override;
  void activateSelected();
  // Themes with a breadcrumb bar draw the path there; the header shows the folder's name.
  bool pathInBar() const;
  // A tap on an ancestor in the breadcrumb bar opens that folder.
  bool handleBreadcrumbTap();
  bool handleStripTap();
  // Opens `path`; the folder we came from is selected when it is below it.
  void showFolder(const std::string& path);
  // Breadcrumb bar as last drawn (render task writes, loop task reads).
  BaseTheme::BreadcrumbLayout crumbs;
  BaseTheme::LibraryHeaderLayout stripHits;
  FloatingButton addButton;

  // Data loading
  void loadFiles();
  size_t findEntry(const std::string& name) const;

 public:
  explicit FileBrowserActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string initialPath = "/",
                               Mode mode = Mode::Books);
  void onEnter() override;
  NavTabBar::Tab navTab() const override {
    return mode == Mode::Books ? NavTabBar::Tab::Files : NavTabBar::Tab::None;
  }
  navstrip::Place place() const override {
    return mode == Mode::Books ? navstrip::Place::Files : navstrip::Place::Settings;
  }
  void onExit() override;
  void render(RenderLock&& lock) override;
  void saveState(JsonObject state) const override;
};
