#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// A book's X-Ray: its people, places, terms and chapter summaries, read from the files of KOReader's X-Ray plugin
// (github.com/ultimatejimmy/xray.koplugin): xray_cache.json, its exchange format, or xray_cache.lua, its own cache.
// Nothing from further into the book than the given position is returned.
namespace xray {

enum class Kind : uint8_t { Person, Place, Term, Figure, Chapter };

// Where the reader is. KOReader's page numbers mean nothing here, so places in the book are a contents entry and the
// share of its pages read.
struct Position {
  int chapter = 1;        // 1-based contents entry
  float progress = 0.0f;  // 0 on the entry's first page, 1 on its last
};

class XRayBook {
 public:
  static constexpr size_t MAX_BYTES = 5 * 1024 * 1024;  // the plugin's own limit
  // The 1-based contents entry with this title, 0 when there is none.
  using ChapterByTitle = std::function<int(std::string_view)>;

  // `data` holds `size` bytes and a NUL after them. It is changed, and must outlive this object: names and texts stay
  // in it. False: not such a file, or a damaged one.
  bool parse(char* data, size_t size, const ChapterByTitle& chapterByTitle);

  // Entries to show at `at`, by kind.
  std::vector<uint16_t> visible(const Position& at) const;
  // Entries that go by `text` at `at`. A part of a name counts when the text starts with a capital.
  std::vector<uint16_t> find(std::string_view text, const Position& at) const;

  Kind kind(const uint16_t index) const { return entries_[index].kind; }
  std::string_view name(uint16_t index, const Position& at) const;
  std::string_view role(uint16_t index, const Position& at) const;
  std::string_view status(uint16_t index, const Position& at) const;
  std::string_view description(uint16_t index, const Position& at) const;
  std::vector<std::string_view> aliases(uint16_t index, const Position& at) const;

 private:
  class Parser;

  struct Gate {
    static constexpr int16_t NEVER = INT16_MAX;
    int16_t chapter = 0;  // 0: open from the start
    float progress = 0.0f;
    bool open(const Position& at) const;
    bool operator<=(const Gate& other) const;
  };
  struct Name {
    std::string_view text;
    Gate from;
  };
  // What is known from `from` on.
  struct State {
    std::string_view role, status, description;
    Gate from;
  };
  struct Range {
    uint32_t first = 0;
    uint32_t count = 0;
  };
  struct Entry {
    Kind kind = Kind::Person;
    std::string_view name, role, status, description;
    Gate from;
    Range names;  // earlier names, in names_
    Range aliases;
    Range states;
  };

  bool isVisible(const Entry& entry, const Position& at) const;
  std::string_view latest(const Entry& entry, std::string_view State::* field, std::string_view otherwise,
                          const Position& at) const;

  std::vector<Entry> entries_;
  std::vector<Name> names_;
  std::vector<Name> aliases_;
  std::vector<State> states_;
};

}  // namespace xray
