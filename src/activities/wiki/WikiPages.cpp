#include "WikiPages.h"

#include <Arduino.h>
#include <ComplexShaper.h>
#include <Epub/hyphenation/Hyphenator.h>
#include <Epub/parsers/ChapterHtmlSlimParser.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "WikiHtml.h"

namespace {
constexpr char SOURCE_FILE[] = "/.crosspoint/wiki-article.tmp";
constexpr char PAGES_FILE[] = "/.crosspoint/wiki-pages.tmp";
constexpr size_t PAGES_MAX = 20000;
}  // namespace

WikiPages::WikiPages() : source_(SOURCE_FILE) {}
WikiPages::~WikiPages() { clear(); }

void WikiPages::clear() {
  if (parser_) parser_->abortParse();
  parser_.reset();
  if (file_.isOpen()) {
    file_.close();
    Storage.remove(PAGES_FILE);
  }
  if (Storage.exists(SOURCE_FILE)) Storage.remove(SOURCE_FILE);
  pages_.clear();
  headings_.clear();
  end_ = 0;
  failed_ = false;
}

bool WikiPages::writeArticle(wiki::PwaReader& reader, const uint32_t articleId) {
  HalFile out;
  if (!Storage.openFileForWrite("WIKI", SOURCE_FILE, out)) return false;
  wiki::HtmlWriter html([&out](const char* data, const size_t length) { return out.write(data, length) == length; });
  html.begin();
  if (!reader.readArticle(articleId, html)) {
    LOG_ERR("WIKI", "Article %u is damaged", static_cast<unsigned>(articleId));
    return false;
  }
  if (!html.finish() || html.empty()) return false;
  headings_ = html.takeHeadings();
  return true;
}

bool WikiPages::begin(GfxRenderer& renderer, wiki::PwaReader& reader, const uint32_t articleId, const int width,
                      const int height) {
  clear();
  if (!writeArticle(reader, articleId)) return false;
  file_ = Storage.open(PAGES_FILE, O_RDWR | O_CREAT | O_TRUNC);
  if (!file_.isOpen()) return false;

  const ReaderRenderSpec spec =
      SETTINGS.readerRenderSpec(static_cast<uint16_t>(std::max(1, width)), static_cast<uint16_t>(std::max(1, height)));
  // No book: imageRendering 2 leaves pictures out, the only thing the parser needs one for.
  parser_ = makeUniqueNoThrow<ChapterHtmlSlimParser>(
      nullptr, source_, renderer, spec.fontId, spec.lineCompression, spec.extraParagraphSpacing,
      spec.paragraphAlignment, spec.viewportWidth, spec.viewportHeight, spec.hyphenationEnabled,
      spec.focusReadingEnabled,
      [this](std::unique_ptr<Page> page, uint16_t, uint16_t, const uint32_t position) {
        if (failed_) return;
        if (pages_.size() >= PAGES_MAX || !file_.seekSet(end_) || !page->serialize(file_)) {
          failed_ = true;
          return;
        }
        pages_.push_back(Entry{end_, position});
        end_ = static_cast<uint32_t>(file_.position());
      },
      /*embeddedStyle=*/false, /*contentBase=*/"", /*imageBasePath=*/"", /*imageRendering=*/2);
  if (!parser_) {
    LOG_ERR("WIKI", "OOM: article layout");
    return false;
  }
  parser_->setTextSpacing(spec.characterSpacing, spec.wordSpacingPercent);
  parser_->setParagraphIndentSpaces(spec.paragraphIndentSpaces);
  // Archives do not say their language; the reader's own is the best guess.
  const char* language = LANGUAGE_CODES[static_cast<int>(I18N.getLanguage())];
  Hyphenator::setPreferredLanguage(language);
  ComplexShaper::setDocumentLanguage(language);
  if (!parser_->beginParse()) {
    parser_.reset();
    return false;
  }
  return true;
}

bool WikiPages::work(const uint32_t budgetMs) {
  const uint32_t start = millis();
  while (parser_ && !failed_) {
    const auto status = parser_->parseStep();
    if (status == ChapterHtmlSlimParser::ParseStatus::Error) {
      failed_ = true;
      parser_->abortParse();
      parser_.reset();
    } else if (status == ChapterHtmlSlimParser::ParseStatus::Done) {
      if (!parser_->finishParse()) failed_ = true;
      parser_.reset();
      if (pages_.empty()) failed_ = true;
    }
    if (millis() - start >= budgetMs) break;
  }
  if (failed_ && parser_) {
    parser_->abortParse();
    parser_.reset();
  }
  if (failed_) LOG_ERR("WIKI", "Article layout failed after %d pages", count());
  return !failed_;
}

std::unique_ptr<Page> WikiPages::load(const int page) {
  if (page < 0 || page >= count() || !file_.seekSet(pages_[page].offset)) return nullptr;
  return Page::deserialize(file_);
}

uint32_t WikiPages::position(const int page) const {
  return page >= 0 && page < count() ? pages_[page].position : 0;
}

int WikiPages::pageAt(const uint32_t position) const {
  const auto after = std::upper_bound(pages_.begin(), pages_.end(), position,
                                      [](const uint32_t at, const Entry& entry) { return at < entry.position; });
  return std::max(0, static_cast<int>(after - pages_.begin()) - 1);
}
