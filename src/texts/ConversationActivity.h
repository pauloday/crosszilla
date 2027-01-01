#pragma once

#include <string>

#include "TextStore.h"
#include "activities/wiki/WritingActivity.h"

// A conversation: the newest messages above the line for the next one. Swipes show older ones.
class ConversationActivity final : public WritingActivity {
 public:
  ConversationActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, TextStore& store, std::string name);
  void onEnter() override;

 protected:
  std::string title() const override { return name_; }
  void drawContent(const Rect& area) override;
  Entry entry() const override;
  void onDone() override;
  void onKeysMoved() override;
  void turn(int pages) override;

 private:
  // A message, or a part of one that is too long for a page.
  struct Block {
    const TextStore::Message* message = nullptr;
    int part = 0;
    std::vector<std::string> lines;
    std::string above;  // who wrote it, in a group
    std::string below;  // that it is not sent yet
    std::string day;
    int height = 0;
    int width = 0;
  };
  // The last part for LAST_PART.
  Block block(const std::vector<TextStore::Message>& messages, int index, int part, int width, int maxHeight) const;
  void drawBlock(const Block& block, const Rect& area, int y) const;
  bool isGroup() const;

  TextStore& store_;
  const std::string name_;
  // The last part of a message on screen (index * PARTS_MAX + part), -1 for the newest. Older pages end before the first
  // one of the page after them.
  int last_ = -1;
  int first_ = 0;                // render task: the first one on screen
  std::vector<int> newerEnds_;   // of the pages after this one
};
