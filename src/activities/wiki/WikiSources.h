#pragma once

#include <LibraryIndexFile.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "WikiArchive.h"
#include "util/Dictionary.h"

// One row of the wiki's list: an article, a headword or a book.
struct WikiItem {
  enum class Kind : uint8_t { Article, Word, Book };
  Kind kind = Kind::Article;
  int source = 0;
  uint32_t id = 0;        // of the article; the number of the book or of the dictionary entry
  uint32_t position = 0;  // of the article: how far it was read
  std::string title;
  std::string sub;    // the line under it
  std::string right;  // at the right of the title
  DictLocation location;
};

// What the wiki's home screen searches and lists: the saved articles, the books, the dictionary and the archives. Which
// of them a search goes through, and which one was chosen last, is kept on the card. Hold the render lock around every
// call: the archives are shared with the article screen.
class WikiSources {
 public:
  // The numbers of the sources. ALL is a search through those that are checked, or the articles read last.
  static constexpr int ALL = -1;
  static constexpr int SAVED = 0;
  static constexpr int BOOKS = 1;
  static constexpr int DICTIONARY = 2;
  static constexpr int WIKIS = 3;  // the first archive

  // `busy` is told before something that takes seconds, and with null after it.
  explicit WikiSources(std::function<void(const char*)> busy) : busy_(std::move(busy)) {}

  void open();
  // Lets go of the books, which the reader is about to change.
  void closeBooks() { books_.close(); }

  int count() const { return WIKIS + static_cast<int>(wikis_.size()); }
  bool hasWikis() const { return !wikis_.empty(); }
  static bool isWiki(const int source) { return source >= WIKIS; }
  const std::shared_ptr<WikiArchive>& archive(const int source) const { return wikis_[source - WIKIS]; }
  std::string name(int source) const;
  std::string amount(int source);  // "48 books"
  // A name that stays the same when another file is added. find() gives ALL for one that is gone.
  std::string key(int source) const;
  int find(const std::string& key) const;

  bool isChecked(int source) const { return checked_[source]; }
  bool anyChecked() const;
  void toggle(int source);
  // For the strip: the Wikipedia, or ALL without one, and the last other source that was chosen or read from.
  int wikipedia() const { return wikipedia_; }
  int lastChosen() const { return lastChosen_; }
  void choose(int source);

  // Lists `source`: what it has, or what starts with `query` in it. Later words are looked for by searchOn().
  void show(int source, const std::string& query);
  // The next part of the search. True while there is more.
  bool searchOn();
  uint32_t size();
  // Up to `limit` rows from `first` on, with everything that is shown of them.
  std::vector<WikiItem> rows(uint32_t first, size_t limit);

  // Of all archives, the last first.
  bool lastRead(WikiItem& out);
  std::string bookPath(const WikiItem& item);
  bool hasDictionary() const { return dictionary_.isOpen(); }
  Dictionary& dictionary() { return dictionary_; }

 private:
  void load();
  void save() const;
  bool openBooks();
  bool indexDictionary();
  WikiItem markItem(int source, const wiki::Mark& mark);
  void listMarks(bool saved, const std::string& prefix);
  std::vector<WikiItem> booksWith(const std::string& prefix, size_t limit);
  WikiItem bookItem(uint32_t ordinal, bool inAll);
  std::vector<WikiItem> search(int source, const std::string& query, size_t limit);
  std::string firstLine(const Dictionary::Headword& word);

  const std::function<void(const char*)> busy_;
  std::vector<std::shared_ptr<WikiArchive>> wikis_;
  std::vector<bool> checked_;
  int wikipedia_ = ALL;
  int lastChosen_ = BOOKS;
  Dictionary dictionary_;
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
};
