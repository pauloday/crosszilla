#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// Looks for words in the text of a chapter, an (X)HTML file that comes in parts. A match starts at the start of a word;
// capitals, accents, the kind of quotes and the breaks of the lines make no difference. No Arduino in here.
class TextFinder {
 public:
  struct Hit {
    uint32_t offset = 0;  // in code points of the visible text, as the reader counts them
    std::string text;     // the words around it
  };

  // The shortest text that is looked for, in bytes. A shorter one is in every book.
  static constexpr size_t SHORTEST = 3;

  // `wanted` as it was typed. After `limit` hits write() asks to stop.
  TextFinder(const std::string& wanted, size_t limit);

  // False when no more is needed.
  bool write(const uint8_t* bytes, size_t length);
  // After the last part.
  void end();
  // For another file. The hits stay.
  void restart();

  std::vector<Hit> hits;

  // A letter as it is compared, from 0 to a few bytes long: "É" is "e". `letter` tells if words are made of it.
  static void fold(uint32_t cp, std::string& out, bool& letter);

 private:
  enum class In : uint8_t { Text, Entity, Tag, Quoted, Comment };
  struct Candidate {
    size_t matched;
    uint32_t offset;
    uint64_t at;  // in the text since the start of the file
  };

  void byte(char c);
  void tagEnds();
  void letter(uint32_t cp);
  void show(uint32_t cp);  // a letter of the text, or a space where there is none in the file
  void finish();

  const size_t limit_;
  std::string wanted_;

  In in_ = In::Text;
  char quote_ = 0;
  std::string held_;    // of a tag or an entity
  std::string hidden_;  // the element that is not shown, until it ends
  bool body_ = false;
  uint32_t cp_ = 0;  // a letter of several bytes
  int more_ = 0;
  uint32_t offset_ = 0;

  bool space_ = true;     // the last one was a space
  bool wordBefore_ = false;  // the last one belongs to a word
  std::vector<Candidate> candidates_;
  std::string text_;    // the last part of it
  uint64_t textAt_ = 0;  // where that starts
  bool open_ = false;   // a hit whose words are still coming
  size_t openEnd_ = 0;
  std::string folded_;
};

// The chapters of an EPUB in reading order, from its package file; `folder` is where that is, "OEBPS/" or empty. The
// table of contents is left out.
std::vector<std::string> chaptersOf(const std::string& package, const std::string& folder);
// The path of the package file, from META-INF/container.xml.
std::string packageOf(const std::string& container);
