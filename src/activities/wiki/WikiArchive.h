#pragma once

#include <HalStorage.h>

#include <memory>
#include <string>
#include <vector>

#include "Articles.h"
#include "PwaReader.h"
#include "WikiMarks.h"

// One PocketWiki archive on the card, open, with its recently read and saved articles: a wiki, or a web site that was
// saved as one. The wiki screens share it; both tasks use it, so hold the render lock around every call.
class WikiArchive final : public Articles {
 public:
  static constexpr char WIKIS[] = "/pocketwiki";
  static constexpr char SITES[] = "/sites";

  // The archives in a folder, sorted by file name.
  static std::vector<std::string> list(const char* folder);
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
  // When the file was made. 0 when that is not known.
  uint32_t savedAt() const { return savedAt_; }

  bool title(const uint32_t id, std::string& out) override { return reader_.title(id, out); }
  bool readArticle(const uint32_t id, wiki::RenderSink& sink) override { return reader_.readArticle(id, sink); }
  // Puts an article first among the recent ones of all archives that were opened since the start.
  void opened(uint32_t id, const std::string& title, uint32_t position) override;
  void left(uint32_t id, const std::string& title, uint32_t position) override;
  bool isSaved(uint32_t, const std::string& title) override { return marks_.isSaved(title); }
  void toggleSaved(uint32_t id, const std::string& title, uint32_t position) override;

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
  uint32_t savedAt_ = 0;
};
