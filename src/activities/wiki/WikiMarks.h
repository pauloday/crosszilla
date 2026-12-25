#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace wiki {

// An article someone read or saved. The title finds it again when a rebuilt archive gives it another id.
struct Mark {
  uint32_t articleId = 0;
  uint32_t position = 0;  // how far into the text, in characters: it holds when the font changes
  std::string title;
  // Counts up with every article that is read, in any archive: the higher, the later. 0 in files without it.
  uint32_t turn = 0;
};

// The recently read and the saved articles of one archive, newest first. After PocketWiki's Library.h, which keeps one
// list for all archives; here each archive has its own file.
class Marks {
 public:
  static constexpr size_t RECENT_MAX = 50;
  static constexpr size_t SAVED_MAX = 200;

  const std::vector<Mark>& recent() const { return recent_; }
  const std::vector<Mark>& saved() const { return saved_; }

  void read(uint32_t articleId, const std::string& title, uint32_t position, uint32_t turn);
  uint32_t lastTurn() const;
  bool isSaved(const std::string& title) const;
  // Returns whether the article is saved now.
  bool toggleSaved(uint32_t articleId, const std::string& title, uint32_t position);
  // A saved article keeps the place it was left at.
  void left(const std::string& title, uint32_t position);

  std::string serialize() const;
  void parse(const std::string& text);

 private:
  std::vector<Mark> recent_;
  std::vector<Mark> saved_;
};

}  // namespace wiki
