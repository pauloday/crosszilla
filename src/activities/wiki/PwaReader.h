#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "WikiRenderStream.h"
#include "WikiSource.h"

// Reads PocketWiki archives (.pwa, format version 1), after PocketWiki's core/pocketwiki/PwaReader
// (https://github.com/mohitagw15856/PocketWiki, MIT; the format is its docs/ARCHIVE_FORMAT.md). Only a few small
// records are in memory at a time, however large the archive is. Changed here: sizes and offsets from the file are
// checked, blocks go through the firmware's own InflateStream, titles are listed in title order, and a search also
// finds later words of a title.
namespace wiki {

// True when the fold key starts with `prefix`, or a later word of it does.
bool startsWord(const std::string& key, const std::string& prefix);

struct Hit {
  uint32_t articleId = 0;
  std::string title;
};

// A search for later words of the titles: it goes through the index in parts, for a caller that has other work between.
struct LaterWords {
  std::string prefix;
  uint32_t next = 0;     // the title to go on with
  uint32_t scanned = 0;  // bytes
};

class PwaReader {
 public:
  explicit PwaReader(Source& source) : source_(source) {}

  // Reads and checks the header.
  bool open();
  const std::string& name() const { return name_; }
  uint32_t articleCount() const { return count_; }

  // An article's title by its id; false when there is no such article.
  bool title(uint32_t articleId, std::string& out);
  // The article at `position` of the list sorted by title.
  bool byPosition(uint32_t position, Hit& out);

  // The number of words in an article, about: from the size of its text, rounded to hundreds. 0 when not known.
  uint32_t words(uint32_t articleId);

  // Titles that start with `query`. Case and accents do not matter.
  std::vector<Hit> search(const std::string& query, size_t limit);
  // Adds titles with a later word that starts with it, up to `limit` hits, from the next part of the index. True while
  // there is more to look through: at most INDEX_SCAN_MAX bytes in all.
  static LaterWords laterWords(const std::string& query);
  bool searchLaterWords(LaterWords& search, size_t limit, std::vector<Hit>& hits);
  // The article with exactly this title (ids change when an archive is built again).
  bool find(const std::string& title, uint32_t& articleId);

  // Decodes an article into `sink`, block by block. False on a damaged archive, a read error or no memory.
  bool readArticle(uint32_t articleId, RenderSink& sink);

  static constexpr uint32_t INDEX_SCAN_MAX = 2 * 1024 * 1024;

 private:
  struct Record {
    uint32_t keyOffset = 0;
    uint16_t keyLength = 0;
    uint32_t articleId = 0;
  };
  bool record(uint32_t position, Record& out);
  bool key(uint32_t position, std::string& key, uint32_t& articleId);
  bool lowerBound(const std::string& prefix, uint32_t& position);

  Source& source_;
  std::string name_;
  uint32_t count_ = 0;
  uint32_t titleTable_ = 0;
  uint32_t directory_ = 0;
};

}  // namespace wiki
