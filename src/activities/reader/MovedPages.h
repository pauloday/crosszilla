#pragma once

#include <Epub/Page.h>

#include <functional>
#include <memory>

class GfxRenderer;
struct ReaderRenderSpec;

// A laid out text whose pages can be moved up and down: the screen then starts at any line of a page and goes on with
// the next pages, as if they were one strip. Only whole lines and pictures are shown.
class MovedPages {
 public:
  // The first line on the screen: how far down its page it is. 0 is the page as it was laid out.
  struct Place {
    int page = 0;
    int top = 0;
  };
  using Load = std::function<std::unique_ptr<Page>(int page)>;

  // `load` gives the pages below `count`; without one, the text ends there for now.
  MovedPages(const GfxRenderer& renderer, const ReaderRenderSpec& spec, int count, Load load);

  // What is on the screen, null when a page cannot be read. It has all the lines of its pages, the ones that are not on
  // the screen hidden, so that they can be counted (PageElement::pageStep, hidden). `next` is where the screen after
  // it starts, with the page `count` when there is none.
  std::unique_ptr<Page> view(Place at, Place* next = nullptr) const;
  // Where the screen starts after the text went up by `travel`, or down where that is negative: at the nearest line. The
  // text does not go further than its first and its last line.
  Place moved(Place from, int travel) const;
  // The screen that ends where this one starts.
  Place before(Place from) const;

 private:
  struct Start {
    Place place;
    int at;  // from the start of the screen
  };
  struct Strip;

  Strip strip(Place from, int above, int below) const;
  int textHeight(const PageElement& element, bool glyphs) const;
  // The rows of an element, from the top of its page.
  void rows(const PageElement& element, int& top, int& bottom) const;
  int heightOf(const Page& page, bool glyphs = false) const;
  // The space above a paragraph, which its line loses at the top of a page.
  int gapBefore(const Page& page, const Page& before) const;

  const GfxRenderer& renderer_;
  int fontId_;
  float compression_;
  int height_;
  int count_;
  Load load_;
};
