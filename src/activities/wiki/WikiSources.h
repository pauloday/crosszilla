#pragma once

#include <LibraryIndexFile.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "WikiArchive.h"
#include "activities/map/MapMarkers.h"
#include "activities/map/MapSearch.h"
#include "connections/Connections.h"
#include "mail/Mailbox.h"
#include "texts/TextStore.h"
#include "util/Dictionary.h"

// One row of the list: an article, a headword, a book, a mail, a conversation, a marker, a place or a town of the
// map, a sum, or a source: a saved site, a wiki or the dictionary.
struct WikiItem {
  enum class Kind : uint8_t { Article, Word, Book, Mail, Text, Marker, Place, Town, Sum, Source };
  Kind kind = Kind::Article;
  int source = 0;
  uint32_t id = 0;        // of the article or the mail; the number of the book, dictionary entry or marker
  uint32_t position = 0;  // of the article: how far it was read
  std::string title;
  std::string sub;    // the line under it
  std::string right;  // at the right of the title
  bool unread = false;
  int64_t date = 0;  // of a mail or a text
  DictLocation location;
  MapPlaceSource::Id place;
  MapSearch::Town town;
  std::string keys;  // of the sum
};

// What the home screen of the local internet searches and lists: the mails, the texts, the saved sites, the books, the
// markers and places of the map, the dictionary, the wikis and the saved articles. Which of them a search goes through
// is kept on the card. Hold the render lock around every call: the archives are shared with the article screen.
class WikiSources {
 public:
  // The numbers of the sources. ALL is a search through those that are checked, or what is new and the articles read
  // last.
  static constexpr int ALL = -1;
  // The mails and texts together, newest first, and the dictionary, wikis and sites. A search goes through those of them
  // that are checked.
  static constexpr int COMMUNICATION = -2;
  static constexpr int REFERENCE = -3;
  static constexpr int SAVED = 0;
  static constexpr int MAIL = 1;
  static constexpr int TEXTS = 2;
  static constexpr int SITES = 3;
  static constexpr int BOOKS = 4;
  static constexpr int DICTIONARY = 5;
  static constexpr int MAP = 6;
  static constexpr int WIKIS = 7;  // the first wiki; after the last one comes the first site

  // `busy` is told before something that takes seconds, and with null after it.
  explicit WikiSources(std::function<void(const char*)> busy) : busy_(std::move(busy)) {}

  void open();
  // Around a change of the files of wikis, sites and texts. The numbers of the sources may be others then.
  void closeFiles() { archives_.clear(); }
  void openFiles();
  // Lets go of the books, which the reader is about to change.
  void closeBooks() { books_.close(); }

  int count() const { return WIKIS + static_cast<int>(archives_.size()); }
  // Those in the list of sources: the sites have one row together.
  std::vector<int> listed() const;
  bool hasArchives() const { return !archives_.empty(); }
  static bool isArchive(const int source) { return source >= WIKIS; }
  bool isSite(const int source) const { return source >= WIKIS + wikis_; }
  const std::shared_ptr<WikiArchive>& archive(const int source) const { return archives_[source - WIKIS]; }
  std::string name(int source) const;
  std::string amount(int source);  // "48 books"
  // A name that stays the same when another file is added. find() gives ALL for one that is gone.
  std::string key(int source) const;
  int find(const std::string& key) const;

  bool isChecked(int source) const { return checked_[source]; }
  bool anyChecked() const;
  void toggle(int source);

  // Lists `source`: what it has, or what starts with `query` in it. Later words, and the towns and places of the map are looked for by searchOn().
  void show(int source, const std::string& query);
  // The next part of the search; what it finds comes at the end of the list. True while there is more.
  bool searchOn();
  bool searching() const { return !later_.empty() || mapSearch_; }
  uint32_t size();
  // Up to `limit` rows from `first` on, with everything that is shown of them.
  std::vector<WikiItem> rows(uint32_t first, size_t limit);

  // Of all archives, the last first.
  bool lastRead(WikiItem& out);
  std::string bookPath(const WikiItem& item);
  bool hasDictionary() const { return dictionary_.isOpen(); }
  Dictionary& dictionary() { return dictionary_; }
  // The mails, for the article screen too.
  const std::shared_ptr<Mailbox>& mailbox() const { return mailbox_; }
  TextStore& texts() { return texts_; }
  connections::Connections& connections() { return connections_; }
  // Gives the mailbox the addresses that are on.
  void useConnections();
  // Something that can be connected is on.
  bool canConnect() const;

 private:
  void load();
  void save() const;
  bool openBooks();
  bool indexDictionary();
  WikiItem markItem(int source, const wiki::Mark& mark);
  void listMarks(bool saved, const std::string& prefix);
  void listNews();
  static WikiItem mailItem(const Mailbox::Letter& letter);
  static WikiItem textItem(const TextStore::Conversation& conversation, const TextStore::Message& message);
  int letterCount(bool onlySaved) const;
  std::vector<WikiItem> lettersWith(const std::string& prefix, bool onlySaved, size_t limit) const;
  std::vector<WikiItem> textsWith(const std::string& prefix, size_t limit) const;
  std::vector<WikiItem> messagesWith(const std::string& prefix) const;
  std::vector<WikiItem> sitesWith(const std::string& prefix) const;
  std::vector<WikiItem> references();
  std::vector<WikiItem> markersWith(const std::string& prefix) const;
  WikiItem townItem(MapSearch::Town town) const;
  WikiItem placeItem(const MapPlaceSource::Place& place) const;
  bool searchMap();
  std::vector<WikiItem> booksWith(const std::string& prefix, size_t limit);
  WikiItem bookItem(uint32_t ordinal, bool inAll);
  std::vector<WikiItem> search(int source, const std::string& query, size_t limit);
  std::string firstLine(const Dictionary::Headword& word);

  const std::function<void(const char*)> busy_;
  std::vector<std::shared_ptr<WikiArchive>> archives_;  // the wikis, then the sites
  int wikis_ = 0;
  std::vector<bool> checked_;
  std::shared_ptr<Mailbox> mailbox_ = std::make_shared<Mailbox>();
  TextStore texts_;
  connections::Connections connections_;
  Dictionary dictionary_;
  std::string dictionaryName_;
  library::LibraryIndexFile books_;

  // What is listed. Without a query a whole source is not read: rows() reads the ones it needs.
  int source_ = ALL;
  bool whole_ = false;
  std::vector<WikiItem> found_;
  struct Later {
    int source;
    wiki::LaterWords words;
    size_t found;
  };
  std::vector<Later> later_;
  std::unique_ptr<MapSearch> mapSearch_;
  size_t townsFound_ = 0;
  size_t placesFound_ = 0;
};
