#include "MailText.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace mail {

namespace {

constexpr int PARTS_DEEP = 8;
constexpr size_t RUN_MAX = 4096;
// A line of plain text at least this long was cut by the program that sent it: the next one goes on with it.
constexpr size_t WRAPPED_LINE = 58;

char lower(const char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

bool same(const std::string_view a, const std::string_view b) {
  return a.size() == b.size() &&
         std::equal(a.begin(), a.end(), b.begin(), [](const char x, const char y) { return lower(x) == lower(y); });
}

bool starts(const std::string_view text, const std::string_view with) {
  return text.size() >= with.size() && same(text.substr(0, with.size()), with);
}

size_t findNoCase(const std::string_view text, const std::string_view what, const size_t from = 0) {
  for (size_t i = from; i + what.size() <= text.size(); ++i) {
    if (same(text.substr(i, what.size()), what)) return i;
  }
  return std::string_view::npos;
}

bool blank(const char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

std::string_view trim(std::string_view text) {
  while (!text.empty() && blank(text.front())) text.remove_prefix(1);
  while (!text.empty() && blank(text.back())) text.remove_suffix(1);
  return text;
}

void putUtf8(std::string& out, const uint32_t c) {
  if (c < 0x80) {
    out += static_cast<char>(c);
  } else if (c < 0x800) {
    out += static_cast<char>(0xC0 | c >> 6);
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else if (c < 0x10000) {
    out += static_cast<char>(0xE0 | c >> 12);
    out += static_cast<char>(0x80 | (c >> 6 & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  } else if (c < 0x110000) {
    out += static_cast<char>(0xF0 | c >> 18);
    out += static_cast<char>(0x80 | (c >> 12 & 0x3F));
    out += static_cast<char>(0x80 | (c >> 6 & 0x3F));
    out += static_cast<char>(0x80 | (c & 0x3F));
  }
}

int hexDigit(const char c) {
  if (c >= '0' && c <= '9') return c - '0';
  const char l = lower(c);
  return l >= 'a' && l <= 'f' ? l - 'a' + 10 : -1;
}

std::string fromQuoted(const std::string_view in, const bool inHeader) {
  std::string out;
  out.reserve(in.size());
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] == '_' && inHeader) {
      out += ' ';
    } else if (in[i] != '=') {
      out += in[i];
    } else if (i + 2 < in.size() && hexDigit(in[i + 1]) >= 0 && hexDigit(in[i + 2]) >= 0) {
      out += static_cast<char>(hexDigit(in[i + 1]) * 16 + hexDigit(in[i + 2]));
      i += 2;
    } else {
      // A = at the end of a line: the line goes on.
      size_t end = i + 1;
      while (end < in.size() && (in[end] == ' ' || in[end] == '\t' || in[end] == '\r')) ++end;
      if (end < in.size() && in[end] == '\n') {
        i = end;
      } else if (end < in.size()) {
        out += '=';
      } else {
        i = end;
      }
    }
  }
  return out;
}

constexpr char BASE64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string fromBase64(const std::string_view in) {
  std::string out;
  out.reserve(in.size() * 3 / 4);
  uint32_t bits = 0;
  int count = 0;
  for (const char c : in) {
    int value;
    if (c >= 'A' && c <= 'Z') {
      value = c - 'A';
    } else if (c >= 'a' && c <= 'z') {
      value = c - 'a' + 26;
    } else if (c >= '0' && c <= '9') {
      value = c - '0' + 52;
    } else if (c == '+' || c == '-') {
      value = 62;
    } else if (c == '/' || c == '_') {
      value = 63;
    } else {
      continue;
    }
    bits = bits << 6 | static_cast<uint32_t>(value);
    count += 6;
    if (count >= 8) {
      count -= 8;
      out += static_cast<char>(bits >> count & 0xFF);
    }
  }
  return out;
}

bool isUtf8(const std::string_view text) {
  for (size_t i = 0; i < text.size();) {
    const auto c = static_cast<unsigned char>(text[i]);
    const size_t n = c < 0x80 ? 1 : c >= 0xC2 && c <= 0xDF ? 2 : (c & 0xF0) == 0xE0 ? 3 : c >= 0xF0 && c <= 0xF4 ? 4 : 0;
    if (n == 0) return false;
    // The last letter may be cut where the mail was.
    for (size_t k = 1; k < n && i + k < text.size(); ++k) {
      if ((static_cast<unsigned char>(text[i + k]) & 0xC0) != 0x80) return false;
    }
    i += n;
  }
  return true;
}

// Western Europe's one-byte letters, unless it is UTF-8 whatever it says. Other alphabets in one-byte sets are not
// known here.
std::string toUtf8(std::string text, const std::string_view charset) {
  if (isUtf8(text)) return text;
  static constexpr uint16_t WINDOWS[32] = {0x20AC, 0x81,   0x201A, 0x192,  0x201E, 0x2026, 0x2020, 0x2021,
                                           0x2C6,  0x2030, 0x160,  0x2039, 0x152,  0x8D,   0x17D,  0x8F,
                                           0x90,   0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
                                           0x2DC,  0x2122, 0x161,  0x203A, 0x153,  0x9D,   0x17E,  0x178};
  if (starts(charset, "utf")) return text;  // damaged: the bad bytes are left out when it is shown
  std::string out;
  out.reserve(text.size() * 5 / 4);
  for (const char c : text) {
    const auto b = static_cast<unsigned char>(c);
    if (b >= 0x80 && b < 0xA0) {
      putUtf8(out, WINDOWS[b - 0x80]);
    } else if (b == 0xA4 && same(charset, "iso-8859-15")) {
      putUtf8(out, 0x20AC);
    } else {
      putUtf8(out, b);
    }
  }
  return out;
}

// "=?utf-8?Q?Caf=C3=A9?=" in a header.
std::string decodeWords(const std::string_view in) {
  std::string out;
  size_t at = 0;
  bool afterWord = false;
  while (at < in.size()) {
    const size_t start = in.find("=?", at);
    const size_t set = start == std::string_view::npos ? start : in.find('?', start + 2);
    const size_t how = set == std::string_view::npos ? set : in.find('?', set + 1);
    const size_t end = how == std::string_view::npos ? how : in.find("?=", how + 1);
    if (end == std::string_view::npos) break;
    const std::string_view between = in.substr(at, start - at);
    // Blanks between two such words are not part of the text.
    if (!afterWord || !trim(between).empty()) out += toUtf8(std::string(between), "");
    const std::string_view charset = in.substr(start + 2, set - start - 2);
    const std::string_view text = in.substr(how + 1, end - how - 1);
    out += toUtf8(lower(in[set + 1]) == 'b' ? fromBase64(text) : fromQuoted(text, true), charset);
    afterWord = true;
    at = end + 2;
  }
  out += toUtf8(std::string(in.substr(at)), "");
  // One line, as it is shown.
  std::string line;
  for (const char c : out) {
    const bool space = static_cast<unsigned char>(c) <= ' ';
    if (!space) {
      line += c;
    } else if (!line.empty() && line.back() != ' ') {
      line += ' ';
    }
  }
  while (!line.empty() && line.back() == ' ') line.pop_back();
  return line;
}

struct Part {
  std::string_view head;
  std::string_view body;
};

Part split(const std::string_view raw) {
  for (size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] != '\n') continue;
    size_t next = i + 1;
    if (next < raw.size() && raw[next] == '\r') ++next;
    if (next < raw.size() && raw[next] == '\n') return {raw.substr(0, i + 1), raw.substr(next + 1)};
  }
  return {raw, {}};
}

// The value of a header, its lines joined. Empty when it is not there.
std::string header(const std::string_view head, const std::string_view name) {
  for (size_t at = 0; at < head.size();) {
    size_t end = std::min(head.find('\n', at), head.size());
    const bool found = end - at > name.size() && head[at + name.size()] == ':' && same(head.substr(at, name.size()), name);
    std::string value;
    if (found) value = head.substr(at + name.size() + 1, end - at - name.size() - 1);
    while (end + 1 < head.size() && (head[end + 1] == ' ' || head[end + 1] == '\t')) {
      const size_t next = std::min(head.find('\n', end + 1), head.size());
      if (found) value += head.substr(end, next - end);
      end = next;
    }
    if (found) {
      value.erase(std::remove_if(value.begin(), value.end(), [](const char c) { return c == '\r' || c == '\n'; }),
                  value.end());
      return std::string(trim(value));
    }
    at = end + 1;
  }
  return {};
}

// boundary, charset, name: `; name=value` in a header, with or without quotes.
std::string parameter(const std::string& value, const std::string_view name) {
  bool quoted = false;
  for (size_t i = 0; i < value.size(); ++i) {
    if (value[i] == '"') quoted = !quoted;
    if (quoted || value[i] != ';') continue;
    size_t at = i + 1;
    while (at < value.size() && blank(value[at])) ++at;
    if (!starts(std::string_view(value).substr(at), name)) continue;
    at += name.size();
    // name*0=, name*=utf-8''...: only the first piece.
    const bool extended = at < value.size() && value[at] == '*';
    while (at < value.size() && value[at] != '=' && value[at] != ';') ++at;
    if (at >= value.size() || value[at] != '=') continue;
    ++at;
    while (at < value.size() && blank(value[at])) ++at;
    std::string out;
    if (at < value.size() && value[at] == '"') {
      for (++at; at < value.size() && value[at] != '"'; ++at) {
        if (value[at] == '\\' && at + 1 < value.size()) ++at;
        out += value[at];
      }
    } else {
      while (at < value.size() && value[at] != ';' && !blank(value[at])) out += value[at++];
    }
    if (extended) {
      const size_t language = out.find('\'');
      const size_t text = language == std::string::npos ? language : out.find('\'', language + 1);
      if (text != std::string::npos) out.erase(0, text + 1);
      std::string plain;
      for (size_t k = 0; k < out.size(); ++k) {
        if (out[k] == '%' && k + 2 < out.size() && hexDigit(out[k + 1]) >= 0 && hexDigit(out[k + 2]) >= 0) {
          plain += static_cast<char>(hexDigit(out[k + 1]) * 16 + hexDigit(out[k + 2]));
          k += 2;
        } else {
          plain += out[k];
        }
      }
      return plain;
    }
    return out;
  }
  return {};
}

// "Anna Weber <anna@example.org>", "anna@example.org (Anna)", "anna@example.org". The first of several.
void person(const std::string& value, std::string& name, std::string& address) {
  bool quoted = false;
  size_t end = value.size();
  size_t open = std::string::npos;
  for (size_t i = 0; i < value.size(); ++i) {
    if (value[i] == '"') quoted = !quoted;
    if (quoted) continue;
    if (value[i] == '<') open = i;
    if (value[i] == ',') {
      end = i;
      break;
    }
  }
  if (open == std::string::npos) {
    const size_t comment = value.find('(');
    address = trim(std::string_view(value).substr(0, std::min(end, comment)));
    if (comment < end) {
      name = decodeWords(std::string_view(value).substr(comment + 1, std::min(value.find(')', comment), end) - comment - 1));
    }
  } else {
    const size_t close = std::min(value.find('>', open), value.size());
    address = trim(std::string_view(value).substr(open + 1, close - open - 1));
    std::string plain;
    for (const char c : trim(std::string_view(value).substr(0, open))) {
      if (c != '"' && c != '\\') plain += c;
    }
    name = decodeWords(plain);
  }
  if (name.empty()) name = address;
}

int64_t days(int year, const int month, const int day) {  // since 1970, of the Gregorian calendar
  year -= month <= 2;
  const int64_t era = (year >= 0 ? year : year - 399) / 400;
  const auto yoe = static_cast<unsigned>(year - era * 400);
  const unsigned doy = (153 * static_cast<unsigned>(month > 2 ? month - 3 : month + 9) + 2) / 5 + static_cast<unsigned>(day) - 1;
  return era * 146097 + static_cast<int64_t>(yoe * 365 + yoe / 4 - yoe / 100 + doy) - 719468;
}

constexpr char MONTHS[] = "JanFebMarAprMayJunJulAugSepOctNovDec";

// "Tue, 29 Dec 2026 10:02:11 +0100"
int64_t date(const std::string& value) {
  const size_t comma = value.find(',');
  const char* text = value.c_str() + (comma == std::string::npos ? 0 : comma + 1);
  int day = 0;
  int year = 0;
  int hour = 0;
  int minute = 0;
  int second = 0;
  char month[4] = {};
  char zone[8] = {};
  if (sscanf(text, " %d %3s %d %d:%d:%d %7s", &day, month, &year, &hour, &minute, &second, zone) < 6) {
    second = 0;
    if (sscanf(text, " %d %3s %d %d:%d %7s", &day, month, &year, &hour, &minute, zone) < 5) return 0;
  }
  int number = 0;
  for (int i = 0; i < 12; ++i) {
    if (same(month, std::string_view(MONTHS + i * 3, 3))) number = i + 1;
  }
  if (number == 0 || day < 1 || day > 31) return 0;
  if (year < 50) year += 2000;
  if (year < 100) year += 1900;
  int away = 0;
  if (zone[0] == '+' || zone[0] == '-') {
    const int hhmm = atoi(zone + 1);
    away = (hhmm / 100 * 60 + hhmm % 100) * (zone[0] == '-' ? -60 : 60);
  }
  return days(year, number, day) * 86400 + hour * 3600 + minute * 60 + second - away;
}

struct Entity {
  const char* name;
  uint16_t is;
};
constexpr Entity ENTITIES[] = {
    {"amp", '&'},      {"lt", '<'},       {"gt", '>'},       {"quot", '"'},     {"apos", '\''},    {"nbsp", ' '},
    {"rsquo", 0x2019}, {"lsquo", 0x2018}, {"rdquo", 0x201D}, {"ldquo", 0x201C}, {"mdash", 0x2014}, {"ndash", 0x2013},
    {"hellip", 0x2026}, {"bull", 0x2022}, {"middot", 0xB7},  {"copy", 0xA9},    {"reg", 0xAE},     {"trade", 0x2122},
    {"euro", 0x20AC},  {"pound", 0xA3},   {"cent", 0xA2},    {"deg", 0xB0},     {"laquo", 0xAB},   {"raquo", 0xBB},
    {"times", 0xD7},   {"auml", 0xE4},    {"ouml", 0xF6},    {"uuml", 0xFC},    {"Auml", 0xC4},    {"Ouml", 0xD6},
    {"Uuml", 0xDC},    {"szlig", 0xDF},   {"eacute", 0xE9},  {"egrave", 0xE8},  {"agrave", 0xE0},  {"ccedil", 0xE7},
    {"ntilde", 0xF1},  {"aacute", 0xE1},  {"iacute", 0xED},  {"oacute", 0xF3},  {"uacute", 0xFA},  {"ecirc", 0xEA},
    {"zwnj", 0},       {"zwj", 0},        {"shy", 0},        {"rarr", 0x2192},  {"larr", 0x2190},  {"check", 0x2713}};

// Letters without a width that newsletters fill their preview with, and blanks of other widths.
bool invisible(const uint32_t c) {
  return c == 0xAD || c == 0x34F || c == 0x61C || (c >= 0x200B && c <= 0x200F) || (c >= 0x2060 && c <= 0x2064) ||
         c == 0xFEFF || (c >= 0xFE00 && c <= 0xFE0F);
}

void htmlText(const std::string_view in, Blocks& out) {
  std::string plain;
  for (size_t i = 0; i < in.size(); ++i) {
    if (in[i] != '&') {
      plain += in[i];
      continue;
    }
    const size_t end = in.find(';', i);
    if (end == std::string_view::npos || end - i > 10) {
      plain += '&';
      continue;
    }
    const std::string name(in.substr(i + 1, end - i - 1));
    if (name.size() > 1 && name[0] == '#') {
      const uint32_t c = lower(name[1]) == 'x' ? strtoul(name.c_str() + 2, nullptr, 16) : strtoul(name.c_str() + 1, nullptr, 10);
      if (c == 0xA0) {
        plain += ' ';
      } else if (!invisible(c)) {
        putUtf8(plain, c);
      }
    } else {
      const auto* entity = std::find_if(std::begin(ENTITIES), std::end(ENTITIES), [&](const Entity& e) { return name == e.name; });
      if (entity == std::end(ENTITIES)) {
        plain += '&';
        continue;
      }
      if (entity->is) putUtf8(plain, entity->is);
    }
    i = end;
  }
  out.text(plain);
}

bool oneOf(const std::string& tag, const std::initializer_list<const char*> tags) {
  return std::any_of(tags.begin(), tags.end(), [&tag](const char* t) { return tag == t; });
}

// The value of an attribute in lower case and without blanks, for the few questions below.
bool hidesItself(const std::string_view tag) {
  const size_t style = findNoCase(tag, "style");
  if (style == std::string_view::npos) return false;
  std::string packed;
  for (const char c : tag.substr(style)) {
    if (!blank(c)) packed += lower(c);
  }
  return packed.find("display:none") != std::string::npos;
}

std::string fromHtml(const std::string_view html) {
  Blocks out;
  int bold = 0;
  int italic = 0;
  std::string skipped;  // the element that is left out, with what is in it
  int skippedDeep = 0;
  for (size_t i = 0; i < html.size();) {
    if (html[i] != '<') {
      const size_t end = std::min(html.find('<', i), html.size());
      if (skipped.empty()) htmlText(html.substr(i, end - i), out);
      i = end;
      continue;
    }
    if (html.substr(i, 4) == "<!--") {
      const size_t end = html.find("-->", i + 4);
      if (end == std::string_view::npos) break;
      i = end + 3;
      continue;
    }
    // A > in quotes does not end the tag.
    size_t end = i + 1;
    char quote = 0;
    for (; end < html.size() && (quote || html[end] != '>'); ++end) {
      if (quote) {
        if (html[end] == quote) quote = 0;
      } else if ((html[end] == '"' || html[end] == '\'') && html[end - 1] == '=') {
        quote = html[end];
      }
    }
    if (end >= html.size()) break;
    const std::string_view tag = html.substr(i + 1, end - i - 1);
    i = end + 1;
    const bool closing = !tag.empty() && tag[0] == '/';
    std::string name;
    for (size_t k = closing ? 1 : 0; k < tag.size() && !blank(tag[k]) && tag[k] != '/'; ++k) name += lower(tag[k]);
    if (name.empty()) {
      if (skipped.empty()) out.text("<");
      continue;
    }

    if (!skipped.empty()) {
      if (name == skipped) skippedDeep += closing ? -1 : 1;
      if (skippedDeep == 0) skipped.clear();
      continue;
    }
    const bool empty = oneOf(name, {"br", "img", "hr", "meta", "link", "input", "col", "area", "base", "wbr"}) ||
                       (!tag.empty() && tag.back() == '/');
    if (!closing && !empty && (oneOf(name, {"script", "style", "head", "title", "select", "svg"}) || hidesItself(tag))) {
      skipped = name;
      skippedDeep = 1;
      continue;
    }
    if (oneOf(name, {"b", "strong"})) {
      bold = std::max(0, bold + (closing ? -1 : 1));
    } else if (oneOf(name, {"i", "em"})) {
      italic = std::max(0, italic + (closing ? -1 : 1));
    } else if (name.size() == 2 && name[0] == 'h' && name[1] >= '1' && name[1] <= '6') {
      bold = std::max(0, bold + (closing ? -1 : 1));
      out.paragraph();
    } else if (name == "li" && !closing) {
      out.item();
    } else if (name == "hr") {
      out.rule();
    } else if (oneOf(name, {"p", "div", "br", "li", "ul", "ol", "tr", "table", "blockquote", "center", "section",
                            "article", "header", "footer", "pre", "dt", "dd"})) {
      out.paragraph();
    } else if (oneOf(name, {"td", "th"})) {
      out.text(" ");
    }
    out.style(bold > 0, italic > 0);
  }
  return out.take();
}

std::string fromPlain(const std::string_view text) {
  Blocks out;
  bool joined = false;
  bool wasQuoted = false;
  for (size_t at = 0; at < text.size();) {
    const size_t end = std::min(text.find('\n', at), text.size());
    std::string_view line = text.substr(at, end - at);
    at = end + 1;
    const bool quoted = !line.empty() && line[0] == '>';
    while (!line.empty() && (line[0] == '>' || (quoted && line[0] == ' '))) line.remove_prefix(1);
    line = trim(line);
    const bool item = line.size() > 2 && (line[0] == '-' || line[0] == '*') && line[1] == ' ';
    if (!joined || line.empty() || quoted != wasQuoted || item) {
      if (item) {
        out.item();
      } else {
        out.paragraph();
      }
    } else {
      out.text(" ");
    }
    // Someone else's words, from the mail this one answers.
    out.style(false, quoted);
    out.text(item ? line.substr(2) : line);
    joined = line.size() >= WRAPPED_LINE;
    wasQuoted = quoted;
  }
  return out.take();
}

struct Found {
  std::string html;
  std::string plain;
  std::vector<std::string> attachments;
};

void walk(const Part& part, const int deep, Found& found) {
  const std::string type = header(part.head, "Content-Type");
  if (starts(type, "multipart/")) {
    const std::string boundary = "--" + parameter(type, "boundary");
    if (boundary.size() == 2 || deep >= PARTS_DEEP) return;
    size_t start = std::string_view::npos;
    for (size_t at = 0; at <= part.body.size();) {
      const size_t mark = part.body.find(boundary, at);
      const bool atLine = mark == std::string_view::npos || mark == 0 || part.body[mark - 1] == '\n';
      if (!atLine) {
        at = mark + 1;
        continue;
      }
      if (start != std::string_view::npos) {
        walk(split(part.body.substr(start, std::min(mark, part.body.size()) - start)), deep + 1, found);
      }
      if (mark == std::string_view::npos || part.body.substr(mark + boundary.size(), 2) == "--") break;
      const size_t line = part.body.find('\n', mark);
      if (line == std::string_view::npos) break;
      start = at = line + 1;
    }
    return;
  }
  const std::string placed = header(part.head, "Content-Disposition");
  std::string file = parameter(placed, "filename");
  if (file.empty()) file = parameter(type, "name");
  const bool text = type.empty() || starts(type, "text/");
  if (starts(placed, "attachment") || !text) {
    // A picture that belongs to the layout is no attachment.
    if (!file.empty() && !starts(placed, "inline") && header(part.head, "Content-ID").empty()) {
      found.attachments.push_back(decodeWords(file));
    }
    return;
  }
  const bool html = starts(type, "text/html");
  if (!html && !type.empty() && !starts(type, "text/plain")) return;
  std::string& into = html ? found.html : found.plain;
  const std::string encoding = header(part.head, "Content-Transfer-Encoding");
  std::string body = same(encoding, "base64")             ? fromBase64(part.body)
                     : same(encoding, "quoted-printable") ? fromQuoted(part.body, false)
                                                          : std::string(part.body);
  body = toUtf8(std::move(body), parameter(type, "charset"));
  if (into.empty()) {
    into = std::move(body);
  } else {
    into += html ? "<br>" : "\n\n";
    into += body;
  }
}

}  // namespace

void Blocks::flush() {
  while (!run_.empty()) {
    size_t length = std::min(run_.size(), RUN_MAX);
    while (length < run_.size() && length > 1 && (static_cast<unsigned char>(run_[length]) & 0xC0) == 0x80) --length;
    out_ += '\x02';
    out_ += static_cast<char>(runStyle_);
    out_ += '\x01';
    out_ += static_cast<char>(length & 0xFF);
    out_ += static_cast<char>(length >> 8);
    out_.append(run_, 0, length);
    run_.erase(0, length);
  }
}

void Blocks::rule() {
  open(PARAGRAPH);
  if (!out_.empty()) out_ += '\x15';
}

void Blocks::text(const std::string_view utf8) {
  for (size_t i = 0; i < utf8.size(); ++i) {
    const auto c = static_cast<unsigned char>(utf8[i]);
    if (c <= ' ') {
      space_ = true;
      continue;
    }
    if (c == 0xC2 && i + 1 < utf8.size() && static_cast<unsigned char>(utf8[i + 1]) == 0xA0) {  // no-break space
      space_ = true;
      ++i;
      continue;
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
      const uint32_t letter = (c & 0x0Fu) << 12 | (static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu) << 6 |
                              (static_cast<unsigned char>(utf8[i + 2]) & 0x3Fu);
      if (invisible(letter)) {
        i += 2;
        continue;
      }
    }
    if (next_ != NONE) {
      out_ += next_ == HEADING ? "\x11" : next_ == ITEM ? "\x12" : "\x10";
      if (next_ == HEADING) out_ += '\x01';
      if (next_ == ITEM) out_.append(2, '\0');
      next_ = NONE;
      begun_ = false;
      runStyle_ = style_;
    }
    if (style_ != runStyle_) {
      if (space_ && begun_) run_ += ' ';
      space_ = false;
      flush();
      runStyle_ = style_;
    }
    if (space_ && begun_) run_ += ' ';
    space_ = false;
    run_ += static_cast<char>(c);
    begun_ = true;
  }
}

std::string Blocks::take() {
  flush();
  if (!out_.empty()) out_ += '\0';
  next_ = PARAGRAPH;
  return std::move(out_);
}

Message parse(const std::string_view raw) {
  Message message;
  const Part whole = split(raw);
  Head& head = message.head;
  person(header(whole.head, "From"), head.name, head.address);
  const std::string answerTo = header(whole.head, "Reply-To");
  if (!answerTo.empty()) {
    std::string name;
    person(answerTo, name, head.address);
  }
  head.subject = decodeWords(header(whole.head, "Subject"));
  head.messageId = header(whole.head, "Message-ID");
  head.date = date(header(whole.head, "Date"));
  Found found;
  walk(whole, 0, found);
  if (!found.html.empty()) message.body = fromHtml(found.html);
  if (message.body.empty()) message.body = fromPlain(found.plain);
  message.attachments = std::move(found.attachments);
  return message;
}

std::string toBase64(const std::string_view bytes) {
  std::string out;
  for (size_t i = 0; i < bytes.size(); i += 3) {
    const size_t left = bytes.size() - i;
    const auto at = [&bytes, i, left](const size_t k) { return k < left ? static_cast<unsigned char>(bytes[i + k]) : 0u; };
    const uint32_t bits = at(0) << 16 | at(1) << 8 | at(2);
    out += BASE64[bits >> 18];
    out += BASE64[bits >> 12 & 63];
    out += left > 1 ? BASE64[bits >> 6 & 63] : '=';
    out += left > 2 ? BASE64[bits & 63] : '=';
  }
  return out;
}

namespace {
// A header's text: as it is, or in words of base64 that each end with a whole letter.
std::string encodeWords(const std::string& text) {
  if (std::all_of(text.begin(), text.end(), [](const char c) { return c >= ' ' && c <= '~'; }) && text.size() < 200) {
    return text;
  }
  constexpr size_t WORD = 42;  // bytes, so that a line stays below 76 characters
  std::string out;
  for (size_t at = 0; at < text.size();) {
    size_t end = std::min(at + WORD, text.size());
    while (end < text.size() && end > at + 1 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;
    if (!out.empty()) out += "\r\n ";
    out += "=?utf-8?B?" + toBase64(std::string_view(text).substr(at, end - at)) + "?=";
    at = end;
  }
  return out;
}

// Nothing typed may start another header.
std::string oneLine(std::string text) {
  for (char& c : text) {
    if (static_cast<unsigned char>(c) < ' ') c = ' ';
  }
  return text;
}
}  // namespace

std::string compose(const Outgoing& mail) {
  const std::string from = oneLine(mail.from);
  std::string out = "From: <" + from + ">\r\nTo: <" + oneLine(mail.to) + ">\r\nSubject: " +
                    encodeWords(oneLine(mail.subject)) + "\r\n";
  if (mail.date > 0) {
    int64_t day = mail.date / 86400;
    const int seconds = static_cast<int>(mail.date % 86400);
    static constexpr char WEEK[] = "ThuFriSatSunMonTueWed";
    const int weekday = static_cast<int>(day % 7);
    int year = 1970 + static_cast<int>(day / 366);
    while (days(year + 1, 1, 1) <= day) ++year;
    int month = 1;
    while (month < 12 && days(year, month + 1, 1) <= day) ++month;
    char line[64];
    snprintf(line, sizeof(line), "Date: %.3s, %d %.3s %d %02d:%02d:%02d +0000\r\n", WEEK + weekday * 3,
             static_cast<int>(day - days(year, month, 1)) + 1, MONTHS + (month - 1) * 3, year, seconds / 3600,
             seconds / 60 % 60, seconds % 60);
    out += line;
  }
  const size_t at = from.find('@');
  out += "Message-ID: <" + mail.id + (at == std::string::npos ? "@localhost" : from.substr(at)) + ">\r\n";
  if (!mail.answers.empty()) {
    const std::string answers = oneLine(mail.answers);
    out += "In-Reply-To: " + answers + "\r\nReferences: " + answers + "\r\n";
  }
  out += "MIME-Version: 1.0\r\nContent-Type: text/plain; charset=utf-8\r\nContent-Transfer-Encoding: base64\r\n\r\n";
  const std::string body = toBase64(mail.text);
  for (size_t i = 0; i < body.size(); i += 76) out += body.substr(i, 76) + "\r\n";
  return out;
}

std::string answerSubject(const std::string& subject) { return starts(subject, "re:") ? subject : "Re: " + subject; }

bool isAddress(const std::string_view text) {
  const size_t at = text.find('@');
  if (at == 0 || at == std::string_view::npos || at + 1 >= text.size() || text.find('@', at + 1) != std::string_view::npos) {
    return false;
  }
  return std::all_of(text.begin(), text.end(), [](const char c) { return c > ' ' && c != '<' && c != '>' && c != 0x7F; });
}

}  // namespace mail
