#pragma once

#include <Epub.h>

#include <string>

#include "components/UiAppHost.h"

// The chapter list's rows: TOC entries are SD-backed, so only a window of rows around the viewport is
// built (labels indented by TOC level, "You are here" on the current entry). Shared by the reader's
// chapter selection and Book details.
class TocRowWindow {
 public:
  static constexpr int SIZE = 24;
  std::string labels[SIZE];
  freeink::ui::ListItem items[SIZE];
  int start = -1;
  int count = 0;

  // Builds the window beginning at `first` (clamped); `current` is the entry marked "You are here" (-1: none).
  void refresh(GfxRenderer& renderer, const Epub& epub, int first, int current);
};
