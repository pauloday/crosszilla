#include "PwaReader.h"

#include <InflateStream.h>
#include <Memory.h>

#include <algorithm>
#include <cstring>

#include "WikiFold.h"

namespace wiki {

namespace {
constexpr uint32_t HEADER_SIZE = 72;
constexpr uint32_t TITLE_RECORD_SIZE = 10;
constexpr uint32_t ARTICLE_SIZE = 18;
constexpr uint32_t BLOCK_SIZE = 12;
constexpr uint16_t FORMAT_VERSION = 1;
constexpr size_t NAME_SIZE = 24;
// The companion's blocks are 4 KB unless told otherwise. A larger claim than this is a damaged file.
constexpr uint32_t BLOCK_MAX = 512 * 1024;
// Titles are a few words; longer ones would not fit a row anyway.
constexpr uint16_t TITLE_MAX = 512;
constexpr uint32_t SCAN_RECORDS = 200;
// Of the text with its markup.
constexpr uint32_t BYTES_PER_WORD = 6;

uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }
uint32_t le32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
         static_cast<uint32_t>(p[3]) << 24;
}

bool startsWith(const std::string& text, const std::string& prefix) {
  return text.compare(0, prefix.size(), prefix) == 0;
}

// True when a word of `key` after the first starts with `prefix`.
bool laterWordStartsWith(const std::string& key, const std::string& prefix) {
  for (size_t at = key.find(prefix, 1); at != std::string::npos; at = key.find(prefix, at + 1)) {
    const auto before = static_cast<unsigned char>(key[at - 1]);
    const bool letter = before >= 0x80 || (before >= 'a' && before <= 'z') || (before >= '0' && before <= '9');
    if (!letter) return true;
  }
  return false;
}
}  // namespace

bool startsWord(const std::string& key, const std::string& prefix) {
  return !prefix.empty() && (startsWith(key, prefix) || laterWordStartsWith(key, prefix));
}

bool PwaReader::open() {
  count_ = 0;
  uint8_t h[HEADER_SIZE];
  if (!source_.read(0, h, sizeof(h))) return false;
  if (memcmp(h, "PWA1", 4) != 0 || le16(h + 4) != FORMAT_VERSION) return false;
  const uint32_t count = le32(h + 8);
  titleTable_ = le32(h + 12);
  directory_ = le32(h + 20);
  const uint64_t size = source_.size();
  if (titleTable_ + static_cast<uint64_t>(count) * TITLE_RECORD_SIZE > size ||
      directory_ + static_cast<uint64_t>(count) * ARTICLE_SIZE > size) {
    return false;
  }
  const char* name = reinterpret_cast<const char*>(h + 44);
  name_.assign(name, strnlen(name, NAME_SIZE));
  count_ = count;
  return true;
}

bool PwaReader::title(const uint32_t articleId, std::string& out) {
  uint8_t rec[ARTICLE_SIZE];
  if (articleId >= count_ || !source_.read(directory_ + articleId * ARTICLE_SIZE, rec, sizeof(rec))) return false;
  out.resize(std::min(le16(rec + 4), TITLE_MAX));
  return out.empty() || source_.read(le32(rec), out.data(), out.size());
}

uint32_t PwaReader::words(const uint32_t articleId) {
  uint8_t rec[ARTICLE_SIZE];
  if (articleId >= count_ || !source_.read(directory_ + articleId * ARTICLE_SIZE, rec, sizeof(rec))) return 0;
  const uint32_t words = le32(rec + 12) / BYTES_PER_WORD;
  return words == 0 ? 0 : std::max<uint32_t>(100, (words + 50) / 100 * 100);
}

bool PwaReader::record(const uint32_t position, Record& out) {
  uint8_t rec[TITLE_RECORD_SIZE];
  if (position >= count_ || !source_.read(titleTable_ + position * TITLE_RECORD_SIZE, rec, sizeof(rec))) return false;
  out = Record{le32(rec), std::min(le16(rec + 4), TITLE_MAX), le32(rec + 6)};
  return true;
}

bool PwaReader::key(const uint32_t position, std::string& key, uint32_t& articleId) {
  Record rec;
  if (!record(position, rec)) return false;
  articleId = rec.articleId;
  key.resize(rec.keyLength);
  return key.empty() || source_.read(rec.keyOffset, key.data(), key.size());
}

bool PwaReader::byPosition(const uint32_t position, Hit& out) {
  Record rec;
  if (!record(position, rec)) return false;
  out.articleId = rec.articleId;
  return title(rec.articleId, out.title);
}

// The first title whose key is not before `prefix`.
bool PwaReader::lowerBound(const std::string& prefix, uint32_t& position) {
  uint32_t lo = 0;
  uint32_t hi = count_;
  std::string at;
  uint32_t id = 0;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (!key(mid, at, id)) return false;
    if (at < prefix) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  position = lo;
  return true;
}

bool PwaReader::find(const std::string& wanted, uint32_t& articleId) {
  const std::string folded = foldKey(wanted);
  uint32_t position = 0;
  if (!lowerBound(folded, position)) return false;
  // Titles that differ only in case or accents share a key: take the exact one, else the first of them.
  bool found = false;
  std::string at;
  std::string shown;
  uint32_t id = 0;
  for (; key(position, at, id) && at == folded; ++position) {
    if (!found) articleId = id;
    found = true;
    if (title(id, shown) && shown == wanted) {
      articleId = id;
      break;
    }
  }
  return found;
}

std::vector<Hit> PwaReader::search(const std::string& query, const size_t limit) {
  std::vector<Hit> hits;
  const std::string prefix = foldKey(query);
  uint32_t position = 0;
  if (prefix.empty() || !lowerBound(prefix, position)) return hits;
  std::string at;
  Hit hit;
  for (; hits.size() < limit && key(position, at, hit.articleId) && startsWith(at, prefix); ++position) {
    if (title(hit.articleId, hit.title)) hits.push_back(hit);
  }
  return hits;
}

LaterWords PwaReader::laterWords(const std::string& query) { return LaterWords{foldKey(query)}; }

// Reads the index in runs of records, each with its keys in one go: the companion writes the keys in the order of the
// records, so this is two sequential reads for each run.
bool PwaReader::searchLaterWords(LaterWords& search, const size_t limit, std::vector<Hit>& hits) {
  if (search.prefix.empty() || search.next >= count_ || hits.size() >= limit || search.scanned >= INDEX_SCAN_MAX) {
    return false;
  }
  const uint32_t first = search.next;
  const uint32_t n = std::min(SCAN_RECORDS, count_ - first);
  search.next = count_;  // a read error ends the search
  std::vector<uint8_t> records(n * TITLE_RECORD_SIZE);
  if (!source_.read(titleTable_ + first * TITLE_RECORD_SIZE, records.data(), records.size())) return false;
  const uint32_t start = le32(records.data());
  const uint8_t* last = records.data() + (n - 1) * TITLE_RECORD_SIZE;
  const uint64_t end = static_cast<uint64_t>(le32(last)) + le16(last + 4);
  if (end < start || end - start > INDEX_SCAN_MAX) return false;
  std::string keys(static_cast<size_t>(end - start), '\0');
  if (!keys.empty() && !source_.read(start, keys.data(), keys.size())) return false;
  search.next = first + n;
  search.scanned += static_cast<uint32_t>(records.size() + keys.size());
  std::string at;
  Hit hit;
  for (uint32_t i = 0; i < n && hits.size() < limit; ++i) {
    const uint8_t* rec = records.data() + i * TITLE_RECORD_SIZE;
    const uint32_t offset = le32(rec);
    const uint16_t length = le16(rec + 4);
    if (offset < start || static_cast<uint64_t>(offset) + length > end) continue;
    at.assign(keys, offset - start, length);
    if (startsWith(at, search.prefix) || !laterWordStartsWith(at, search.prefix)) continue;
    hit.articleId = le32(rec + 6);
    if (title(hit.articleId, hit.title)) hits.push_back(hit);
  }
  return search.next < count_ && hits.size() < limit && search.scanned < INDEX_SCAN_MAX;
}

bool PwaReader::readArticle(const uint32_t articleId, RenderSink& sink) {
  uint8_t rec[ARTICLE_SIZE];
  if (articleId >= count_ || !source_.read(directory_ + articleId * ARTICLE_SIZE, rec, sizeof(rec))) return false;
  const uint32_t index = le32(rec + 6);
  const uint16_t blocks = le16(rec + 10);

  std::unique_ptr<uint8_t[]> packed;
  std::unique_ptr<uint8_t[]> raw;
  uint32_t packedSize = 0;
  uint32_t rawSize = 0;
  RenderDecoder decoder(sink);
  InflateStream inflate;
  for (uint16_t b = 0; b < blocks && !decoder.ended(); ++b) {
    uint8_t block[BLOCK_SIZE];
    if (!source_.read(index + b * BLOCK_SIZE, block, sizeof(block))) return false;
    const uint32_t offset = le32(block);
    const uint32_t packedLength = le32(block + 4);
    const uint32_t rawLength = le32(block + 8);
    if (packedLength == 0 || packedLength > BLOCK_MAX || rawLength > BLOCK_MAX) return false;
    if (rawLength == 0) continue;
    if (packedLength > packedSize) {
      packed = makeUniqueNoThrow<uint8_t[]>(packedLength);
      packedSize = packed ? packedLength : 0;
    }
    if (rawLength > rawSize) {
      raw = makeUniqueNoThrow<uint8_t[]>(rawLength);
      rawSize = raw ? rawLength : 0;
    }
    if (!packed || !raw || !source_.read(offset, packed.get(), packedLength)) return false;
    if (!inflate.init(/*streaming=*/false)) return false;
    inflate.setSource(packed.get(), packedLength);
    if (!inflate.read(raw.get(), rawLength) || !decoder.feed(raw.get(), rawLength)) return false;
  }
  return true;
}

}  // namespace wiki
