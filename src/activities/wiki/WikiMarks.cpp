#include "WikiMarks.h"

#include <algorithm>
#include <cstdlib>

namespace wiki {

namespace {
auto findTitle(std::vector<Mark>& marks, const std::string& title) {
  return std::find_if(marks.begin(), marks.end(), [&title](const Mark& mark) { return mark.title == title; });
}

void putFirst(std::vector<Mark>& marks, Mark mark, const size_t max) {
  marks.insert(marks.begin(), std::move(mark));
  if (marks.size() > max) marks.resize(max);
}

// One line each: list, id, position, title. A mark with a turn has it after the id: id.turn.
void write(std::string& out, const char list, const std::vector<Mark>& marks) {
  for (const Mark& mark : marks) {
    out += list;
    out += '\t' + std::to_string(mark.articleId);
    if (mark.turn > 0) out += '.' + std::to_string(mark.turn);
    out += '\t' + std::to_string(mark.position) + '\t';
    for (const char c : mark.title) out += c == '\n' || c == '\r' ? ' ' : c;
    out += '\n';
  }
}
}  // namespace

void Marks::read(const uint32_t articleId, const std::string& title, const uint32_t position,
                 const uint32_t turn) {
  const auto old = findTitle(recent_, title);
  if (old != recent_.end()) recent_.erase(old);
  putFirst(recent_, Mark{articleId, position, title, turn}, RECENT_MAX);
}

uint32_t Marks::lastTurn() const {
  uint32_t last = 0;
  for (const Mark& mark : recent_) last = std::max(last, mark.turn);
  return last;
}

bool Marks::isSaved(const std::string& title) const {
  return std::any_of(saved_.begin(), saved_.end(), [&title](const Mark& mark) { return mark.title == title; });
}

bool Marks::toggleSaved(const uint32_t articleId, const std::string& title, const uint32_t position) {
  const auto old = findTitle(saved_, title);
  if (old != saved_.end()) {
    saved_.erase(old);
    return false;
  }
  putFirst(saved_, Mark{articleId, position, title}, SAVED_MAX);
  return true;
}

void Marks::left(const std::string& title, const uint32_t position) {
  for (auto* marks : {&recent_, &saved_}) {
    const auto mark = findTitle(*marks, title);
    if (mark != marks->end()) mark->position = position;
  }
}

std::string Marks::serialize() const {
  std::string out;
  write(out, 'r', recent_);
  write(out, 's', saved_);
  return out;
}

void Marks::parse(const std::string& text) {
  recent_.clear();
  saved_.clear();
  for (size_t start = 0; start < text.size();) {
    const size_t end = std::min(text.find('\n', start), text.size());
    const std::string line = text.substr(start, end - start);
    start = end + 1;
    const size_t second = line.find('\t', 2);
    const size_t third = second == std::string::npos ? second : line.find('\t', second + 1);
    if (third == std::string::npos || line[1] != '\t' || third + 1 >= line.size()) continue;
    auto& marks = line[0] == 's' ? saved_ : recent_;
    if (marks.size() >= (line[0] == 's' ? SAVED_MAX : RECENT_MAX)) continue;
    char* afterId = nullptr;
    const auto id = static_cast<uint32_t>(strtoul(line.c_str() + 2, &afterId, 10));
    marks.push_back(Mark{id, static_cast<uint32_t>(strtoul(line.c_str() + second + 1, nullptr, 10)),
                         line.substr(third + 1),
                         *afterId == '.' ? static_cast<uint32_t>(strtoul(afterId + 1, nullptr, 10)) : 0});
  }
}

}  // namespace wiki
