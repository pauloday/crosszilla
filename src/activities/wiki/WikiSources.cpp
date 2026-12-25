#include "WikiSources.h"

#include <HalStorage.h>
#include <I18n.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstdio>

#include "CrossPointSettings.h"
#include "WikiFold.h"
#include "util/DictionaryRegistry.h"

namespace {
constexpr char STATE_FILE[] = "/.crosspoint/wiki-sources.txt";
constexpr size_t STATE_MAX = 32 * 1024;
constexpr size_t FOUND_MAX = 100;     // in one source that is searched alone, and for all later words
constexpr size_t FOUND_EACH_MAX = 30;  // in each of several
constexpr size_t RECENT_MAX = 50;
constexpr uint32_t LINE_BYTES = 600;  // of a definition, for its first line
constexpr size_t LINE_LENGTH = 90;

std::string withSeparators(const uint32_t number) {
  std::string out = std::to_string(number);
  for (int at = static_cast<int>(out.size()) - 3; at > 0; at -= 3) out.insert(static_cast<size_t>(at), 1, ',');
  return out;
}

std::string formatted(const char* format, const std::string& what) {
  char text[96];
  snprintf(text, sizeof(text), format, what.c_str());
  return text;
}

std::string wordCount(const uint32_t words) {
  return words == 0 ? std::string() : formatted(tr(STR_WIKI_WORDS_FORMAT), withSeparators(words));
}

// The text of a definition without its markup, on one line.
std::string withoutMarkup(const std::string& text) {
  std::string out;
  bool space = false;
  const auto put = [&out, &space](const char c) {
    if (space && !out.empty()) out += ' ';
    space = false;
    out += c;
  };
  for (size_t i = 0; i < text.size() && out.size() < 2 * LINE_LENGTH; ++i) {
    const char c = text[i];
    if (c == '<') {
      const size_t end = text.find('>', i);
      if (end == std::string::npos) break;
      i = end;
      space = true;
    } else if (c == '&') {
      static constexpr struct {
        const char* name;
        char is;
      } ENTITIES[] = {{"&amp;", '&'}, {"&lt;", '<'}, {"&gt;", '>'}, {"&quot;", '"'}, {"&apos;", '\''}, {"&#39;", '\''},
                      {"&nbsp;", ' '}};
      const auto* entity = std::find_if(std::begin(ENTITIES), std::end(ENTITIES), [&text, i](const auto& e) {
        return text.compare(i, strlen(e.name), e.name) == 0;
      });
      if (entity == std::end(ENTITIES)) {
        put(c);
      } else {
        i += strlen(entity->name) - 1;
        if (entity->is == ' ') {
          space = true;
        } else {
          put(entity->is);
        }
      }
    } else if (static_cast<unsigned char>(c) <= ' ') {
      space = true;
    } else {
      put(c);
    }
  }
  return out;
}

// Not through the middle of a letter.
void cut(std::string& text, size_t length) {
  if (text.size() <= length) return;
  while (length > 0 && (static_cast<uint8_t>(text[length]) & 0xC0) == 0x80) --length;
  text.resize(length);
}
}  // namespace

void WikiSources::open() {
  wikis_.clear();
  wikipedia_ = ALL;
  for (const std::string& path : WikiArchive::list()) {
    if (auto archive = WikiArchive::open(path)) wikis_.push_back(std::move(archive));
  }
  // The Wikipedia comes first, as in the strip.
  const auto wikipedia = std::find_if(wikis_.begin(), wikis_.end(), [](const auto& wiki) {
    return wiki::foldKey(wiki->name()).starts_with("wikipedia");
  });
  if (wikipedia != wikis_.end()) {
    std::rotate(wikis_.begin(), wikipedia, wikipedia + 1);
    wikipedia_ = WIKIS;
  }
  if (!dictionary_.open(SETTINGS.dictionaryName)) {
    // None is chosen for the books: the first one on the card.
    std::vector<DictionaryEntry> all;
    DictionaryRegistry::discover(all);
    for (const DictionaryEntry& entry : all) {
      if (dictionary_.open(entry.name.c_str())) break;
    }
  }
  load();
}

void WikiSources::load() {
  checked_.assign(static_cast<size_t>(count()), true);
  lastChosen_ = BOOKS;
  for (int i = count() - 1; i >= WIKIS; --i) {
    if (i != wikipedia_) lastChosen_ = i;
  }
  std::string text;
  if (!Storage.exists(STATE_FILE) || !Storage.readFileToString("WIKI", STATE_FILE, STATE_MAX, text)) return;
  // A line for each: "last" or "off", a tab, the source.
  for (size_t start = 0; start < text.size();) {
    const size_t end = std::min(text.find('\n', start), text.size());
    const std::string line = text.substr(start, end - start);
    start = end + 1;
    const size_t tab = line.find('\t');
    if (tab == std::string::npos) continue;
    const int source = find(line.substr(tab + 1));
    if (source == ALL) continue;
    if (line.starts_with("off")) {
      if (source != SAVED) checked_[source] = false;
    } else if (source != wikipedia_ && source != DICTIONARY) {
      lastChosen_ = source;
    }
  }
}

void WikiSources::save() const {
  std::string text = "last\t" + key(lastChosen_) + "\n";
  for (int i = 0; i < count(); ++i) {
    if (!checked_[i]) text += "off\t" + key(i) + "\n";
  }
  if (!Storage.writeFile(STATE_FILE, text.c_str())) LOG_ERR("WIKI", "Could not save %s", STATE_FILE);
}

std::string WikiSources::name(const int source) const {
  switch (source) {
    case SAVED:
      return tr(STR_WIKI_SAVED);
    case BOOKS:
      return tr(STR_WIKI_BOOKS);
    case DICTIONARY:
      return tr(STR_DICTIONARY);
    default:
      return archive(source)->name();
  }
}

std::string WikiSources::key(const int source) const {
  switch (source) {
    case SAVED:
      return "saved";
    case BOOKS:
      return "books";
    case DICTIONARY:
      return "dictionary";
    default:
      return isWiki(source) ? archive(source)->path() : std::string();
  }
}

int WikiSources::find(const std::string& key) const {
  for (int i = 0; i < count(); ++i) {
    if (this->key(i) == key) return i;
  }
  return ALL;
}

std::string WikiSources::amount(const int source) {
  if (source == DICTIONARY) return {};
  if (source == BOOKS) {
    const uint32_t books = openBooks() ? books_.bookCount() : 0;
    return books == 1 ? tr(STR_WIKI_ONE_BOOK) : formatted(tr(STR_WIKI_BOOKS_FORMAT), withSeparators(books));
  }
  uint32_t articles = 0;
  if (source == SAVED) {
    for (const auto& wiki : wikis_) articles += wiki->marks().saved().size();
  } else {
    articles = archive(source)->reader().articleCount();
  }
  return articles == 1 ? tr(STR_WIKI_ONE_ARTICLE) : formatted(tr(STR_WIKI_ARTICLES_FORMAT), withSeparators(articles));
}

bool WikiSources::anyChecked() const {
  // The saved articles are in the archives already.
  return std::find(checked_.begin() + BOOKS, checked_.end(), true) != checked_.end();
}

void WikiSources::toggle(const int source) {
  checked_[source] = !checked_[source];
  save();
}

void WikiSources::choose(const int source) {
  // These have a place of their own in the strip.
  if (source == ALL || source == wikipedia_ || source == DICTIONARY || source == lastChosen_) return;
  lastChosen_ = source;
  save();
}

bool WikiSources::openBooks() {
  if (books_.isOpen()) return true;
  const bool metadata = SETTINGS.libraryUseMetadata != 0;
  if (library::isLibraryIndexDirty() || !books_.open(library::libraryIndexPath()) ||
      books_.header().metadataEnabled != metadata) {
    books_.close();
    busy_(tr(STR_STATUS_FINDING_BOOKS));
    library::BuildStats stats;
    if (!library::buildLibraryIndex("/", stats, metadata)) LOG_ERR("WIKI", "index build failed");
    busy_(nullptr);
    if (!books_.open(library::libraryIndexPath())) LOG_ERR("WIKI", "cannot open library index");
  }
  return books_.isOpen();
}

bool WikiSources::indexDictionary() {
  if (!dictionary_.isOpen()) return false;
  if (!dictionary_.needsIndex()) return true;
  busy_(tr(STR_DICT_INDEXING));
  const bool ok = dictionary_.buildIndex([](void*) { vTaskDelay(1); });
  busy_(nullptr);
  return ok;
}

WikiItem WikiSources::markItem(const int source, const wiki::Mark& mark) {
  WikiItem item;
  item.source = source;
  item.id = mark.articleId;
  item.position = mark.position;
  item.title = mark.title;
  return item;
}

// The articles read last, or the saved ones, over all archives.
void WikiSources::listMarks(const bool saved, const std::string& prefix) {
  struct Entry {
    int source;
    const wiki::Mark* mark;
  };
  std::vector<Entry> all;
  for (int i = WIKIS; i < count(); ++i) {
    const auto& marks = archive(i)->marks();
    for (const wiki::Mark& mark : saved ? marks.saved() : marks.recent()) {
      if (prefix.empty() || wiki::startsWord(wiki::foldKey(mark.title), prefix)) all.push_back({i, &mark});
    }
  }
  if (!saved) {
    std::stable_sort(all.begin(), all.end(), [](const Entry& a, const Entry& b) { return a.mark->turn > b.mark->turn; });
    if (all.size() > RECENT_MAX) all.resize(RECENT_MAX);
  }
  for (const Entry& entry : all) found_.push_back(markItem(entry.source, *entry.mark));
}

bool WikiSources::lastRead(WikiItem& out) {
  const wiki::Mark* last = nullptr;
  for (int i = WIKIS; i < count(); ++i) {
    const auto& recent = archive(i)->marks().recent();
    if (recent.empty() || (last && recent.front().turn <= last->turn)) continue;
    last = &recent.front();
    out = markItem(i, *last);
  }
  if (!last) return false;
  return archive(out.source)->locate(*last, out.id);
}

WikiItem WikiSources::bookItem(const uint32_t ordinal, const bool inAll) {
  WikiItem item;
  item.kind = WikiItem::Kind::Book;
  item.source = BOOKS;
  item.id = ordinal;
  if (inAll) item.right = tr(STR_BOOK);
  library::ClixRecord record;
  if (!books_.readRecord(static_cast<uint16_t>(ordinal), record)) return item;
  if (!books_.readTitle(record, item.title) || item.title.empty()) books_.readName(record, item.title);
  books_.readAuthor(record, item.sub);
  return item;
}

std::string WikiSources::bookPath(const WikiItem& item) {
  library::ClixRecord record;
  std::string path;
  if (!openBooks() || !books_.readRecord(static_cast<uint16_t>(item.id), record)) return {};
  books_.readPath(record, path);
  return path;
}

std::vector<WikiItem> WikiSources::booksWith(const std::string& prefix, const size_t limit) {
  std::vector<WikiItem> out;
  if (!openBooks()) return out;
  for (uint32_t i = 0; i < books_.bookCount() && out.size() < limit; ++i) {
    WikiItem book = bookItem(i, source_ == ALL);
    if (wiki::startsWord(wiki::foldKey(book.title), prefix) || wiki::startsWord(wiki::foldKey(book.sub), prefix)) {
      out.push_back(std::move(book));
    }
  }
  return out;
}

std::vector<WikiItem> WikiSources::search(const int source, const std::string& query, const size_t limit) {
  if (source == BOOKS) return booksWith(wiki::foldKey(query), limit);
  std::vector<WikiItem> out;
  if (source == DICTIONARY) {
    if (!indexDictionary()) return out;
    for (auto& word : dictionary_.headwordsWith(query, limit)) {
      WikiItem item;
      item.kind = WikiItem::Kind::Word;
      item.source = DICTIONARY;
      item.title = std::move(word.word);
      item.location = word.location;
      out.push_back(std::move(item));
    }
    return out;
  }
  for (auto& hit : archive(source)->reader().search(query, limit)) {
    WikiItem item;
    item.source = source;
    item.id = hit.articleId;
    item.title = std::move(hit.title);
    out.push_back(std::move(item));
  }
  return out;
}

void WikiSources::show(const int source, const std::string& query) {
  source_ = source;
  found_.clear();
  later_.clear();
  whole_ = false;
  const std::string prefix = wiki::foldKey(query);
  if (source == SAVED || (source == ALL && prefix.empty())) {
    listMarks(source == SAVED, prefix);
    return;
  }
  if (prefix.empty()) {
    whole_ = true;
    if (source == BOOKS) openBooks();
    if (source == DICTIONARY) indexDictionary();
    return;
  }

  // A space at the end is no part of what is looked for in the dictionary either.
  std::string wanted = query;
  while (!wanted.empty() && wanted.back() == ' ') wanted.pop_back();
  const size_t start = wanted.find_first_not_of(' ');
  if (start != std::string::npos) wanted.erase(0, start);

  std::vector<int> sources;
  if (source != ALL) {
    sources.push_back(source);
  } else {
    for (int i = WIKIS; i < count(); ++i) {
      if (checked_[i]) sources.push_back(i);
    }
    for (const int i : {DICTIONARY, BOOKS}) {
      if (checked_[i]) sources.push_back(i);
    }
  }
  std::vector<std::vector<WikiItem>> each;
  for (const int i : sources) {
    each.push_back(search(i, wanted, source == ALL ? FOUND_EACH_MAX : FOUND_MAX));
    if (isWiki(i)) later_.push_back(Later{i, wiki::PwaReader::laterWords(query), 0});
  }
  // What is called exactly that comes first, then one from each source in turn.
  for (auto& items : each) {
    const auto rest = std::stable_partition(items.begin(), items.end(), [&prefix](const WikiItem& item) {
      return wiki::foldKey(item.title) == prefix;
    });
    std::move(items.begin(), rest, std::back_inserter(found_));
    items.erase(items.begin(), rest);
  }
  for (size_t row = 0, left = 1; left > 0; ++row) {
    left = 0;
    for (auto& items : each) {
      if (row >= items.size()) continue;
      found_.push_back(std::move(items[row]));
      ++left;
    }
  }
}

bool WikiSources::searchOn() {
  if (later_.empty()) return false;
  Later& now = later_.front();
  std::vector<wiki::Hit> hits;
  const size_t limit = source_ == ALL ? FOUND_EACH_MAX : FOUND_MAX;
  const bool more = archive(now.source)->reader().searchLaterWords(now.words, limit - std::min(limit, now.found), hits);
  now.found += hits.size();
  for (auto& hit : hits) {
    WikiItem item;
    item.source = now.source;
    item.id = hit.articleId;
    item.title = std::move(hit.title);
    found_.push_back(std::move(item));
  }
  if (!more) later_.erase(later_.begin());
  return !later_.empty();
}

uint32_t WikiSources::size() {
  if (!whole_) return static_cast<uint32_t>(found_.size());
  if (source_ == BOOKS) return books_.bookCount();
  if (source_ == DICTIONARY) return dictionary_.isOpen() ? dictionary_.entryCount() : 0;
  return archive(source_)->reader().articleCount();
}

// "petri dish": "A shallow round dish with a lid, used".
std::string WikiSources::firstLine(const Dictionary::Headword& word) {
  std::string text;
  if (!dictionary_.readDefinition(word.location, text, nullptr, false, nullptr, LINE_BYTES)) return {};
  text = withoutMarkup(text);
  // Many dictionaries repeat the word first.
  if (text.size() > word.word.size() && wiki::foldKey(text.substr(0, word.word.size())) == wiki::foldKey(word.word)) {
    const size_t rest = text.find_first_not_of(" ,:;.", word.word.size());
    if (rest != std::string::npos && rest > word.word.size()) text.erase(0, rest);
  }
  cut(text, LINE_LENGTH);
  return text;
}

std::vector<WikiItem> WikiSources::rows(const uint32_t first, const size_t limit) {
  std::vector<WikiItem> out;
  if (whole_ && source_ == DICTIONARY) {
    for (auto& word : dictionary_.headwords(first, limit)) {
      WikiItem item;
      item.kind = WikiItem::Kind::Word;
      item.source = DICTIONARY;
      item.id = word.at;
      item.title = word.word;
      item.location = word.location;
      out.push_back(std::move(item));
    }
  } else if (whole_) {
    const uint32_t end = static_cast<uint32_t>(std::min<uint64_t>(size(), static_cast<uint64_t>(first) + limit));
    for (uint32_t i = first; i < end; ++i) {
      if (source_ == BOOKS) {
        out.push_back(bookItem(i, false));
        continue;
      }
      wiki::Hit hit;
      archive(source_)->reader().byPosition(i, hit);
      WikiItem item;
      item.source = source_;
      item.id = hit.articleId;
      item.title = std::move(hit.title);
      out.push_back(std::move(item));
    }
  } else {
    const size_t from = std::min<size_t>(first, found_.size());
    out.assign(found_.begin() + from, found_.begin() + std::min(found_.size(), from + limit));
  }
  for (WikiItem& item : out) {
    if (item.kind == WikiItem::Kind::Word) {
      item.sub = source_ == DICTIONARY ? firstLine({item.title, item.location, 0}) : std::string(tr(STR_DICTIONARY));
    } else if (item.kind == WikiItem::Kind::Article) {
      const auto& wiki = archive(item.source);
      // A mark's article may have another number in an archive that was built again, or be gone.
      wiki::Mark mark{item.id, item.position, item.title};
      if (!wiki->locate(mark, item.id)) item.id = UINT32_MAX;
      item.right = wordCount(wiki->reader().words(item.id));
      if (!isWiki(source_)) item.sub = wiki->name();
    }
  }
  return out;
}
