#include "NoteSheet.h"

#include <ComplexShaper.h>
#include <Epub/NoteText.h>
#include <Epub/Section.h>
#include <Epub/hyphenation/Hyphenator.h>
#include <Epub/parsers/ChapterHtmlSlimParser.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>
#include <ScaledGlyph.h>

#include <algorithm>

#include "CrossPointSettings.h"
#include "components/UITheme.h"

namespace {
constexpr char NOTE_FILE[] = "/.crosspoint/note.tmp";
constexpr float TEXT_SCALE = 0.84f;  // of the page's text
constexpr int PADDING = 11;          // design px, above and below the text
constexpr int DOTS_ROOM = 8;         // design px, more under a note of several parts, for their dots
constexpr size_t READ_BYTES = 4096;
}  // namespace

bool NoteSheet::readNote(GfxRenderer& renderer, const std::shared_ptr<Epub>& epub, const int spineIndex,
                         const std::string& anchor) {
  const std::string path = Section(epub, spineIndex, renderer).unpackHtml();
  HalFile in;
  if (path.empty() || !Storage.openFileForRead("NOTE", path, in)) return false;
  auto buffer = makeUniqueNoThrow<uint8_t[]>(READ_BYTES);
  if (!buffer) {
    LOG_ERR("NOTE", "OOM: read buffer");
    return false;
  }
  NoteText note(anchor);
  while (!note.done()) {
    const int read = in.read(buffer.get(), READ_BYTES);
    if (read <= 0) break;
    note.write(buffer.get(), static_cast<size_t>(read));
  }
  in.close();
  if (!note.found()) return false;
  const std::string text = note.take();
  HalFile out;
  return Storage.openFileForWrite("NOTE", NOTE_FILE, out) &&
         out.write(reinterpret_cast<const uint8_t*>(text.data()), text.size()) == text.size();
}

bool NoteSheet::layOut(GfxRenderer& renderer, const std::string& language, const int width, const int height) {
  const ReaderRenderSpec spec = SETTINGS.readerRenderSpec(static_cast<uint16_t>(std::max(1, width)),
                                                          static_cast<uint16_t>(std::max(1, height)));
  const int smaller = renderer.resolveFontVariant(spec.fontId, TEXT_SCALE);
  fontId_ = smaller != 0 ? smaller : spec.fontId;
  const std::string path = NOTE_FILE;  // the parser keeps a reference
  auto parser = makeUniqueNoThrow<ChapterHtmlSlimParser>(
      nullptr, path, renderer, fontId_, spec.lineCompression, spec.extraParagraphSpacing, spec.paragraphAlignment,
      spec.viewportWidth, spec.viewportHeight, spec.hyphenationEnabled, spec.focusReadingEnabled,
      [this](std::unique_ptr<Page> page, uint16_t, uint16_t, uint32_t) { pages_.push_back(std::move(page)); },
      /*embeddedStyle=*/false, /*contentBase=*/"", /*imageBasePath=*/"", /*imageRendering=*/2);
  if (!parser) {
    LOG_ERR("NOTE", "OOM: layout");
    return false;
  }
  parser->setTextSpacing(spec.characterSpacing, spec.wordSpacingPercent);
  parser->setParagraphIndentSpaces(spec.paragraphIndentSpaces);
  Hyphenator::setPreferredLanguage(language);
  ComplexShaper::setDocumentLanguage(language.c_str());
  return parser->parseAndBuildPages() && !pages_.empty();
}

bool NoteSheet::open(GfxRenderer& renderer, const std::shared_ptr<Epub>& epub, const int spineIndex,
                     const std::string& anchor, const PageLink& link, const char* number, const int left,
                     const int top, const int width) {
  pages_.clear();
  shown_ = 0;
  if (!readNote(renderer, epub, spineIndex, anchor)) return false;

  left_ = left;
  number_ = number;
  numberX_ = left + link.x;
  numberY_ = top + link.y;
  numberWidth_ = link.width;
  numberHeight_ = link.height;

  int insetTop, insetRight, insetBottom, insetLeft;
  renderer.getOrientedViewableTRBL(&insetTop, &insetRight, &insetBottom, &insetLeft);
  const int padding = 2 * designToLogical(renderer, PADDING);
  const int above = numberY_ - insetTop - padding;
  const int below = renderer.getScreenHeight() - insetBottom - (numberY_ + numberHeight_) - padding;
  const int room = std::max(above, below) - designToLogical(renderer, DOTS_ROOM);
  const bool laidOut = layOut(renderer, epub->getLanguage(), width, room);
  Storage.remove(NOTE_FILE);
  if (!laidOut) {
    LOG_ERR("NOTE", "Layout failed");
    return false;
  }

  height_ = 0;
  for (const auto& page : pages_) {
    for (const auto& element : page->elements) {
      if (element->getTag() != TAG_PageLine) continue;
      height_ = std::max(height_, element->yPos + renderer.getLineHeight(fontId_));
    }
  }
  height_ = std::min(height_, room);
  atTop_ = height_ > below;
  return true;
}

bool NoteSheet::turn(const bool forward) {
  const int next = shown_ + (forward ? 1 : -1);
  if (next < 0 || next >= static_cast<int>(pages_.size())) return false;
  shown_ = next;
  return true;
}

// White on black, to be found again.
void NoteSheet::drawNumber(const GfxRenderer& renderer) const {
  const int font = SETTINGS.getReaderFontId();
  const int margin = designToLogical(renderer, 2);
  // The area of a raised number starts above its line. Some books have the number in the line, as large as the text.
  const int raise = scaledGlyph::raise(renderer.getFontAscenderSize(font), EpdFontFamily::NOTE_MARK);
  const bool raised = numberHeight_ >= renderer.getLineHeight(font, SETTINGS.getReaderLineCompression()) + raise - 1;
  const auto style = raised ? EpdFontFamily::NOTE_MARK : EpdFontFamily::REGULAR;
  const int textWidth = renderer.getTextAdvanceX(font, number_.c_str(), style);
  const int width = std::max(numberWidth_, textWidth) + margin;
  const int x = numberX_ + (numberWidth_ - width) / 2;
  // From above the digits to below the line under them.
  int32_t advance = 0;
  int digits = 0;
  if (!renderer.getCodepointMetrics(font, '1', EpdFontFamily::REGULAR, advance, digits)) return;
  if (raised) {
    const scaledGlyph::Scale scale = scaledGlyph::supSubScale(style);
    digits = scaledGlyph::scaledExtent(digits, scale.num, scale.den);
  }
  const int baseline = numberY_ + renderer.getFontAscenderSize(font);
  renderer.fillRect(x, baseline - digits - margin, width, digits + 2 * margin);
  renderer.drawText(font, x + (width - textWidth) / 2, numberY_, number_.c_str(), /*black=*/false, style);
}

void NoteSheet::draw(GfxRenderer& renderer) const {
  if (pages_.empty()) return;
  drawNumber(renderer);

  int insetTop, insetRight, insetBottom, insetLeft;
  renderer.getOrientedViewableTRBL(&insetTop, &insetRight, &insetBottom, &insetLeft);
  const int padding = designToLogical(renderer, PADDING);
  const int line = designToLogical(renderer, 1);
  const int width = renderer.getScreenWidth();
  const int count = static_cast<int>(pages_.size());
  const int dotsRoom = count > 1 ? designToLogical(renderer, DOTS_ROOM) : 0;
  const int height = (atTop_ ? insetTop : insetBottom) + height_ + 2 * padding + dotsRoom;
  const int y = atTop_ ? 0 : renderer.getScreenHeight() - height;
  renderer.fillRect(0, y, width, height, false);
  themeDottedHLine(renderer, 0, atTop_ ? height - line : y, width, line);

  const Page& page = *pages_[shown_];
  const int textTop = y + (atTop_ ? insetTop : 0) + padding;
  auto scope = renderer.getFontCacheManager()->createPrewarmScope();
  page.render(renderer, fontId_, left_, textTop);
  scope.endScanAndPrewarm();
  page.render(renderer, fontId_, left_, textTop);

  // A dot for each part of a long note, a larger one for the part that is shown.
  if (count < 2) return;
  const int pitch = designToLogical(renderer, 14);
  const int middle = textTop + height_ + (padding + dotsRoom) / 2;
  for (int i = 0; i < count; ++i) {
    const int size = designToLogical(renderer, i == shown_ ? DOT_MEDIUM : DOT_SMALL);
    renderer.fillRoundedRect(width / 2 + (2 * i - count + 1) * pitch / 2 - size / 2, middle - size / 2, size, size,
                             size / 2, Color::Black);
  }
}
