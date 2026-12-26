#include "NoteText.h"

#include <algorithm>
#include <cctype>

namespace {
constexpr uint32_t LABEL_CHARS = 5;     // of "12." or "[iv]" before the text of a note
constexpr size_t NOTE_MAX_BYTES = 12 * 1024;
constexpr size_t TAG_MAX_BYTES = 1024;  // of a tag, only the start is kept
constexpr size_t OPEN_MAX = 256;

bool isSpace(const char c) { return c == ' ' || c == '\n' || c == '\r' || c == '\t'; }
bool isContinuation(const char c) { return (static_cast<uint8_t>(c) & 0xC0) == 0x80; }

template <typename... Names>
bool isOneOf(const std::string_view name, const Names... names) {
  return ((name == names) || ...);
}

// The arrow back to the number, which the reader does not need.
bool isReturnLink(std::string_view text) {
  while (!text.empty() && (isSpace(text.front()) || text.front() == '<')) {
    const size_t tagEnd = text.front() == '<' ? text.find('>') : 0;
    text.remove_prefix(tagEnd == std::string_view::npos ? text.size() : tagEnd + 1);
  }
  if (text.empty() || text.front() == '^') return true;
  for (const char* arrow : {"\xE2\x86", "\xE2\x87", "\xE2\xA4", "\xE2\xAC", "&#86", "&#x21", "&#X21"}) {
    if (text.substr(0, std::string_view(arrow).size()) == arrow) return true;
  }
  return false;
}
}  // namespace

bool NoteText::isNumber(const std::string_view text) {
  size_t chars = 0, letters = 0, digits = 0;
  bool roman = true;
  for (const char c : text) {
    if (!isContinuation(c)) ++chars;
    if (c >= '0' && c <= '9') ++digits;
    if (!std::isalpha(static_cast<unsigned char>(c)) || static_cast<uint8_t>(c) >= 0x80) continue;
    ++letters;
    roman = roman && std::string_view("ivxlcIVXLC").find(c) != std::string_view::npos;
  }
  if (chars == 0 || chars > LABEL_CHARS || isReturnLink(text)) return false;
  return letters <= 1 || (digits > 0 && letters <= 2) || (digits == 0 && roman);
}

NoteText::Kind NoteText::kindOf(const std::string_view name) {
  if (name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6') return Kind::Heading;
  if (isOneOf(name, "p", "li", "dt", "dd", "tr", "aside", "blockquote", "pre")) return Kind::Block;
  if (isOneOf(name, "div", "section", "article", "body", "html", "ol", "ul", "dl", "table", "tbody", "footer")) {
    return Kind::Container;
  }
  if (isOneOf(name, "head", "style", "script", "svg", "math", "rt", "rp")) return Kind::Skipped;
  return Kind::Inline;
}

size_t NoteText::write(const uint8_t* data, const size_t length) {
  for (size_t i = 0; i < length && !done(); ++i) {
    const char c = static_cast<char>(data[i]);
    switch (token_) {
      case Token::Text:
        if (c == '<') {
          token_ = Token::Tag;
          tag_.clear();
          quote_ = 0;
        } else {
          text(c);
        }
        break;
      case Token::Tag:
        if (c == '>' && quote_ == 0) {
          token_ = Token::Text;
          tag();
          break;
        }
        if (quote_ != 0) {
          if (c == quote_) quote_ = 0;
        } else if (c == '"' || c == '\'') {
          quote_ = c;
        }
        if (tag_.size() < TAG_MAX_BYTES) tag_ += c;
        if (tag_ == "!--") token_ = Token::Comment;
        break;
      case Token::Comment:
        tag_.erase(0, tag_.size() - 2);
        tag_ += c;
        if (tag_ == "-->") token_ = Token::Text;
        break;
    }
  }
  return length;
}

void NoteText::text(const char c) {
  if (skippedAt_ != 0) return;
  if (isSpace(c)) {
    space_ = true;
    return;
  }
  // An entity counts as one character.
  const bool counts = !inEntity_ && !isContinuation(c);
  if (c == '&') inEntity_ = true;
  if (c == ';') inEntity_ = false;
  if (counts) ++text_;
  if (state_ == State::Inside) {
    putSpace();
    out_ += c;
    if (out_.size() > NOTE_MAX_BYTES) state_ = State::None;
  } else {
    if (counts && text_ - blockText_ == 1) lead_.clear();
    if (space_ && !lead_.empty()) lead_ += ' ';
    if (lead_.size() < 32) lead_ += c;
  }
  space_ = false;
}

bool NoteText::hasAnchor() const {
  for (size_t at = 0; (at = tag_.find(anchor_, at)) != std::string::npos; ++at) {
    const size_t end = at + anchor_.size();
    if (at < 4 || end >= tag_.size()) continue;
    const char quote = tag_[at - 1];
    if ((quote != '"' && quote != '\'') || tag_[end] != quote) continue;
    size_t name = at - 1;
    while (name > 0 && isSpace(tag_[name - 1])) --name;
    if (name == 0 || tag_[--name] != '=') continue;
    while (name > 0 && isSpace(tag_[name - 1])) --name;
    const std::string_view before(tag_.data(), name);
    const auto isAttribute = [before](const std::string_view attribute) {
      return before.size() > attribute.size() && before.substr(before.size() - attribute.size()) == attribute &&
             (isSpace(before[before.size() - attribute.size() - 1]) ||
              before[before.size() - attribute.size() - 1] == ':');
    };
    if (isAttribute("id") || isAttribute("name")) return true;
  }
  return false;
}

void NoteText::tag() {
  inEntity_ = false;
  if (tag_.empty() || tag_[0] == '!' || tag_[0] == '?') return;
  const bool closing = tag_[0] == '/';
  const bool selfClosing = !closing && tag_.back() == '/';
  const size_t from = closing ? 1 : 0;
  size_t to = from;
  while (to < tag_.size() && !isSpace(tag_[to]) && tag_[to] != '/') ++to;
  const std::string_view name(tag_.data() + from, to - from);
  if (closing) {
    close(name);
  } else {
    open(name, selfClosing);
  }
}

void NoteText::boundary() {
  blockText_ = text_;
  if (state_ == State::Inside) breakParagraph();
}

bool NoteText::atParagraphStart() const { return out_.compare(out_.size() - 3, 3, "<p>") == 0; }

void NoteText::putSpace() {
  if (space_ && !atParagraphStart()) out_ += ' ';
  space_ = false;
}

void NoteText::breakParagraph() {
  // The number on a line of its own goes before the text.
  space_ = text_ - startText_ <= LABEL_CHARS;
  if (space_ || atParagraphStart()) return;
  for (auto tag = style_.rbegin(); tag != style_.rend(); ++tag) put("</" + *tag + ">");
  put("</p><p>");
  for (const auto& tag : style_) put("<" + tag + ">");
}

void NoteText::start(const std::string_view name, const bool selfClosing) {
  const Kind kind = kindOf(name);
  const uint32_t before = text_ - blockText_;
  if (kind == Kind::Heading || kind == Kind::Skipped || isOneOf(name, "body", "html")) {
    state_ = State::None;
    return;
  }
  scope_ = open_.size();
  if (kind == Kind::Inline) {
    // The number of a note stands at the start of its block. Anywhere else, the anchor is what the note leads back to.
    if (before > LABEL_CHARS) {
      state_ = State::None;
      return;
    }
    while (scope_ > 0 && open_[scope_ - 1].kind == Kind::Inline) --scope_;
    if (scope_ > 0 && open_[scope_ - 1].kind == Kind::Heading) {
      state_ = State::None;
      return;
    }
    // Loose in a section: the note is what follows, up to the end of a block.
    scope_ = scope_ > 0 && open_[scope_ - 1].kind == Kind::Block ? scope_ - 1 : 0;
  }
  if (scope_ > 0 || kind != Kind::Inline) {
    for (size_t i = scope_; i-- > 0 && text_ - open_[i].textBefore <= LABEL_CHARS;) {
      if (open_[i].widens) scope_ = i;
    }
  }
  if (selfClosing && kind != Kind::Inline) scope_ = 0;
  state_ = State::Inside;
  out_ = "<p>";
  if (before > 0) out_ += lead_;
  startText_ = text_ - before;
}

void NoteText::finish() {
  // Only the number so far: its text is in the next block, as in <dt>1</dt><dd>...</dd>.
  if (text_ - startText_ <= LABEL_CHARS) {
    scope_ = 0;
    return;
  }
  for (auto tag = style_.rbegin(); tag != style_.rend(); ++tag) put("</" + *tag + ">");
  if (atParagraphStart()) {
    out_.resize(out_.size() - 3);
  } else {
    put("</p>");
  }
  state_ = State::Found;
}

void NoteText::open(const std::string_view name, const bool selfClosing) {
  const Kind kind = kindOf(name);
  if (skippedAt_ == 0) {
    if (kind != Kind::Inline && kind != Kind::Skipped) {
      if (state_ == State::Inside && scope_ == 0 && text_ - startText_ > LABEL_CHARS) {
        finish();
        return;
      }
      boundary();
    }
    if (state_ == State::Seeking) {
      if (hasAnchor()) start(name, selfClosing);
      if (done()) return;
    }
    if (state_ == State::Inside) {
      if (kind == Kind::Heading) {
        state_ = State::None;
        return;
      }
      if (name == "br") {
        put("<br/>");
        space_ = false;
      } else if (isOneOf(name, "td", "th")) {
        space_ = true;
      } else if (name == "a") {
        if (!selfClosing) linkAt_ = out_.size();
      } else if (!selfClosing && isOneOf(name, "i", "em", "cite", "b", "strong", "sup", "sub") &&
                 // The number at the start of the note is as large as its text.
                 !(name == "sup" && text_ == startText_)) {
        putSpace();
        style_.emplace_back(isOneOf(name, "em", "cite") ? "i" : name == "strong" ? "b" : name);
        put("<" + style_.back() + ">");
      }
    }
  }
  if (selfClosing || isOneOf(name, "br", "img", "hr", "meta", "link")) return;
  if (open_.size() >= OPEN_MAX) {
    state_ = State::None;
    return;
  }
  open_.push_back({kind, isOneOf(name, "li", "dd", "tr"), text_});
  if (kind == Kind::Skipped && skippedAt_ == 0) skippedAt_ = open_.size();
}

void NoteText::close(const std::string_view name) {
  if (open_.empty()) return;
  const Kind kind = open_.back().kind;
  if (skippedAt_ == open_.size()) skippedAt_ = 0;
  open_.pop_back();
  if (skippedAt_ != 0 || kind == Kind::Skipped) return;
  if (state_ == State::Inside) {
    if (name == "a" && linkAt_ != std::string::npos) {
      if (linkAt_ <= out_.size() && isReturnLink(std::string_view(out_).substr(linkAt_))) out_.resize(linkAt_);
      linkAt_ = std::string::npos;
    }
    const std::string_view style = isOneOf(name, "em", "cite") ? "i" : name == "strong" ? "b" : name;
    // Not one that was open before the note began.
    if (!style_.empty() && style_.back() == style) {
      put("</" + style_.back() + ">");
      style_.pop_back();
    }
    const bool ends = scope_ == 0 ? kind != Kind::Inline : open_.size() <= scope_;
    if (ends) finish();
    if (done()) return;
    if (open_.empty() || name == "body") {
      state_ = State::None;
      return;
    }
  }
  if (kind != Kind::Inline) boundary();
}

std::string NoteText::take() {
  return "<?xml version=\"1.0\" encoding=\"utf-8\"?><html xmlns=\"http://www.w3.org/1999/xhtml\"><body>" + out_ +
         "</body></html>";
}
