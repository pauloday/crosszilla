#include "BookSearch.h"

#include <FsHelpers.h>
#include <Logging.h>
#include <Memory.h>
#include <Print.h>
#include <Txt.h>

#include <cstdlib>

namespace {
constexpr size_t CHUNK = 8192;

// Hands the text of a chapter to the finder.
class FinderPrint final : public Print {
 public:
  FinderPrint(TextFinder& finder, const std::function<bool()>& stop) : finder_(finder), stop_(stop) {}
  size_t write(const uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* bytes, const size_t length) override {
    if (!stopped && stop_()) stopped = true;
    if (stopped || done_) return 0;
    done_ = !finder_.write(bytes, length);
    return done_ ? 0 : length;
  }

  bool stopped = false;

 private:
  TextFinder& finder_;
  const std::function<bool()>& stop_;
  bool done_ = false;
};

std::string fileIn(ZipFile& zip, const char* const name) {
  size_t size = 0;
  uint8_t* const bytes = zip.readFileToMemory(name, &size);
  if (!bytes) return {};
  std::string text(reinterpret_cast<const char*>(bytes), size);
  free(bytes);
  return text;
}
}  // namespace

void BookSearch::open(std::string path) {
  zip_.reset();
  path_ = std::move(path);
  chapters_.clear();
  next_ = 0;
  found_ = 0;
  opened_ = false;
}

bool BookSearch::readChapters() {
  opened_ = true;
  if (Txt::isTxtOrMd(path_)) {
    chapters_.emplace_back();
    return true;
  }
  zip_ = makeUniqueNoThrow<ZipFile>(path_);
  if (!zip_ || !zip_->open()) return false;
  const std::string package = packageOf(fileIn(*zip_, "META-INF/container.xml"));
  if (package.empty()) return false;
  const size_t slash = package.find_last_of('/');
  const std::string folder = slash == std::string::npos ? std::string() : package.substr(0, slash + 1);
  chapters_ = chaptersOf(fileIn(*zip_, package.c_str()), folder);
  for (std::string& chapter : chapters_) chapter = FsHelpers::normalisePath(FsHelpers::decodeUriEscapes(chapter));
  return !chapters_.empty();
}

bool BookSearch::step(const std::function<bool()>& stop, std::vector<Hit>& hits) {
  if (!opened_) return readChapters();
  if (next_ >= chapters_.size()) {
    zip_.reset();
    return false;
  }
  const std::string& chapter = chapters_[next_];
  TextFinder finder(wanted_, eachMax_ - found_);
  FinderPrint out(finder, stop);
  if (zip_) {
    if (!zip_->readFileToStream(chapter.c_str(), out, CHUNK, /*allowEarlyStop=*/true)) {
      LOG_DBG("WIKI", "No text in %s of %s", chapter.c_str(), path_.c_str());
    }
  } else {
    Txt::streamTxtToHtml(path_, out);
  }
  if (out.stopped) return true;
  finder.end();
  for (auto& one : finder.hits) hits.push_back({chapter, one.offset, std::move(one.text)});
  found_ += finder.hits.size();
  ++next_;
  if (found_ < eachMax_ && next_ < chapters_.size()) return true;
  zip_.reset();
  return false;
}
