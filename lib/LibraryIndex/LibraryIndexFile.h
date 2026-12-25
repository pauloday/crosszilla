#pragma once

// Read side of the CLX1 index.
//
// open() copies the whole index into PSRAM while it stays open, so shelves and
// search do not go to the card for every field. Without PSRAM, or when the
// index does not fit, it holds one open file handle and a few hundred bytes,
// and a page of rows is a handful of seeks: record k is always at
// recordStart + 128k, so no offset table has to be loaded to find it.

#include <HalMemory.h>
#include <HalStorage.h>

#include <cstdint>
#include <string>

#include "LibraryFormat.h"

namespace library {

class LibraryIndexFile {
 public:
  LibraryIndexFile() = default;
  ~LibraryIndexFile();
  LibraryIndexFile(const LibraryIndexFile&) = delete;
  LibraryIndexFile& operator=(const LibraryIndexFile&) = delete;

  // Open and validate. Log the reason if validation fails.
  bool open(const char* path);
  // Accept an otherwise valid stale fold so a rebuild can preserve arrival
  // history without exposing stale sort/search keys to the browser.
  bool openForReconciliation(const char* path);
  void close();
  bool isOpen() const { return opened; }
  bool ioFailed() const { return readFailed; }

  const ClixHeader& header() const { return head; }
  uint16_t bookCount() const { return opened ? head.bookCount : 0; }
  bool ranksDegraded() const { return opened && (head.flags & CLIX_FLAG_RANKS_DEGRADED) != 0; }
  bool dedupDegraded() const { return opened && (head.flags & CLIX_FLAG_DEDUP_DEGRADED) != 0; }

  bool readRecord(uint16_t ordinal, ClixRecord& out);
  // The record at place `k` in the order of the authors, by surname; those without one are last.
  bool readAuthorOrder(uint16_t k, uint16_t& ordinal);
  // By the date of the file, the oldest first.
  bool readArrivalOrder(uint16_t k, uint16_t& ordinal);
  // Persisted complete-path fingerprint used by rebuild reconciliation.
  bool readPathHash(const ClixRecord& record, uint64_t& out);

  // Display basename, exactly as it sits on the card. This is the only string
  // the UI draws, and it is never shortened on disk.
  bool readName(const ClixRecord& record, std::string& out);
  // The author the build settled on, stored right after the name. Reading it
  // rather than re-deriving it from the name is what makes the metadata pass and
  // the spelling harmonisation visible: neither survives a filename that no
  // longer carries "Title - Author".
  bool readAuthor(const ClixRecord& record, std::string& out);
  bool readTitle(const ClixRecord& record, std::string& out);
  // Cleaned author spelling before the library-wide spelling vote. Empty is a
  // valid value, so success is independent of `out.empty()`.
  bool readSourceAuthor(const ClixRecord& record, std::string& out);

  // Absolute path of the book, rebuilt from its folder record.
  bool readPath(const ClixRecord& record, std::string& out);

 private:
  // Several thousand books. A bigger index is read from the card.
  static constexpr uint32_t MAX_CACHED_BYTES = 2 * 1024 * 1024;

  bool openImpl(const char* path, bool acceptStaleFold);
  void loadIntoPsram();
  bool readAt(uint32_t offset, void* dst, size_t len);
  bool readBlobField(const ClixRecord& record, uint8_t field, std::string& out);

  HalFile file;
  // The whole index file, from open() to close(). Null: read from the card.
  HalMemory::PsramBuffer cache;
  uint32_t cacheSize = 0;
  ClixHeader head{};
  bool opened = false;
  bool readFailed = false;
  ClixValidity lastValidity = ClixValidity::BadMagic;
};

}  // namespace library
