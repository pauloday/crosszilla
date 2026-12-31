#include "TextFinder.h"

#include <Epub/VisibleTextUtils.h>
#include <Epub/htmlEntities.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unordered_map>

#include "WikiFold.h"

namespace {
constexpr size_t TAG_MAX = 32;  // only the name is needed
constexpr size_t ENTITY_MAX = 12;
constexpr size_t BEFORE = 14;   // bytes of the text before a match
constexpr size_t SHOWN = 110;   // and in all
constexpr size_t TEXT_MAX = 1024;
constexpr size_t TEXT_KEPT = 256;  // more than a match is long
constexpr size_t WANTED_MAX = 100;
constexpr uint32_t IDEOGRAPHS = 0x2E80;  // from here on, words have no spaces between them

// Elements that a word can go on through.
bool isInline(const std::string_view name) {
  static constexpr std::string_view NAMES[] = {"a", "abbr", "b", "bdi", "bdo", "big", "cite", "code", "em", "font", "i",
                                               "ins", "kbd", "mark", "q", "rb", "ruby", "s", "samp", "small", "span",
                                               "strong", "sub", "sup", "tt", "u", "var", "wbr"};
  return std::any_of(std::begin(NAMES), std::end(NAMES),
                     [name](const std::string_view one) { return VisibleTextUtils::equalsTag(name, one); });
}

std::string_view localName(const std::string_view name) {
  const size_t colon = name.rfind(':');
  return colon == std::string_view::npos ? name : name.substr(colon + 1);
}

// The value of an attribute in "<item id="a" href="b"".
std::string attribute(const std::string_view tag, const std::string_view name) {
  for (size_t at = tag.find(name); at != std::string_view::npos; at = tag.find(name, at + 1)) {
    const char before = at == 0 ? ' ' : tag[at - 1];
    if (before != ' ' && before != '\t' && before != '\n' && before != '\r') continue;
    size_t i = tag.find_first_not_of(" \t\r\n", at + name.size());
    if (i == std::string_view::npos || tag[i] != '=') continue;
    i = tag.find_first_not_of(" \t\r\n", i + 1);
    if (i == std::string_view::npos || (tag[i] != '"' && tag[i] != '\'')) continue;
    const size_t end = tag.find(tag[i], i + 1);
    if (end == std::string_view::npos) return {};
    std::string value(tag.substr(i + 1, end - i - 1));
    for (size_t amp = value.find("&amp;"); amp != std::string::npos; amp = value.find("&amp;", amp + 1)) {
      value.erase(amp + 1, 4);
    }
    return value;
  }
  return {};
}

// Calls `use` with the name and the inside of each opening tag.
template <typename F>
void eachTag(const std::string& xml, F&& use) {
  const std::string_view all(xml);
  for (size_t at = all.find('<'); at != std::string_view::npos; at = all.find('<', at)) {
    if (all.compare(at, 4, "<!--") == 0) {
      at = all.find("-->", at);
      if (at == std::string_view::npos) return;
      continue;
    }
    const size_t end = all.find('>', at);
    if (end == std::string_view::npos) return;
    const std::string_view tag = all.substr(at + 1, end - at - 1);
    use(localName(tag.substr(0, tag.find_first_of(" \t\r\n/"))), tag);
    at = end;
  }
}
}  // namespace

void TextFinder::fold(uint32_t cp, std::string& out, bool& letter) {
  out.clear();
  letter = false;
  switch (cp) {
    case 0x00AD:  // where a word may be broken
    case 0x200B:
    case 0x200C:
    case 0x200D:
    case 0x2060:
    case 0xFEFF:
      return;
    case 0x2018:
    case 0x2019:
    case 0x02BC:
      cp = '\'';
      break;
    case 0x201C:
    case 0x201D:
    case 0x201E:
      cp = '"';
      break;
    case 0x2010:
    case 0x2011:
    case 0x2012:
    case 0x2013:
    case 0x2014:
      cp = '-';
      break;
    default:
      break;
  }
  if (wiki::isSpace(cp) || cp == 0x00A0 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F || cp == 0x3000) {
    out = " ";
    return;
  }
  // What joins an accent to the letter before it: "e" and the accent are "é".
  if (cp >= 0x0300 && cp <= 0x036F) return;
  if (cp >= 'A' && cp <= 'Z') {
    cp += 'a' - 'A';
  } else if (const char base = wiki::foldAccent(cp)) {
    cp = static_cast<uint8_t>(base);
  } else if ((cp >= 0x0391 && cp <= 0x03A9) || (cp >= 0x0410 && cp <= 0x042F)) {
    cp += 0x20;  // Greek and Cyrillic
  } else if (cp >= 0x0400 && cp <= 0x040F) {
    cp += 0x50;
  }
  letter = cp < 0x80 ? (cp >= 'a' && cp <= 'z') || (cp >= '0' && cp <= '9')
                     : cp >= 0x00C0 && !(cp >= 0x2000 && cp <= 0x206F) && !(cp >= 0x3000 && cp <= 0x303F);
  if (cp < 0x80) {
    out = static_cast<char>(cp);
  } else {
    wiki::utf8Append(out, cp);
  }
}

TextFinder::TextFinder(const std::string& wanted, const size_t limit) : limit_(limit) {
  bool letter = false;
  for (size_t i = 0; i < wanted.size() && wanted_.size() < WANTED_MAX;) {
    fold(wiki::utf8Decode(wanted, i), folded_, letter);
    if (folded_ == " " && (wanted_.empty() || wanted_.back() == ' ')) continue;
    wanted_ += folded_;
  }
  while (!wanted_.empty() && wanted_.back() == ' ') wanted_.pop_back();
}

void TextFinder::restart() {
  finish();
  in_ = In::Text;
  held_.clear();
  hidden_.clear();
  body_ = false;
  more_ = 0;
  offset_ = 0;
  space_ = true;
  wordBefore_ = false;
  candidates_.clear();
  text_.clear();
  textAt_ = 0;
}

bool TextFinder::write(const uint8_t* bytes, const size_t length) {
  if (wanted_.size() < SHORTEST) return false;
  for (size_t i = 0; i < length; ++i) {
    byte(static_cast<char>(bytes[i]));
    if (hits.size() >= limit_ && !open_) return false;
  }
  return true;
}

void TextFinder::end() { finish(); }

void TextFinder::byte(const char c) {
  switch (in_) {
    case In::Comment:
      held_ += c;
      if (held_.size() > 3) held_.erase(0, held_.size() - 3);
      if (held_ == "-->") {
        held_.clear();
        in_ = In::Text;
      }
      return;
    case In::Quoted:
      if (c == quote_) in_ = In::Tag;
      return;
    case In::Tag:
      if (c == '>') {
        tagEnds();
        in_ = In::Text;
        return;
      }
      // An apostrophe in a <!DOCTYPE> or a tag's name starts nothing.
      if ((c == '"' || c == '\'') && held_.find(' ') != std::string::npos) {
        quote_ = c;
        in_ = In::Quoted;
        return;
      }
      if (held_.size() < TAG_MAX) held_ += static_cast<unsigned char>(c) <= ' ' ? ' ' : c;
      // For an element without an end: "/" is the last one before ">".
      if (held_.size() == TAG_MAX) held_.back() = c;
      if (held_ == "!--") {
        held_.clear();
        in_ = In::Comment;
      }
      return;
    case In::Entity: {
      if (c != ';' && c != '<' && c != '&' && static_cast<unsigned char>(c) > ' ' && held_.size() < ENTITY_MAX) {
        held_ += c;
        return;
      }
      in_ = In::Text;
      std::string entity;
      entity.swap(held_);
      if (c == ';') {
        entity += c;
        if (entity.size() > 3 && entity[1] == '#') {
          const bool hex = entity[2] == 'x' || entity[2] == 'X';
          letter(static_cast<uint32_t>(strtoul(entity.c_str() + (hex ? 3 : 2), nullptr, hex ? 16 : 10)));
          return;
        }
        if (const char* value = lookupHtmlEntity(entity.c_str(), entity.size())) entity = value;
      }
      for (size_t i = 0; i < entity.size();) letter(wiki::utf8Decode(entity, i));
      if (c != ';') byte(c);
      return;
    }
    case In::Text:
      break;
  }
  if (more_ > 0 && (static_cast<uint8_t>(c) & 0xC0) == 0x80) {
    cp_ = cp_ << 6 | (static_cast<uint8_t>(c) & 0x3F);
    if (--more_ == 0) letter(cp_);
    return;
  }
  more_ = 0;
  if (c == '<') {
    held_.clear();
    in_ = In::Tag;
  } else if (!body_ || !hidden_.empty()) {
    return;
  } else if (c == '&') {
    held_ = c;
    in_ = In::Entity;
  } else if (c != '\r') {  // the reader sees the end of a line as one character
    const auto first = static_cast<uint8_t>(c);
    if (first < 0xC0) {
      letter(first);
    } else {
      more_ = first >= 0xF0 ? 3 : first >= 0xE0 ? 2 : 1;
      cp_ = first & (0x3F >> more_);
    }
  }
}

void TextFinder::tagEnds() {
  const bool closes = !held_.empty() && held_[0] == '/';
  const bool empty = !held_.empty() && held_.back() == '/';
  std::string_view name(held_);
  if (closes) name.remove_prefix(1);
  name = localName(name.substr(0, name.find_first_of(" /")));
  if (!hidden_.empty()) {
    if (closes && name == hidden_) hidden_.clear();
    return;
  }
  if (VisibleTextUtils::isNonVisibleElement(name)) {
    if (!closes && !empty) hidden_ = name;
    return;
  }
  if (VisibleTextUtils::equalsTag(name, "body")) body_ = !closes;
  // Two paragraphs are two words, though nothing is between them in the file.
  if (!name.empty() && !isInline(name)) show(' ');
}

void TextFinder::letter(const uint32_t cp) {
  if (!body_ || !hidden_.empty()) return;
  show(cp);
  ++offset_;
}

void TextFinder::show(const uint32_t cp) {
  bool isLetter = false;
  fold(cp, folded_, isLetter);
  if (folded_.empty()) return;
  const bool space = folded_ == " ";
  if (space && space_) return;

  if (text_.size() > TEXT_MAX && !open_) {
    textAt_ += text_.size() - TEXT_KEPT;
    text_.erase(0, text_.size() - TEXT_KEPT);
  }
  if (!open_) {
    if ((!wordBefore_ || cp >= IDEOGRAPHS) && !space && folded_[0] == wanted_[0]) {
      candidates_.push_back({0, offset_, textAt_ + text_.size()});
    }
    for (size_t i = 0; i < candidates_.size();) {
      Candidate& one = candidates_[i];
      if (wanted_.compare(one.matched, folded_.size(), folded_) != 0) {
        candidates_.erase(candidates_.begin() + static_cast<long>(i));
        continue;
      }
      one.matched += folded_.size();
      if (one.matched < wanted_.size()) {
        ++i;
        continue;
      }
      // The words before it, from the start of one.
      const size_t at = one.at > textAt_ ? static_cast<size_t>(one.at - textAt_) : 0;
      size_t from = at > BEFORE ? at - BEFORE : 0;
      const bool cut = from > 0 || textAt_ > 0;
      if (from > 0) {
        from = text_.find(' ', from);
        from = from == std::string::npos || from >= at ? at : from + 1;
      }
      text_.erase(0, from);
      textAt_ += from;
      if (cut) {
        text_.insert(0, "\u2026");
        textAt_ -= std::min<uint64_t>(textAt_, 3);
      }
      hits.push_back({one.offset, {}});
      open_ = true;
      candidates_.clear();
      break;
    }
  }
  if (space) {
    text_ += ' ';
  } else {
    wiki::utf8Append(text_, cp);
  }
  space_ = space;
  wordBefore_ = isLetter;
  if (open_ && text_.size() >= SHOWN) finish();
}

void TextFinder::finish() {
  if (!open_) return;
  open_ = false;
  while (!text_.empty() && text_.back() == ' ') text_.pop_back();
  hits.back().text = text_;
}

std::string packageOf(const std::string& container) {
  std::string path;
  eachTag(container, [&path](const std::string_view name, const std::string_view tag) {
    if (path.empty() && name == "rootfile") path = attribute(tag, "full-path");
  });
  return path;
}

std::vector<std::string> chaptersOf(const std::string& package, const std::string& folder) {
  std::unordered_map<std::string, std::string> files;
  std::vector<std::string> chapters;
  eachTag(package, [&](const std::string_view name, const std::string_view tag) {
    if (name == "item") {
      if (attribute(tag, "media-type").find("html") == std::string::npos) return;
      const std::string properties = " " + attribute(tag, "properties") + " ";
      if (properties.find(" nav ") != std::string::npos) return;
      files[attribute(tag, "id")] = folder + attribute(tag, "href");
    } else if (name == "itemref") {
      const auto file = files.find(attribute(tag, "idref"));
      if (file != files.end()) chapters.push_back(file->second);
    }
  });
  return chapters;
}
