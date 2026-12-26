#pragma once

#include <Print.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Finds the text of a note in the XHTML of a chapter, written to it in pieces of any size. The note is the block that
// the anchor of a note's number names, or the one that it stands at the start of. What comes out is paragraphs with
// italics, bold, and raised or lowered text, and nothing else.
//
// A link with a short text can also lead back from the note to its number, to a heading or to a whole chapter. The
// anchor is then in the middle of a paragraph, on a heading, or on far more text than a note has: no note.
class NoteText final : public Print {
 public:
  explicit NoteText(std::string anchor) : anchor_(std::move(anchor)) {}

  // Whether a link with this text can be the number of a note: 12, *, iv, b, 3a.
  static bool isNumber(std::string_view text);

  size_t write(uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, size_t length) override;

  // Nothing after this matters: the note is complete, or there is none.
  bool done() const { return state_ == State::Found || state_ == State::None; }
  bool found() const { return state_ == State::Found; }
  // The note as an XHTML document.
  std::string take();

 private:
  enum class State : uint8_t { Seeking, Inside, Found, None };
  enum class Token : uint8_t { Text, Tag, Comment };
  enum class Kind : uint8_t { Inline, Block, Container, Heading, Skipped };

  struct Element {
    Kind kind;
    bool widens;  // a list item, definition or table row: a note that starts in it is all of it
    uint32_t textBefore;
  };

  static Kind kindOf(std::string_view name);
  void text(char c);
  void tag();
  void open(std::string_view name, bool selfClosing);
  void close(std::string_view name);
  void boundary();
  void start(std::string_view name, bool selfClosing);
  void finish();
  void put(std::string_view markup) { out_.append(markup); }
  void putSpace();
  void breakParagraph();
  bool atParagraphStart() const;  // in out_, which is never empty while Inside
  bool hasAnchor() const;

  const std::string anchor_;
  State state_ = State::Seeking;
  Token token_ = Token::Text;
  char quote_ = 0;
  std::string tag_;             // the tag being read, without its brackets
  std::vector<Element> open_;   // the elements around the current position
  uint32_t skippedAt_ = 0;      // depth of the element whose text does not count (style, script); 0: none
  uint32_t text_ = 0;           // characters so far, without spaces
  uint32_t blockText_ = 0;      // text_ where the current block began
  bool inEntity_ = false;

  std::string out_;
  std::string lead_;              // the last few characters before the anchor, "3. " for example
  std::vector<std::string> style_;  // the open tags in out_
  uint32_t startText_ = 0;        // text_ where the note began
  size_t scope_ = 0;              // the note ends when this many elements are open; 0: at the end of the next block
  size_t linkAt_ = std::string::npos;  // where the text of the current link begins in out_
  bool space_ = false;
};
