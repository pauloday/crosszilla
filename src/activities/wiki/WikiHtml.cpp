#include "WikiHtml.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace wiki {

namespace {
constexpr size_t BUFFER = 1024;
constexpr char HREF[] = "wiki:";

// Length of the valid UTF-8 character at `p`, or 0. The XML parser gives up on anything else.
size_t validCharacter(const unsigned char* p, const size_t left) {
  const unsigned char c = p[0];
  if (c < 0x80) return c >= 0x20 || c == '\t' || c == '\n' ? 1 : 0;
  const size_t n = c >= 0xC2 && c <= 0xDF ? 2 : (c & 0xF0) == 0xE0 ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
  if (n == 0 || n > left) return 0;
  for (size_t i = 1; i < n; ++i) {
    if ((p[i] & 0xC0) != 0x80) return 0;
  }
  if (c == 0xE0 && p[1] < 0xA0) return 0;                     // overlong
  if (c == 0xED && p[1] > 0x9F) return 0;                     // surrogates
  if (c == 0xEF && p[1] == 0xBF && p[2] >= 0xBE) return 0;    // U+FFFE, U+FFFF
  if (c == 0xF0 && p[1] < 0x90) return 0;                     // overlong
  if (c == 0xF4 && p[1] > 0x8F) return 0;                     // past U+10FFFF
  return n;
}
}  // namespace

void HtmlWriter::flush() {
  if (ok_ && !buffer_.empty()) ok_ = out_(buffer_.data(), buffer_.size());
  buffer_.clear();
}

void HtmlWriter::put(const char* text) {
  buffer_ += text;
  if (buffer_.size() >= BUFFER) flush();
}

void HtmlWriter::putEscaped(const char* utf8, const size_t length) {
  const auto* p = reinterpret_cast<const unsigned char*>(utf8);
  for (size_t i = 0; i < length;) {
    const size_t n = validCharacter(p + i, length - i);
    if (n == 0) {
      ++i;
      continue;
    }
    if (utf8[i] == '&') {
      buffer_ += "&amp;";
    } else if (utf8[i] == '<') {
      buffer_ += "&lt;";
    } else if (utf8[i] == '>') {
      buffer_ += "&gt;";
    } else {
      buffer_.append(utf8 + i, n);
    }
    if (inHeading_) {
      Heading& heading = headings_.back();
      const bool space = utf8[i] == ' ' || utf8[i] == '\t' || utf8[i] == '\n';
      if (heading.title.empty()) heading.position = position_;
      if (!space) {
        heading.title.append(utf8 + i, n);
      } else if (!heading.title.empty()) {
        heading.title += ' ';
      }
    }
    ++position_;
    i += n;
    if (buffer_.size() >= BUFFER) flush();
  }
}

void HtmlWriter::begin() { put("<html><body>"); }

bool HtmlWriter::finish() {
  closeBlock();
  closeLists(0);
  put("</body></html>");
  flush();
  return ok_;
}

void HtmlWriter::closeBlock() {
  if (!closeTag_.empty()) put(closeTag_.c_str());
  closeTag_.clear();
  if (inHeading_ && headings_.back().title.empty()) headings_.pop_back();
  inHeading_ = false;
}

void HtmlWriter::closeLists(const int keep) {
  for (; lists_ > keep; --lists_) put(ordered_[lists_ - 1] ? "</ol>" : "</ul>");
}

void HtmlWriter::onBlockStart(const BlockInfo& block) {
  closeBlock();
  any_ = true;
  if (block.kind == BlockKind::ListItem) {
    const int level = std::min<int>(block.depth, LIST_LEVELS - 1) + 1;
    closeLists(level);
    if (lists_ == level && ordered_[level - 1] != block.ordered) closeLists(level - 1);
    while (lists_ < level) {
      ordered_[lists_++] = block.ordered;
      put(block.ordered ? "<ol>" : "<ul>");
    }
    put("<li>");
    closeTag_ = "</li>";
    return;
  }
  closeLists(0);
  if (block.kind == BlockKind::Rule) {
    put("<hr/>");
  } else if (block.kind == BlockKind::Heading) {
    // The article's title is in the header, so its headings start at the second size.
    const char level = static_cast<char>('1' + std::clamp<int>(block.level, 1, 3));
    put((std::string("<h") + level + ">").c_str());
    closeTag_ = std::string("</h") + level + ">";
    if (headings_.size() < HEADINGS_MAX) {
      headings_.push_back(Heading{{}, block.level, position_});
      inHeading_ = true;
    }
  } else {
    put("<p>");
    closeTag_ = "</p>";
  }
}

void HtmlWriter::onText(const char* utf8, const size_t length, const uint8_t style) {
  if (closeTag_.empty()) onBlockStart(BlockInfo{});
  const bool bold = (style & kStyleBold) != 0;
  const bool italic = (style & kStyleItalic) != 0;
  if (bold) put("<b>");
  if (italic) put("<i>");
  putEscaped(utf8, length);
  if (italic) put("</i>");
  if (bold) put("</b>");
}

void HtmlWriter::onLink(const uint32_t target, const char* label, const size_t length) {
  if (closeTag_.empty()) onBlockStart(BlockInfo{});
  char open[40];
  snprintf(open, sizeof(open), "<a href=\"%s%lu\">", HREF, static_cast<unsigned long>(target));
  put(open);
  putEscaped(label, length);
  put("</a>");
}

bool HtmlWriter::parseHref(const char* href, uint32_t& articleId) {
  constexpr size_t PREFIX = sizeof(HREF) - 1;
  if (!href || strncmp(href, HREF, PREFIX) != 0) return false;
  const char* digits = href + PREFIX;
  if (*digits < '0' || *digits > '9') return false;
  char* end = nullptr;
  articleId = static_cast<uint32_t>(strtoul(digits, &end, 10));
  return *end == '\0';
}

}  // namespace wiki
