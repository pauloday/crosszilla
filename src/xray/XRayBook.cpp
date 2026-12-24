#include "XRayBook.h"

#include <Utf8.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace xray {

namespace {

constexpr int MAX_DEPTH = 32;
constexpr size_t MAX_ENTRIES = 8000;

bool isSpace(const char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }
bool isDigit(const char c) { return c >= '0' && c <= '9'; }
bool isIdent(const char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || isDigit(c); }

// Words of a name in lower case, one space around each, so that whole words compare as substrings.
std::string folded(const std::string_view text) {
  const std::string copy(text);
  std::string out = " ";
  const auto* p = reinterpret_cast<const unsigned char*>(copy.c_str());
  while (*p) {
    uint32_t cp = utf8NextCodepoint(&p);
    if (cp == 0x2019) cp = '\'';
    const bool letter = cp >= 0x80 ? !(cp == 0xA0 || cp == 0xAB || cp == 0xBB || (cp >= 0x2000 && cp <= 0x206F) ||
                                       (cp >= 0x3000 && cp <= 0x3003))
                                   : isIdent(static_cast<char>(cp)) || cp == '\'';
    if (!letter) {
      if (out.back() != ' ') out += ' ';
      continue;
    }
    // Scripts without spaces: every character is a word.
    const bool alone = utf8IsCjkBreakable(cp);
    if (alone && out.back() != ' ') out += ' ';
    utf8AppendCodepoint(utf8ToLower(cp), out);
    if (alone) out += ' ';
  }
  if (out.back() != ' ') out += ' ';
  // Quotation marks around a word, and the possessive.
  for (size_t at; (at = out.find(" '")) != std::string::npos;) out.erase(at + 1, 1);
  for (size_t at; (at = out.find("'s ")) != std::string::npos;) out.erase(at, 2);
  for (size_t at; (at = out.find("' ")) != std::string::npos;) out.erase(at, 1);
  return out;
}

bool startsWithCapital(const std::string_view text) {
  const std::string copy(text);
  const auto* p = reinterpret_cast<const unsigned char*>(copy.c_str());
  while (*p) {
    const uint32_t cp = utf8NextCodepoint(&p);
    if (cp < 0x80 && !isIdent(static_cast<char>(cp))) continue;
    if (cp >= 0x2010 && cp <= 0x2027) continue;
    return utf8ToLower(cp) != cp || utf8IsCjkBreakable(cp);
  }
  return false;
}

// Words that are part of many names and say nothing alone.
bool isCommonWord(const std::string_view word) {
  static constexpr std::string_view WORDS[] = {
      " a ",    " an ",   " and ",  " captain ", " count ", " doctor ",  " dr ",     " duke ",      " father ",
      " in ",   " king ", " lady ", " lord ",    " madam ", " master ",  " miss ",   " mother ",    " mr ",
      " mrs ",  " ms ",   " new ",  " of ",      " old ",   " prince ",  " queen ",  " princess ",  " professor ",
      " saint ", " sir ", " st ",   " the ",     " uncle ", " aunt ",    " young ",  " great "};
  return std::find(std::begin(WORDS), std::end(WORDS), word) != std::end(WORDS);
}

}  // namespace

// Reads JSON and the Lua tables the plugin writes: `{ key = value, ["key"] = value, [1] = value }`. Strings are
// unescaped in place.
class XRayBook::Parser {
 public:
  Parser(XRayBook& book, char* data, const size_t size, const ChapterByTitle& chapterByTitle)
      : book_(book), p_(data), end_(data + size), chapterByTitle_(chapterByTitle) {}

  bool run() {
    if (end_ - p_ >= 3 && memcmp(p_, "\xEF\xBB\xBF", 3) == 0) p_ += 3;
    space();
    if (end_ - p_ > 6 && memcmp(p_, "return", 6) == 0) p_ += 6;
    space();
    if (p_ >= end_ || *p_ != '{') return false;
    bool known = false;
    table([&](const std::string_view key) {
      if (key == "schema_version") {
        known |= scalar().starts_with("1");
      } else if (key == "cache_version") {
        known |= scalar().starts_with("6");
      } else if (key == "characters") {
        entries(Kind::Person);
      } else if (key == "locations") {
        entries(Kind::Place);
      } else if (key == "terms") {
        entries(Kind::Term);
      } else if (key == "historical_figures") {
        entries(Kind::Figure);
      } else if (key == "timeline") {
        entries(Kind::Chapter);
      } else {
        skip();
      }
    });
    return ok_ && known;
  }

 private:
  // A place in the book as the file has it.
  struct Place {
    bool set = false;
    int chapter = 0;
    std::string_view title;
    double share = -1, page = -1, firstPage = -1, lastPage = -1;
  };

  void fail() {
    ok_ = false;
    p_ = end_;
  }

  void space() {
    while (p_ < end_) {
      if (isSpace(*p_)) {
        ++p_;
      } else if (end_ - p_ >= 2 && p_[0] == '-' && p_[1] == '-') {  // a Lua comment
        const bool block = end_ - p_ >= 4 && p_[2] == '[' && p_[3] == '[';
        const std::string_view rest(p_, end_ - p_);
        const size_t stop = rest.find(block ? "]]" : "\n");
        p_ = stop == std::string_view::npos ? end_ : p_ + stop + (block ? 2 : 1);
      } else {
        return;
      }
    }
  }

  bool take(const char c) {
    space();
    if (p_ >= end_ || *p_ != c) return false;
    ++p_;
    return true;
  }

  // Calls item(key) at each value of the table or array here; it must read or skip the value. Anything else is
  // skipped. Keys of array items are empty.
  template <class F>
  void table(const F& item) {
    space();
    if (p_ >= end_ || (*p_ != '{' && *p_ != '[')) {
      skip();
      return;
    }
    if (++depth_ > MAX_DEPTH) {
      fail();
      return;
    }
    const bool array = *p_++ == '[';
    while (ok_) {
      while (take(',') || take(';')) {
      }
      if (take(array ? ']' : '}')) break;
      if (p_ >= end_) {
        fail();
        break;
      }
      std::string_view key;
      if (!array && !readKey(key)) {
        fail();
        break;
      }
      item(key);
    }
    --depth_;
  }

  bool readKey(std::string_view& key) {
    if (*p_ == '{') return true;  // a Lua list without keys
    if (*p_ == '"') {
      key = string();
      return take(':');
    }
    if (*p_ == '[') {
      ++p_;
      space();
      if (p_ < end_ && *p_ == '"') {
        key = string();
      } else {
        scalar();
      }
      return take(']') && take('=');
    }
    key = word();
    return !key.empty() && take('=');
  }

  std::string_view word() {
    const char* start = p_;
    while (p_ < end_ && isIdent(*p_)) ++p_;
    return {start, static_cast<size_t>(p_ - start)};
  }

  int hex4() {
    if (end_ - p_ < 4) return -1;
    int value = 0;
    for (int i = 0; i < 4; ++i, ++p_) {
      const char c = *p_ | 0x20;
      if (!isDigit(*p_) && (c < 'a' || c > 'f')) return -1;
      value = value * 16 + (isDigit(*p_) ? *p_ - '0' : c - 'a' + 10);
    }
    return value;
  }

  // At the opening quote. The unescaped text is never longer than the escaped one.
  std::string_view string() {
    ++p_;
    char* const start = p_;
    char* out = p_;
    while (p_ < end_ && *p_ != '"') {
      if (*p_ != '\\') {
        *out++ = *p_++;
        continue;
      }
      if (++p_ >= end_) break;
      const char c = *p_++;
      if (c == 'u') {
        int cp = hex4();
        if (cp >= 0xD800 && cp < 0xDC00 && end_ - p_ >= 6 && p_[0] == '\\' && p_[1] == 'u') {
          p_ += 2;
          const int low = hex4();
          cp = low >= 0xDC00 && low < 0xE000 ? 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00) : -1;
        }
        if (cp <= 0 || (cp >= 0xD800 && cp < 0xE000)) continue;
        out = utf8AppendCodepoint(out, static_cast<uint32_t>(cp));
      } else if (isDigit(c)) {  // Lua: up to three decimal digits
        int value = c - '0';
        for (int i = 0; i < 2 && p_ < end_ && isDigit(*p_); ++i) value = value * 10 + (*p_++ - '0');
        if (value > 0 && value < 256) *out++ = static_cast<char>(value);
      } else if (c == 'n') {
        *out++ = '\n';
      } else if (c == 't') {
        *out++ = '\t';
      } else if (c != 'r' && c != 'b' && c != 'f') {
        *out++ = c;  // quotes, slashes, and Lua's escaped line break
      }
    }
    if (p_ >= end_) {
      fail();
      return {};
    }
    ++p_;
    return {start, static_cast<size_t>(out - start)};
  }

  // A string, or a number, true, false, null or nil as it is written. Tables are skipped.
  std::string_view scalar() {
    space();
    if (p_ >= end_) {
      fail();
      return {};
    }
    if (*p_ == '"') return string();
    if (*p_ == '{' || *p_ == '[') {
      table([this](std::string_view) { skip(); });
      return {};
    }
    const char* start = p_;
    while (p_ < end_ && (isIdent(*p_) || *p_ == '.' || *p_ == '-' || *p_ == '+')) ++p_;
    if (p_ == start) fail();
    return {start, static_cast<size_t>(p_ - start)};
  }

  void skip() { scalar(); }

  std::string_view text() {
    space();
    if (p_ < end_ && *p_ == '"') return string();
    skip();
    return {};
  }

  double number(const double otherwise) {
    const std::string value(scalar());
    char* stop = nullptr;
    const double n = strtod(value.c_str(), &stop);
    return stop == value.c_str() || !(n > -1e6 && n < 1e6) ? otherwise : n;
  }

  // One field of a place; false when `key` is not one (nothing read).
  bool placeField(const std::string_view key, Place& place) {
    if (key == "chapter_index") {
      place.chapter = static_cast<int>(number(0));
    } else if (key == "chapter_title") {
      place.title = text();
    } else if (key == "chapter_pct") {
      place.share = number(-1);
    } else if (key == "page_hint") {
      place.page = number(-1);
    } else if (key == "page") {
      const double page = number(-1);
      if (place.page < 0) place.page = page;
    } else if (key == "ch_start_page") {
      place.firstPage = number(-1);
    } else if (key == "ch_end_page") {
      place.lastPage = number(-1);
    } else {
      return false;
    }
    place.set = true;
    return true;
  }

  Place place() {
    Place result;
    table([&](const std::string_view key) {
      if (!placeField(key, result)) skip();
    });
    return result;
  }

  // `reveals`: opening it early would give away what happens in the chapter. Then a place that cannot be worked out
  // counts as the end of its chapter, or as never when even the chapter is unknown.
  Gate gate(const Place& from, const bool reveals) const {
    Gate result;
    int chapter = from.chapter;
    if (chapter <= 0 && !from.title.empty() && chapterByTitle_) chapter = chapterByTitle_(from.title);
    if (chapter <= 0) {
      if (reveals) result.chapter = Gate::NEVER;
      return result;
    }
    result.chapter = static_cast<int16_t>(std::min<int>(chapter, Gate::NEVER));
    double share = from.share;
    if (from.page >= 0 && from.firstPage >= 0 && from.lastPage > from.firstPage) {
      share = std::max(share, (from.page - from.firstPage) / (from.lastPage - from.firstPage));
    }
    if (share < 0) share = reveals ? 1 : 0;
    result.progress = static_cast<float>(std::clamp(share, 0.0, 1.0));
    return result;
  }

  void entries(const Kind kind) {
    table([&](std::string_view) {
      if (book_.entries_.size() >= MAX_ENTRIES) {
        skip();
      } else if (kind == Kind::Chapter) {
        chapter();
      } else {
        entry(kind);
      }
    });
  }

  void chapter() {
    Entry out;
    out.kind = Kind::Chapter;
    Place from;
    table([&](const std::string_view key) {
      if (key == "chapter") {
        out.name = text();
      } else if (key == "event") {
        out.description = text();
      } else if (key == "page" || key == "end_page") {
        skip();
      } else if (!placeField(key, from)) {
        skip();
      }
    });
    if (out.name.empty() || out.description.empty()) return;
    if (from.title.empty()) from.title = out.name;
    out.from = gate(from, true);
    book_.entries_.push_back(out);
  }

  void entry(const Kind kind) {
    Entry out;
    out.kind = kind;
    std::string_view category, occupation, biography, definition;
    std::vector<Name> gates;  // alias_visible_from; can come before the aliases
    out.names.first = book_.names_.size();
    out.aliases.first = book_.aliases_.size();
    out.states.first = book_.states_.size();
    table([&](const std::string_view key) {
      if (key == "name") {
        out.name = text();
      } else if (key == "role") {
        out.role = text();
      } else if (key == "status") {
        out.status = text();
      } else if (key == "category") {
        category = text();
      } else if (key == "occupation") {
        occupation = text();
      } else if (key == "description") {
        out.description = text();
      } else if (key == "biography") {
        biography = text();
      } else if (key == "definition") {
        definition = text();
      } else if (key == "visible_from") {
        const Place from = place();
        if (from.set) out.from = gate(from, false);
      } else if (key == "aliases") {
        table([&](std::string_view) {
          const auto alias = text();
          if (!alias.empty()) book_.aliases_.push_back({alias, {}});
        });
      } else if (key == "alias_visible_from") {
        table([&](const std::string_view alias) { gates.push_back({alias, gate(place(), true)}); });
      } else if (key == "name_history") {
        table([&](std::string_view) { earlierName(); });
      } else if (key == "states") {
        table([&](std::string_view) { state(book_.states_.size() > out.states.first); });
      } else {
        skip();
      }
    });
    out.names.count = book_.names_.size() - out.names.first;
    out.aliases.count = book_.aliases_.size() - out.aliases.first;
    out.states.count = book_.states_.size() - out.states.first;
    if (out.name.empty()) return;
    if (!biography.empty()) {
      out.description = biography;
    } else if (!definition.empty()) {
      out.description = definition;
    }
    if (out.role.empty()) out.role = !category.empty() ? category : occupation;
    for (const Name& from : gates) {
      const std::string key = folded(from.text);
      for (uint32_t i = 0; i < out.aliases.count; ++i) {
        Name& alias = book_.aliases_[out.aliases.first + i];
        if (folded(alias.text) == key) alias.from = from.from;
      }
    }
    book_.entries_.push_back(out);
  }

  void earlierName() {
    Name out;
    table([&](const std::string_view key) {
      if (key == "name") {
        out.text = text();
      } else if (key == "from") {
        const Place from = place();
        if (from.set) out.from = gate(from, true);
      } else {
        skip();
      }
    });
    if (!out.text.empty()) book_.names_.push_back(out);
  }

  void state(const bool later) {
    State out;
    Place from;
    table([&](const std::string_view key) {
      if (key == "role") {
        out.role = text();
      } else if (key == "status") {
        out.status = text();
      } else if (key == "description") {
        out.description = text();
      } else if (!placeField(key, from)) {
        skip();
      }
    });
    // The first one is what the chapter introduces the entry with, unless its page says otherwise.
    out.from = gate(from, later || from.page >= 0 || !from.set);
    book_.states_.push_back(out);
  }

  XRayBook& book_;
  char* p_;
  char* const end_;
  const ChapterByTitle& chapterByTitle_;
  int depth_ = 0;
  bool ok_ = true;
};

bool XRayBook::parse(char* data, const size_t size, const ChapterByTitle& chapterByTitle) {
  entries_.clear();
  names_.clear();
  aliases_.clear();
  states_.clear();
  return Parser(*this, data, size, chapterByTitle).run();
}

bool XRayBook::Gate::open(const Position& at) const {
  if (chapter == NEVER) return false;
  if (at.chapter != chapter) return at.chapter > chapter;
  return at.progress + 0.0005f >= progress;
}

bool XRayBook::Gate::operator<=(const Gate& other) const {
  return chapter != other.chapter ? chapter < other.chapter : progress <= other.progress;
}

bool XRayBook::isVisible(const Entry& entry, const Position& at) const {
  if (!entry.from.open(at)) return false;
  if (entry.states.count == 0) return true;
  const auto first = states_.begin() + entry.states.first;
  return std::any_of(first, first + entry.states.count, [&at](const State& state) { return state.from.open(at); });
}

std::vector<uint16_t> XRayBook::visible(const Position& at) const {
  std::vector<uint16_t> out;
  for (const Kind kind : {Kind::Person, Kind::Place, Kind::Term, Kind::Figure, Kind::Chapter}) {
    for (size_t i = 0; i < entries_.size(); ++i) {
      if (entries_[i].kind == kind && isVisible(entries_[i], at)) out.push_back(static_cast<uint16_t>(i));
    }
  }
  return out;
}

std::string_view XRayBook::name(const uint16_t index, const Position& at) const {
  const Entry& entry = entries_[index];
  if (entry.names.count == 0) return entry.name;
  std::string_view shown = names_[entry.names.first].text;
  for (uint32_t i = 1; i < entry.names.count; ++i) {
    const Name& later = names_[entry.names.first + i];
    if (later.from.open(at)) shown = later.text;
  }
  return shown;
}

std::string_view XRayBook::latest(const Entry& entry, std::string_view State::* field,
                                  const std::string_view otherwise, const Position& at) const {
  const State* best = nullptr;
  for (uint32_t i = 0; i < entry.states.count; ++i) {
    const State& state = states_[entry.states.first + i];
    if ((state.*field).empty() || !state.from.open(at)) continue;
    if (!best || best->from <= state.from) best = &state;
  }
  return best ? best->*field : otherwise;
}

std::string_view XRayBook::role(const uint16_t index, const Position& at) const {
  return latest(entries_[index], &State::role, entries_[index].role, at);
}

std::string_view XRayBook::status(const uint16_t index, const Position& at) const {
  // With states, the entry's own status is the last one of the book.
  const Entry& entry = entries_[index];
  return latest(entry, &State::status, entry.states.count ? std::string_view{} : entry.status, at);
}

std::string_view XRayBook::description(const uint16_t index, const Position& at) const {
  return latest(entries_[index], &State::description, entries_[index].description, at);
}

std::vector<std::string_view> XRayBook::aliases(const uint16_t index, const Position& at) const {
  const Entry& entry = entries_[index];
  std::vector<std::string_view> out;
  const std::string shown = folded(name(index, at));
  for (uint32_t i = 0; i < entry.aliases.count; ++i) {
    const Name& alias = aliases_[entry.aliases.first + i];
    if (alias.from.open(at) && folded(alias.text) != shown) out.push_back(alias.text);
  }
  return out;
}

std::vector<uint16_t> XRayBook::find(const std::string_view text, const Position& at) const {
  std::vector<uint16_t> exact, partial;
  const std::string query = folded(text);
  if (query.size() < 3) return exact;
  const bool parts = startsWithCapital(text) && !isCommonWord(query);
  for (size_t i = 0; i < entries_.size(); ++i) {
    if (entries_[i].kind == Kind::Chapter || !isVisible(entries_[i], at)) continue;
    const auto index = static_cast<uint16_t>(i);
    auto names = aliases(index, at);
    names.push_back(name(index, at));
    bool part = false;
    bool whole = false;
    for (const auto& name : names) {
      const std::string known = folded(name);
      if (known.size() < 3) continue;
      whole |= known == query;
      part |= parts && (known.find(query) != std::string::npos ||
                        (!isCommonWord(known) && query.find(known) != std::string::npos));
    }
    if (whole) {
      exact.push_back(index);
    } else if (part) {
      partial.push_back(index);
    }
  }
  return exact.empty() ? partial : exact;
}

}  // namespace xray
