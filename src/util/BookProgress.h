#pragma once

#include <string>

// Saved reading percentage, or -1 when unavailable. Never builds reading caches.
int loadBookProgress(const std::string& path);

// Cached book page (1-based) and page total from the reader status bar, or false when unavailable.
// Reads only pages.bin from the book's cache dir; never parses the EPUB.
bool loadBookPages(const std::string& bookPath, int& page, int& total);
