#pragma once

#include <HalStorage.h>

#include <memory>
#include <string>
#include <vector>

#include "PwaReader.h"
#include "WikiMarks.h"

// One PocketWiki archive on the card, open, with its recently read and saved articles. The wiki screens share it; both
// tasks use it, so hold the render lock around every call.
class WikiArchive {
 public:
  static constexpr char FOLDER[] = "/pocketwiki";

  // The archives in FOLDER, sorted by file name.
  static std::vector<std::string> list();
  // The file name without its extension, for an archive that is not open.
  static std::string fileTitle(const std::string& path);
  // Null when the file cannot be read or is not an archive.
  static std::shared_ptr<WikiArchive> open(const std::string& path);

  wiki::PwaReader& reader() { return reader_; }
  wiki::Marks& marks() { return marks_; }
  // The archive's own name, or the file's when it has none.
  std::string name() const;
  const std::string& path() const { return path_; }
  // The id of a recent or saved article; false when the archive no longer has it.
  bool locate(const wiki::Mark& mark, uint32_t& articleId);
  void saveMarks() const;
  // Puts an article first among the recent ones of all archives that were opened since the start.
  void read(uint32_t articleId, const std::string& title, uint32_t position);

 private:
  class File final : public wiki::Source {
   public:
    HalFile handle;
    uint32_t size() override;
    bool read(uint32_t offset, void* out, size_t length) override;
  };

  std::string marksPath() const;

  std::string path_;
  File file_;
  wiki::PwaReader reader_{file_};
  wiki::Marks marks_;
};
