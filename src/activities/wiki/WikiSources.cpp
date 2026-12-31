#include "WikiSources.h"

#include <HalStorage.h>
#include <I18n.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstdio>
#include <utility>

#include "CrossPointSettings.h"
#include "RecentBooksStore.h"
#include "WikiFold.h"
#include "activities/map/MapPlaceText.h"
#include "util/Calculator.h"
#include "util/DictionaryRegistry.h"
#include "util/ShortDate.h"

namespace {
constexpr char STATE_FILE[] = "/.crosspoint/wiki-sources.txt";
constexpr size_t STATE_MAX = 32 * 1024;
constexpr size_t FOUND_MAX = 100;     // in one source that is searched alone, and for all later words
constexpr size_t FOUND_EACH_MAX = 30;  // in each of several
constexpr size_t TEXTS_EACH_MAX = 10;  // in the text of one book, when only books are searched
constexpr size_t RECENT_MAX = 50;
constexpr size_t NEWS_MAX = 3;  // unread mails and texts above the articles read last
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

std::string count(const uint32_t number, const char* one, const char* format) {
  return number == 1 ? one : formatted(format, withSeparators(number));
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

void WikiSources::openFiles() {
  archives_.clear();
  for (const std::string& path : WikiArchive::list(WikiArchive::WIKIS)) {
    if (auto archive = WikiArchive::open(path)) archives_.push_back(std::move(archive));
  }
  wikis_ = static_cast<int>(archives_.size());
  // The Wikipedia comes first.
  const auto wikipedia = std::find_if(archives_.begin(), archives_.end(), [](const auto& wiki) {
    return wiki::foldKey(wiki->name()).starts_with("wikipedia");
  });
  if (wikipedia != archives_.end()) std::rotate(archives_.begin(), wikipedia, wikipedia + 1);
  for (const std::string& path : WikiArchive::list(WikiArchive::SITES)) {
    if (auto archive = WikiArchive::open(path)) archives_.push_back(std::move(archive));
  }
  texts_.load();
  load();
}

void WikiSources::open() {
  mailbox_->load();
  connections_.load();
  useConnections();
  dictionaryName_ = SETTINGS.dictionaryName;
  if (!dictionary_.open(SETTINGS.dictionaryName)) {
    // None is chosen for the books: the first one on the card.
    std::vector<DictionaryEntry> all;
    DictionaryRegistry::discover(all);
    for (const DictionaryEntry& entry : all) {
      dictionaryName_ = entry.name;
      if (dictionary_.open(entry.name.c_str())) break;
    }
  }
  openFiles();
}

void WikiSources::useConnections() {
  std::vector<std::pair<std::string, std::string>> mail;
  std::vector<std::string> servers;
  for (int i = 0; i < connections_.count(); ++i) {
    const auto& one = connections_.at(i);
    if (!connections_.active(i)) continue;
    if (one.type == connections::Connection::Type::Mail) {
      mail.emplace_back(one.address, one.password);
    } else {
      servers.push_back(connections_.owner(i));
    }
  }
  mailbox_->setAccounts(mail, std::move(servers),
                        [this](const Mailbox::Account& account, const connections::Problem problem) {
                          connections_.tried(account.address, account.password, problem);
                        });
}

bool WikiSources::canConnect() const {
  for (int i = 0; i < connections_.count(); ++i) {
    if (connections_.active(i)) return true;
  }
  return false;
}

std::vector<int> WikiSources::listed() const {
  std::vector<int> out = {MAIL, TEXTS, SITES, BOOKS, MAP, DICTIONARY};
  for (int i = WIKIS; i < count() && !isSite(i); ++i) out.push_back(i);
  out.push_back(SAVED);
  return out;
}

void WikiSources::load() {
  checked_.assign(static_cast<size_t>(count()), true);
  std::string text;
  if (!Storage.exists(STATE_FILE) || !Storage.readFileToString("WIKI", STATE_FILE, STATE_MAX, text)) return;
  // A line for each that is not checked: "off", a tab, the source.
  for (size_t start = 0; start < text.size();) {
    const size_t end = std::min(text.find('\n', start), text.size());
    const std::string line = text.substr(start, end - start);
    start = end + 1;
    const size_t tab = line.find('\t');
    if (tab == std::string::npos) continue;
    const int source = find(line.substr(tab + 1));
    if (source != ALL && source != SAVED && line.starts_with("off")) checked_[source] = false;
  }
}

void WikiSources::save() const {
  std::string text;
  for (int i = 0; i < count(); ++i) {
    if (!checked_[i]) text += "off\t" + key(i) + "\n";
  }
  if (!Storage.writeFile(STATE_FILE, text.c_str())) LOG_ERR("WIKI", "Could not save %s", STATE_FILE);
}

std::string WikiSources::name(const int source) const {
  switch (source) {
    case SAVED:
      return tr(STR_WIKI_SAVED);
    case MAIL:
      return tr(STR_MAIL);
    case TEXTS:
      return tr(STR_TEXTS);
    case SITES:
      return tr(STR_SITES);
    case BOOKS:
      return tr(STR_WIKI_BOOKS);
    case MAP:
      return tr(STR_WIKI_MAP);
    case DICTIONARY:
      return tr(STR_DICTIONARY);
    default:
      return archive(source)->name();
  }
}

std::string WikiSources::key(const int source) const {
  switch (source) {
    case COMMUNICATION:
      return "communication";
    case REFERENCE:
      return "reference";
    case SAVED:
      return "saved";
    case MAIL:
      return "mail";
    case TEXTS:
      return "texts";
    case SITES:
      return "sites";
    case BOOKS:
      return "books";
    case MAP:
      return "map";
    case DICTIONARY:
      return "dictionary";
    default:
      return isArchive(source) ? archive(source)->path() : std::string();
  }
}

int WikiSources::find(const std::string& key) const {
  for (const int group : {COMMUNICATION, REFERENCE}) {
    if (this->key(group) == key) return group;
  }
  for (int i = 0; i < count(); ++i) {
    if (this->key(i) == key) return i;
  }
  return ALL;
}

std::string WikiSources::amount(const int source) {
  uint32_t articles = 0;
  switch (source) {
    case DICTIONARY:
    case MAP:
      return {};
    case MAIL:
      return ::count(letterCount(false), tr(STR_MAIL_ONE), tr(STR_MAIL_COUNT_FORMAT));
    case TEXTS:
      return ::count(texts_.all().size(), tr(STR_TEXTS_ONE), tr(STR_TEXTS_COUNT_FORMAT));
    case SITES:
      return ::count(count() - WIKIS - wikis_, tr(STR_SITES_ONE), tr(STR_SITES_COUNT_FORMAT));
    case BOOKS:
      return ::count(openBooks() ? books_.bookCount() : 0, tr(STR_WIKI_ONE_BOOK), tr(STR_WIKI_BOOKS_FORMAT));
    case SAVED:
      for (const auto& archive : archives_) articles += archive->marks().saved().size();
      articles += letterCount(true);
      return withSeparators(articles);
    default:
      return ::count(archive(source)->reader().articleCount(), tr(STR_WIKI_ONE_ARTICLE), tr(STR_WIKI_ARTICLES_FORMAT));
  }
}

bool WikiSources::anyChecked() const {
  for (const int source : listed()) {
    // The saved articles are in the archives already.
    if (source != SAVED && checked_[source]) return true;
  }
  return false;
}

void WikiSources::toggle(const int source) {
  checked_[source] = !checked_[source];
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

WikiItem WikiSources::mailItem(const Mailbox::Letter& letter) {
  WikiItem item;
  item.kind = WikiItem::Kind::Mail;
  item.source = MAIL;
  item.id = letter.id;
  item.title = letter.name;
  item.sub = letter.subject.empty() ? tr(STR_MAIL_NO_SUBJECT) : letter.subject;
  item.date = letter.date;
  item.right = shortdate::of(letter.date);
  item.unread = !letter.read;
  return item;
}

WikiItem WikiSources::textItem(const TextStore::Conversation& conversation, const TextStore::Message& message) {
  WikiItem item;
  item.kind = WikiItem::Kind::Text;
  item.source = TEXTS;
  item.title = conversation.name;
  if (message.mine()) {
    item.sub = formatted(tr(STR_TEXTS_YOU_FORMAT), message.text);
  } else {
    // In a group, who said it.
    item.sub = message.from == conversation.name ? message.text : message.from + ": " + message.text;
  }
  item.date = message.date;
  item.right = shortdate::of(message.date);
  item.unread = conversation.unread;
  return item;
}

int WikiSources::letterCount(const bool onlySaved) const {
  const auto& letters = mailbox_->letters();
  return static_cast<int>(std::count_if(letters.begin(), letters.end(), [&](const Mailbox::Letter& one) {
    return mailbox_->shown(one) && (one.saved || !onlySaved);
  }));
}

std::vector<WikiItem> WikiSources::lettersWith(const std::string& prefix, const bool onlySaved,
                                               const size_t limit) const {
  std::vector<WikiItem> out;
  for (const auto& letter : mailbox_->letters()) {
    if (out.size() >= limit) break;
    if (!mailbox_->shown(letter) || (onlySaved && !letter.saved)) continue;
    if (!prefix.empty() && !wiki::startsWord(wiki::foldKey(letter.name), prefix) &&
        !wiki::startsWord(wiki::foldKey(letter.subject), prefix)) {
      continue;
    }
    out.push_back(mailItem(letter));
  }
  return out;
}

// The conversations with a name or a message that has it; the message it is in is shown.
std::vector<WikiItem> WikiSources::textsWith(const std::string& prefix, const size_t limit) const {
  std::vector<WikiItem> out;
  for (const auto& conversation : texts_.all()) {
    if (out.size() >= limit) break;
    const auto& messages = conversation.messages;
    auto found = messages.rbegin();
    if (!prefix.empty() && !wiki::startsWord(wiki::foldKey(conversation.name), prefix)) {
      found = std::find_if(messages.rbegin(), messages.rend(), [&prefix](const auto& message) {
        return wiki::startsWord(wiki::foldKey(message.text), prefix);
      });
    }
    if (found != messages.rend()) out.push_back(textItem(conversation, *found));
  }
  return out;
}

// Both, the newest first.
std::vector<WikiItem> WikiSources::messagesWith(const std::string& prefix) const {
  std::vector<WikiItem> out;
  // Without a search it is all of them.
  if (prefix.empty() || checked_[MAIL]) out = lettersWith(prefix, false, SIZE_MAX);
  if (prefix.empty() || checked_[TEXTS]) {
    for (WikiItem& text : textsWith(prefix, SIZE_MAX)) out.push_back(std::move(text));
  }
  std::stable_sort(out.begin(), out.end(), [](const WikiItem& a, const WikiItem& b) { return a.date > b.date; });
  return out;
}

// The dictionary, the wikis and the sites.
std::vector<WikiItem> WikiSources::references() {
  std::vector<WikiItem> out;
  WikiItem item;
  item.kind = WikiItem::Kind::Source;
  if (dictionary_.isOpen()) {
    item.source = DICTIONARY;
    item.title = tr(STR_DICTIONARY);
    item.sub = dictionaryName_;
    item.right = wordCount(dictionary_.entryCount());
    out.push_back(item);
  }
  for (int i = WIKIS; i < WIKIS + wikis_; ++i) {
    item.source = i;
    item.title = archive(i)->name();
    item.sub = tr(STR_WIKI);
    item.right = amount(i);
    out.push_back(item);
  }
  for (WikiItem& site : sitesWith({})) out.push_back(std::move(site));
  return out;
}

std::vector<WikiItem> WikiSources::sitesWith(const std::string& prefix) const {
  std::vector<WikiItem> out;
  for (int i = WIKIS + wikis_; i < count(); ++i) {
    const auto& site = archive(i);
    if (!prefix.empty() && !wiki::startsWord(wiki::foldKey(site->name()), prefix)) continue;
    WikiItem item;
    item.kind = WikiItem::Kind::Source;
    item.source = i;
    item.title = site->name();
    if (site->savedAt() > 0) item.sub = formatted(tr(STR_SITES_SAVED_FORMAT), shortdate::day(site->savedAt()));
    item.right = ::count(site->reader().articleCount(), tr(STR_SITES_ONE_PAGE), tr(STR_SITES_PAGES_FORMAT));
    out.push_back(std::move(item));
  }
  return out;
}

// The unread mails and texts, the newest first.
void WikiSources::listNews() {
  for (WikiItem& message : messagesWith({})) {
    if (found_.size() == NEWS_MAX) break;
    if (message.unread) found_.push_back(std::move(message));
  }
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

std::vector<WikiItem> WikiSources::markersWith(const std::string& prefix) const {
  std::vector<WikiItem> out;
  const auto markers = MapMarkers::load();
  for (size_t i = 0; i < markers.size(); ++i) {
    if (!prefix.empty() && !wiki::startsWord(wiki::foldKey(markers[i].name), prefix)) continue;
    WikiItem item;
    item.kind = WikiItem::Kind::Marker;
    item.source = MAP;
    item.id = static_cast<uint32_t>(i);
    item.title = markers[i].name;
    item.sub = tr(STR_MAP_MARKER);
    if (source_ == ALL) item.right = tr(STR_WIKI_MAP);
    out.push_back(std::move(item));
  }
  return out;
}

// "Pharmacy, Bahnhofstrasse 3".
WikiItem WikiSources::placeItem(const MapPlaceSource::Place& place) const {
  WikiItem item;
  item.kind = WikiItem::Kind::Place;
  item.source = MAP;
  item.place = place.id;
  item.title = place.name;
  if (source_ == ALL) item.right = tr(STR_WIKI_MAP);
  std::string key;
  std::string value;
  std::string address;
  for (size_t at = 0; mapplace::nextDetail(place.details, at, key, value);) {
    if (key == "type") item.sub = value;
    if (key == "address") address = value;
  }
  if (item.sub.empty()) item.sub = I18N.get(mapplace::kindName(place.kind, place.category));
  if (!address.empty()) item.sub += ", " + address;
  return item;
}

std::vector<WikiItem> WikiSources::search(const int source, const std::string& query, const size_t limit) {
  if (source == BOOKS) return booksWith(wiki::foldKey(query), limit);
  if (source == MAP) return markersWith(wiki::foldKey(query));
  if (source == MAIL) return lettersWith(wiki::foldKey(query), false, limit);
  if (source == TEXTS) return textsWith(wiki::foldKey(query), limit);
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
  mapSearch_.reset();
  placesFound_ = 0;
  bookSearch_.reset();
  textsFound_ = 0;
  whole_ = false;
  const std::string prefix = wiki::foldKey(query);
  if (source == SAVED || (source == ALL && prefix.empty())) {
    if (source == SAVED) found_ = lettersWith(prefix, true, SIZE_MAX);
    if (source == ALL) listNews();
    listMarks(source == SAVED, prefix);
    return;
  }
  if (source == COMMUNICATION) {
    found_ = messagesWith(prefix);
    return;
  }
  if (source == REFERENCE && prefix.empty()) {
    found_ = references();
    return;
  }
  // All of them are in memory.
  if (source == MAIL || source == TEXTS || source == SITES) {
    found_ = source == MAIL    ? lettersWith(prefix, false, SIZE_MAX)
             : source == TEXTS ? textsWith(prefix, SIZE_MAX)
                               : sitesWith(prefix);
    return;
  }
  if (source == MAP && prefix.empty()) {
    found_ = markersWith({});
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
  const bool several = source < 0;
  if (!several) {
    sources.push_back(source);
  } else if (source == REFERENCE) {
    if (checked_[DICTIONARY]) sources.push_back(DICTIONARY);
    for (int i = WIKIS; i < count(); ++i) {
      if (checked_[isSite(i) ? SITES : i]) sources.push_back(i);
    }
  } else {
    for (const int i : {MAIL, TEXTS}) {
      if (checked_[i]) sources.push_back(i);
    }
    for (int i = WIKIS; i < count(); ++i) {
      if (checked_[isSite(i) ? SITES : i]) sources.push_back(i);
    }
    for (const int i : {DICTIONARY, MAP, BOOKS}) {
      if (checked_[i]) sources.push_back(i);
    }
  }
  std::vector<std::vector<WikiItem>> each;
  for (const int i : sources) {
    each.push_back(search(i, wanted, several ? FOUND_EACH_MAX : FOUND_MAX));
    if (isArchive(i)) later_.push_back(Later{i, wiki::PwaReader::laterWords(query), 0});
    if (i == MAP) mapSearch_ = MapSearch::begin(prefix);
    if (i == BOOKS && prefix.size() >= TextFinder::SHORTEST && books_.isOpen()) {
      bookSearch_ = std::make_unique<BookSearch>(query, several ? 1 : TEXTS_EACH_MAX);
      book_ = -1;
      listBookOrder();
    }
  }
  if (source == ALL) {
    Calculator calculator;
    calculator.restore(Calculator::sumIn(query), true);
    if (calculator.finished()) {
      WikiItem item;
      item.kind = WikiItem::Kind::Sum;
      item.title = calculator.sum() + " = " + calculator.result();
      item.sub = tr(STR_CALCULATOR);
      item.within = calculator.typed();
      found_.push_back(std::move(item));
    }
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

// The books read last, then the others as they are in the library.
void WikiSources::listBookOrder() {
  bookOrder_.clear();
  std::vector<std::pair<size_t, uint16_t>> recent;
  const auto& read = RECENT_BOOKS.getBooks();
  std::vector<uint64_t> hashes;
  for (const auto& book : read) hashes.push_back(library::clixPathHash(book.path.data(), book.path.size()));
  library::ClixRecord record;
  uint64_t hash = 0;
  for (uint32_t i = books_.bookCount(); i-- > 0;) {
    const auto ordinal = static_cast<uint16_t>(i);
    if (!books_.readRecord(ordinal, record)) continue;
    const auto found = books_.readPathHash(record, hash) ? std::find(hashes.begin(), hashes.end(), hash) : hashes.end();
    if (found == hashes.end()) {
      bookOrder_.push_back(ordinal);
    } else {
      recent.emplace_back(found - hashes.begin(), ordinal);
    }
  }
  std::sort(recent.rbegin(), recent.rend());
  for (const auto& [turn, ordinal] : recent) bookOrder_.push_back(ordinal);
}

bool WikiSources::searchMap() {
  const size_t limit = source_ < 0 ? FOUND_EACH_MAX : FOUND_MAX;
  std::vector<MapPlaceSource::Place> places;
  const bool more = mapSearch_->step(places);
  for (const auto& place : places) {
    if (placesFound_ == limit) return false;
    found_.push_back(placeItem(place));
    ++placesFound_;
  }
  return more;
}

bool WikiSources::searchBooks(const std::function<bool()>& stop) {
  if (book_ < 0) {
    if (bookOrder_.empty()) return false;
    book_ = bookOrder_.back();
    bookOrder_.pop_back();
    WikiItem item;
    item.id = static_cast<uint32_t>(book_);
    bookSearch_->open(bookPath(item));
  }
  std::vector<BookSearch::Hit> hits;
  if (!bookSearch_->step(stop, hits)) {
    const int done = std::exchange(book_, -1);
    addTexts(done, hits);
  } else {
    addTexts(book_, hits);
  }
  return textsFound_ < (source_ < 0 ? FOUND_EACH_MAX : FOUND_MAX);
}

void WikiSources::addTexts(const int book, std::vector<BookSearch::Hit>& hits) {
  for (auto& hit : hits) {
    WikiItem item = bookItem(static_cast<uint32_t>(book), source_ == ALL);
    item.sub = std::move(hit.text);
    item.within = std::move(hit.chapter);
    item.position = hit.offset;
    item.inText = true;
    found_.push_back(std::move(item));
    ++textsFound_;
  }
}

bool WikiSources::searchOn(const std::function<bool()>& stop) {
  if (later_.empty()) {
    if (mapSearch_) {
      if (!searchMap()) mapSearch_.reset();
    } else if (bookSearch_ && !searchBooks(stop)) {
      bookSearch_.reset();
    }
    return searching();
  }
  Later& now = later_.front();
  std::vector<wiki::Hit> hits;
  const size_t limit = source_ < 0 ? FOUND_EACH_MAX : FOUND_MAX;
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
  return searching();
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
      item.sub = source_ == ALL ? std::string(tr(STR_DICTIONARY)) : firstLine({item.title, item.location, 0});
    } else if (item.kind == WikiItem::Kind::Article) {
      const auto& wiki = archive(item.source);
      // A mark's article may have another number in an archive that was built again, or be gone.
      wiki::Mark mark{item.id, item.position, item.title};
      if (!wiki->locate(mark, item.id)) item.id = UINT32_MAX;
      item.right = wordCount(wiki->reader().words(item.id));
      if (!isArchive(source_)) item.sub = wiki->name();
    }
  }
  return out;
}
