#pragma once

#include <Epub.h>
#include <Epub/Page.h>
#include <Epub/PageLink.h>

#include <memory>
#include <string>
#include <vector>

// A note of the book over the page that its number is on: at the foot of the screen, or at the top when it would cover
// the number there. It is in the reader's font, a little smaller. Hold the render lock around every call.
class NoteSheet {
 public:
  // Lays out the note at `anchor` in a chapter. `link` is its number, `number` the text of it, with the page's text
  // starting at `left`, `top`. False: there is no note, and the link leads to a place in the book.
  bool open(GfxRenderer& renderer, const std::shared_ptr<Epub>& epub, int spineIndex, const std::string& anchor,
            const PageLink& link, const char* number, int left, int top, int width);
  void draw(GfxRenderer& renderer) const;
  // Another part of a note that is longer than the space for it. False: there is none.
  bool turn(bool forward);

 private:
  bool readNote(GfxRenderer& renderer, const std::shared_ptr<Epub>& epub, int spineIndex, const std::string& anchor);
  bool layOut(GfxRenderer& renderer, const std::string& language, int width, int height);
  void drawNumber(const GfxRenderer& renderer) const;

  std::vector<std::unique_ptr<Page>> pages_;
  int shown_ = 0;
  int fontId_ = 0;
  int left_ = 0;
  int height_ = 0;  // of the text
  bool atTop_ = false;
  std::string number_;
  int numberX_ = 0, numberY_ = 0, numberWidth_ = 0, numberHeight_ = 0;
};
