#pragma once

#include <Epub.h>

#include <memory>
#include <string>
#include <vector>

#include "activities/UiListActivity.h"
#include "activities/reader/TocRowWindow.h"

// Kaft "Book details": under a header that holds the Information / Chapters control, either one row
// per fact the book carries (title, author, status, file name, language, series, ISBN, ASIN; rows with
// no value are left out) or the book's chapters, in the reader's chapter list rows (TocRowWindow).
// Chapter rows only show; tapping one does nothing.
class BookDetailsActivity final : public UiListActivity {
 public:
  BookDetailsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string path, std::string title,
                      std::string author);

  void onEnter() override;
  void saveState(JsonObject state) const override;
  bool restoreState(JsonObjectConst state) override;

 protected:
  int listCount() const override;
  freeink::ui::ListNav& activeNav() override { return chapters ? chaptersNav : nav; }
  bool handleCustomInput() override;
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int) override {}
  const char* headerTitle() const override;
  void drawChrome() override;
  UIIcon rowIcon(int index) const override;
  bool rowValueMedium(int) const override { return true; }
  bool themedPartialRow() const override { return true; }

 private:
  struct Row {
    const char* label;
    std::string value;
    bool inSeries = false;  // the indented "Book in series" row
  };

  void collect();
  void showChapters(bool show);

  std::string path;
  std::string title;
  std::string author;
  std::vector<Row> rows;
  std::vector<freeink::ui::ListItem> items;
  BaseTheme::SegmentedHeaderLayout headerHits;  // written by the render task
  bool chapters = false;                        // the Chapters tab is showing
  freeink::ui::ListNav chaptersNav;
  std::shared_ptr<Epub> epub;  // loaded from the book's cache the first time Chapters opens; null if it has none
  bool epubTried = false;
  TocRowWindow window;
};
