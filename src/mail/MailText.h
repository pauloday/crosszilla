#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// What is inside a mail: its head, and its text without pictures, colors and layout. Everything here works on strings
// alone, so that it can be tried on a computer.
namespace mail {

struct Head {
  std::string name;     // of who wrote it; the address without one
  std::string address;  // where an answer goes
  std::string subject;
  std::string messageId;
  int64_t date = 0;  // seconds since 1970, 0 when not known
};

struct Message {
  Head head;
  // As the articles of a wiki are kept: the tokens of wiki::RenderDecoder.
  std::string body;
  std::vector<std::string> attachments;  // their names
};

// A whole mail as a server hands it out. The end of it may be missing.
Message parse(std::string_view raw);

struct Outgoing {
  std::string from;
  std::string to;
  std::string subject;
  std::string text;
  std::string answers;  // the message id of the mail this is an answer to
  int64_t date = 0;
  std::string id;  // before the @ of the new message id
};
std::string compose(const Outgoing& mail);

// "Re: " in front, once.
std::string answerSubject(const std::string& subject);
// Something before and after an @, and nothing that would end the line it is sent in.
bool isAddress(std::string_view text);
std::string toBase64(std::string_view bytes);

// Writes the tokens. Text with several blanks in a row gets one, and a paragraph without text is left out.
class Blocks {
 public:
  void paragraph() { open(PARAGRAPH); }
  void heading() { open(HEADING); }
  void item() { open(ITEM); }
  void rule();
  void style(bool bold, bool italic) { style_ = static_cast<uint8_t>((bold ? 1 : 0) | (italic ? 2 : 0)); }
  void text(std::string_view utf8);
  std::string take();

 private:
  enum Kind : uint8_t { NONE, PARAGRAPH, HEADING, ITEM };
  void open(const Kind kind) {
    flush();
    next_ = kind;
    space_ = false;
  }
  void flush();
  std::string out_;
  std::string run_;      // text of one style that is not written yet
  uint8_t runStyle_ = 0;
  uint8_t style_ = 0;
  Kind next_ = PARAGRAPH;  // begins with the next letter
  bool space_ = false;     // a blank is due before the next letter
  bool begun_ = false;     // the block has text
};

}  // namespace mail
