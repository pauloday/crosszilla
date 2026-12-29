#include "MovedPages.h"

#include <Epub/ReaderRenderSpec.h>
#include <GfxRenderer.h>

#include <algorithm>
#include <climits>
#include <cstdlib>
#include <vector>

namespace {
const TextBlock* textOf(const PageElement& element) {
  if (element.getTag() != TAG_PageLine) return nullptr;
  const TextBlock* block = static_cast<const PageLine&>(element).getBlock();
  return block && block->valid() ? block : nullptr;
}

const PageElement* firstOf(const Page& page) {
  const PageElement* first = nullptr;
  for (const auto& element : page.elements) {
    if (element->getTag() != TAG_PageBorderBox && (!first || element->yPos < first->yPos)) first = element.get();
  }
  return first;
}
}  // namespace

// The lines that a screen can start with, by height, and the ends of the text where they are near enough.
struct MovedPages::Strip {
  std::vector<Start> starts;
  bool hasEnd = false;
  int end = 0;
};

MovedPages::MovedPages(const GfxRenderer& renderer, const ReaderRenderSpec& spec, const int count, Load load)
    : renderer_(renderer),
      fontId_(spec.fontId),
      compression_(spec.lineCompression),
      height_(spec.viewportHeight),
      count_(count),
      load_(std::move(load)) {}

// As ChapterHtmlSlimParser::addLineToPage() counts it. `glyphs`: what the letters need, which can be more than the
// distance to the next line.
int MovedPages::textHeight(const PageElement& element, const bool glyphs) const {
  const TextBlock* block = textOf(element);
  if (!block) return 0;
  const int font = block->blockFontId(fontId_);
  const int spaced = renderer_.getLineHeight(font, compression_);
  const int line =
      spaced + block->extraAscent(renderer_, fontId_) + block->getRubyShift(renderer_.getFontAscenderSize(font));
  return line + (glyphs ? std::max(0, renderer_.getLineHeight(font) - spaced) : 0);
}

void MovedPages::rows(const PageElement& element, int& top, int& bottom) const {
  top = element.yPos;
  switch (element.getTag()) {
    case TAG_PageLine:
      bottom = top + textHeight(element, false);
      break;
    case TAG_PageImage:
      bottom = top + static_cast<const PageImage&>(element).getImageBlock().getHeight();
      break;
    case TAG_PageDropCap:  // it stands on yPos
      bottom = top;
      top -= static_cast<const PageDropCap&>(element).height(renderer_, fontId_);
      break;
    case TAG_PageHorizontalRule:
      bottom = top + static_cast<const PageHorizontalRule&>(element).getThickness();
      break;
    case TAG_PageBorderBox:
      bottom = top + static_cast<const PageBorderBox&>(element).getHeight();
      break;
  }
}

int MovedPages::heightOf(const Page& page, const bool glyphs) const {
  int height = 0;
  for (const auto& element : page.elements) {
    int top = 0, bottom = 0;
    rows(*element, top, bottom);
    if (glyphs && textOf(*element)) bottom = top + textHeight(*element, true);
    height = std::max(height, bottom);
  }
  return height;
}

int MovedPages::gapBefore(const Page& page, const Page& before) const {
  const PageElement* first = firstOf(page);
  const TextBlock* text = first ? textOf(*first) : nullptr;
  if (!text || text->wordCount() == 0 || !text->wordStartsParagraph(0)) return 0;
  int gap = INT_MAX;
  for (const Page* const one : {&before, &page}) {
    const PageElement* last = nullptr;
    for (const auto& element : one->elements) {
      const TextBlock* block = textOf(*element);
      if (last && block && block->wordCount() > 0 && block->wordStartsParagraph(0) && element->yPos > last->yPos) {
        gap = std::min(gap, std::max(0, element->yPos - last->yPos - textHeight(*last, false)));
      }
      last = block ? element.get() : nullptr;
    }
  }
  return gap == INT_MAX ? 0 : gap;
}

std::unique_ptr<Page> MovedPages::view(const Place at, Place* const next) const {
  if (next) *next = Place{at.page + 1, 0};
  auto shown = load_(at.page);
  if (!shown || at.top <= 0) return shown;

  // One strip: every page starts where the text of the one before ends.
  std::vector<int> pageTops{-at.top};
  int end = heightOf(*shown) - at.top;
  for (auto& element : shown->elements) element->yPos = static_cast<int16_t>(element->yPos - at.top);
  for (auto& link : shown->links) link.y = static_cast<int16_t>(link.y - at.top);
  int page = at.page + 1;
  std::unique_ptr<Page> above;  // only for its spacing
  for (; page < count_ && end < height_; ++page) {
    auto more = load_(page);
    if (!more) break;
    const int top = end + gapBefore(*more, above ? *above : *shown);
    end = top + heightOf(*more);
    pageTops.push_back(top);
    for (auto& element : more->elements) {
      element->yPos = static_cast<int16_t>(element->yPos + top);
      element->pageStep = static_cast<uint8_t>(page - at.page);
      shown->elements.push_back(std::move(element));
    }
    for (auto& link : more->links) {
      if (shown->links.size() >= Page::MAX_LINKS_PER_PAGE) break;
      link.y = static_cast<int16_t>(link.y + top);
      shown->links.push_back(link);
    }
    for (const auto& note : more->footnotes) {
      if (shown->footnotes.size() >= Page::MAX_FOOTNOTES_PER_PAGE) break;
      shown->footnotes.push_back(note);
    }
    if (top >= height_) break;
  }

  // From the first line that does not fit, nothing is shown.
  int cut = INT_MAX;
  uint8_t cutStep = 0;
  for (const auto& element : shown->elements) {
    if (element->getTag() == TAG_PageBorderBox) continue;
    int top = 0, bottom = 0;
    rows(*element, top, bottom);
    if (textOf(*element)) bottom = top + textHeight(*element, true);
    if (top < 0 || bottom <= height_ || top >= cut) continue;
    cut = top;
    cutStep = element->pageStep;
  }
  const int bottomEdge = std::min(cut, height_);
  for (auto& element : shown->elements) {
    if (element->getTag() == TAG_PageBorderBox) {
      static_cast<PageBorderBox&>(*element).clip(0, bottomEdge);
      continue;
    }
    int top = 0, bottom = 0;
    rows(*element, top, bottom);
    element->hidden = top < 0 || top >= bottomEdge;
  }
  std::erase_if(shown->links, [&](const PageLink& link) { return link.y + link.height <= 0 || link.y >= bottomEdge; });
  if (next) *next = cut == INT_MAX ? Place{page, 0} : Place{at.page + cutStep, cut - pageTops[cutStep]};
  return shown;
}

MovedPages::Strip MovedPages::strip(const Place from, const int above, const int below) const {
  Strip found;
  // A screen does not start beside a picture or a large first letter, which would be cut off.
  const auto add = [&](const Page& page, const int number, const int pageTop) {
    std::vector<int> tops;
    for (const auto& element : page.elements) {
      if (element->getTag() == TAG_PageBorderBox || element->getTag() == TAG_PageDropCap) continue;
      const int top = element->yPos;
      const bool beside = std::any_of(page.elements.begin(), page.elements.end(), [&](const auto& other) {
        if (other->getTag() != TAG_PageImage && other->getTag() != TAG_PageDropCap) return false;
        int otherTop = 0, otherBottom = 0;
        rows(*other, otherTop, otherBottom);
        return otherTop < top && top < otherBottom;
      });
      if (!beside) tops.push_back(top);
    }
    if (number == 0 || !tops.empty()) tops.push_back(0);
    std::sort(tops.begin(), tops.end());
    tops.erase(std::unique(tops.begin(), tops.end()), tops.end());
    // The first line of a page is its top.
    if (tops.size() > 1 && firstOf(page) && tops[1] == firstOf(page)->yPos) tops.erase(tops.begin() + 1);
    std::vector<Start> starts;
    for (const int top : tops) starts.push_back(Start{Place{number, top}, pageTop + top});
    return starts;
  };

  auto current = load_(from.page);
  if (!current) return found;
  int top = -from.top;
  auto first = add(*current, from.page, top);
  int end = top + heightOf(*current);
  int glyphEnd = top + heightOf(*current, true);

  std::unique_ptr<Page> later;
  const Page* last = current.get();
  std::vector<Start> after;
  int page = from.page + 1;
  for (; page < count_ && end < below; ++page) {
    auto more = load_(page);
    if (!more) break;
    const int pageTop = end + gapBefore(*more, *last);
    const auto starts = add(*more, page, pageTop);
    after.insert(after.end(), starts.begin(), starts.end());
    end = pageTop + heightOf(*more);
    glyphEnd = pageTop + heightOf(*more, true);
    later = std::move(more);
    last = later.get();
  }
  found.hasEnd = page >= count_;
  found.end = glyphEnd;

  std::vector<std::vector<Start>> earlier;
  std::unique_ptr<Page> following = std::move(current);
  for (int number = from.page - 1; number >= 0 && top > -above; --number) {
    auto more = load_(number);
    if (!more) break;
    top -= gapBefore(*following, *more) + heightOf(*more);
    earlier.push_back(add(*more, number, top));
    following = std::move(more);
  }
  for (auto it = earlier.rbegin(); it != earlier.rend(); ++it) {
    found.starts.insert(found.starts.end(), it->begin(), it->end());
  }
  found.starts.insert(found.starts.end(), first.begin(), first.end());
  found.starts.insert(found.starts.end(), after.begin(), after.end());
  return found;
}

MovedPages::Place MovedPages::moved(const Place from, const int travel) const {
  const Strip near = strip(from, std::max(0, -travel), std::max(0, travel) + height_);
  const Start* best = nullptr;
  for (const Start& start : near.starts) {
    if (travel > 0 ? start.at < 0 : start.at > 0) continue;
    // Past the end of the text only when it does not fill the screen from the line before.
    if (travel > 0 && best && near.hasEnd && near.end - best->at <= height_) break;
    if (!best || std::abs(start.at - travel) <= std::abs(best->at - travel)) best = &start;
  }
  return best ? best->place : from;
}

MovedPages::Place MovedPages::before(const Place from) const {
  const Strip near = strip(from, height_, 0);
  for (const Start& start : near.starts) {
    if (start.at >= 0) break;
    // Everything up to this screen has to fit.
    Place next;
    if (start.at < -height_) continue;
    if (!view(start.place, &next)) break;
    if (next.page > from.page || (next.page == from.page && next.top >= from.top)) return start.place;
  }
  return Place{std::max(0, from.page - 1), 0};
}
