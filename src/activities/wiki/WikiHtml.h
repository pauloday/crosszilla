#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "WikiRenderStream.h"

namespace wiki {

// Turns a decoded article into the XHTML the book layout engine reads, so that articles get the reader's font, spacing
// and page layout. Links become href="wiki:<article id>".
class HtmlWriter final : public RenderSink {
 public:
  struct Heading {
    std::string title;
    uint8_t level = 1;
    uint32_t position = 0;  // characters of text before it, as the layout engine counts them
  };
  // Receives the text in order; false stops the writing.
  using Out = std::function<bool(const char* data, size_t length)>;
  explicit HtmlWriter(Out out) : out_(std::move(out)) {}

  void begin();
  // Closes what is open. False when a write failed.
  bool finish();
  bool empty() const { return !any_; }
  std::vector<Heading> takeHeadings() { return std::move(headings_); }

  void onBlockStart(const BlockInfo& block) override;
  void onText(const char* utf8, size_t length, uint8_t style) override;
  void onLink(uint32_t target, const char* label, size_t length) override;

  // The article id behind a link's href.
  static bool parseHref(const char* href, uint32_t& articleId);

 private:
  static constexpr int LIST_LEVELS = 4;
  static constexpr size_t HEADINGS_MAX = 500;
  void put(const char* text);
  void putEscaped(const char* utf8, size_t length);
  void flush();
  void closeBlock();
  void closeLists(int keep);

  Out out_;
  std::string buffer_;
  std::string closeTag_;             // ends the open block; empty when none is open
  bool ordered_[LIST_LEVELS] = {};   // the kind of each open list
  int lists_ = 0;                    // open lists
  std::vector<Heading> headings_;
  bool inHeading_ = false;
  uint32_t position_ = 0;            // characters of text written
  bool any_ = false;
  bool ok_ = true;
};

}  // namespace wiki
