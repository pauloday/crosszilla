#pragma once

#include <string>
#include <utility>
#include <vector>

#include "activities/UiListActivity.h"

// The sections of a wiki article, as a page of their own. A tap finishes with the section's number (PageResult).
class WikiIndexActivity final : public UiListActivity {
 public:
  struct Section {
    std::string title;
    std::string page;  // empty until the layout has come that far
    bool child = false;
  };

  // `current`: the section being read, -1 before the first.
  WikiIndexActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string title,
                    std::vector<Section> sections, const int current)
      : UiListActivity("WikiIndex", renderer, mappedInput),
        title_(std::move(title)),
        sections_(std::move(sections)),
        current_(current) {}

  void onEnter() override;
  std::string contentTitle() const override { return title_; }

 protected:
  int listCount() const override { return static_cast<int>(sections_.size()); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onBackButton() override;
  bool rowChild(const int index) const override { return sections_[index].child; }
  bool hasRowMarks() const override { return true; }
  UIIcon rowMark(const int index) const override { return index == current_ ? UIIcon::Here : UIIcon::None; }
  void drawChrome() override;

 private:
  const std::string title_;
  const std::vector<Section> sections_;
  const int current_;
  std::string count_;
  std::vector<freeink::ui::ListItem> items_;
};
