#pragma once

#include <ZipFile.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "TextFinder.h"

// Looks for words in the text of one book after another, a chapter at a time. Nothing is kept on the card for it.
class BookSearch {
 public:
  struct Hit {
    std::string chapter;  // its path in the book; empty for a book of one text file
    uint32_t offset = 0;  // in the visible text of the chapter
    std::string text;     // the words around it
  };

  BookSearch(const std::string& wanted, const size_t eachMax) : wanted_(wanted), eachMax_(eachMax) {}

  // The book that step() goes through.
  void open(std::string path);
  // The next chapter. False when the book has no more. When `stop` says so it gives up on the chapter, and the next
  // step begins it again.
  bool step(const std::function<bool()>& stop, std::vector<Hit>& hits);

 private:
  bool readChapters();

  const std::string wanted_;
  const size_t eachMax_;
  std::string path_;
  std::unique_ptr<ZipFile> zip_;
  std::vector<std::string> chapters_;
  size_t next_ = 0;
  size_t found_ = 0;  // in this book
  bool opened_ = false;
};
