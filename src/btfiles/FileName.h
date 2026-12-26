#pragma once

#include <string>

namespace btfiles {

// `name`, as a sender gives it, made fit for the card: no folders, and no characters that FAT does not take. Never empty.
std::string fileName(const std::string& name);

// "Book.epub", then "Book (2).epub", "Book (3).epub".
std::string numbered(const std::string& name, int n);

}  // namespace btfiles
