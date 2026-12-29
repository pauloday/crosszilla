#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "activities/UiListActivity.h"
#include "xray/XRayFile.h"

// People, places, terms and chapters of a book's X-Ray, as far as the reader has come. A tap opens the entry.
class XRayActivity final : public UiListActivity {
 public:
  XRayActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string title,
               std::shared_ptr<const xray::XRayFile> file, const xray::Position& at, std::vector<uint16_t> entries)
      : UiListActivity("XRay", renderer, mappedInput),
        title_(std::move(title)),
        file_(std::move(file)),
        at_(at),
        entries_(std::move(entries)) {}

  // The page of one entry; null when memory is short.
  static std::unique_ptr<Activity> entryPage(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                             const xray::XRayBook& book, uint16_t entry, const xray::Position& at);

 protected:
  int listCount() const override { return static_cast<int>(entries_.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  std::string rowKey(int index) const override;
  const char* headerTitle() const override { return title_.c_str(); }
  // The rows never change, and there can be some hundreds.
  RowHeights rowHeights(const freeink::ui::ListProps&) const override { return RowHeights::Kept; }
  int rowHeight(const freeink::ui::ListProps& props, const ThemedRowOptions& options, int index, int width) override;

 private:
  struct Row {
    std::string title;
    std::string subtitle;
  };

  // The strings of `item` are those of `row`.
  void readRow(int index, Row& row, freeink::ui::ListItem& item) const;

  const std::string title_;
  const std::shared_ptr<const xray::XRayFile> file_;
  const xray::Position at_;
  const std::vector<uint16_t> entries_;
  // The rows on screen.
  std::vector<Row> rows_;
  std::vector<freeink::ui::ListItem> items_;
};
